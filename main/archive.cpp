#include "archive.hpp"
#include "storage.hpp"
#include "catalog.hpp"
#include "trend.hpp"
#include <math.h>
#include "zone.hpp"
#include "segment_lock.hpp"
#include "allocation_lock.hpp"
#include "card_directory.hpp"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "fat_volume.hpp"
#endif
#include "log_source.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#include <direct.h>
#include "host_cleanup.hpp"
#else
#include <unistd.h>
#endif
namespace hc {
ReadHealth export_directory_health() {
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SOURCE)
    if(FatSource::export_damaged()) return ReadHealth::unresolved;
    if(FatSource::export_paused()) return ReadHealth::recovering;
#endif
    return ReadHealth::ready;
}
ReadHealth read_health() {
    if(isolated()) return ReadHealth::unresolved;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SOURCE)
    if(FatSource::damaged()) return ReadHealth::unresolved;
    if(FatSource::blocked()) return ReadHealth::recovering;
#endif
    return ReadHealth::ready;
}
uint32_t reader_releases() {
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SOURCE)
    return FatSource::releases();
#else
    return 0;
#endif
}
void recover_reader() {
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SOURCE)
    FatSource::recover_one();
#endif
}
// Local files are staged under one private 8.3 directory. Publish only after all closes.
static constexpr char csv_header[]="\xef\xbb\xbf" "window_end_utc,boot_session,uptime_ms,duration_ms,address,metric,unit,samples,errors,average,min,max,last,time_basis\r\n";
static constexpr char source_header[]="\xef\xbb\xbf" "window_end_utc,boot_session,uptime_ms,duration_ms,address,metric,unit,samples,errors,average,min,max,last,time_basis,protocol_id,model_stamp,row_kind\r\n";
static constexpr char summary_header[]="\xef\xbb\xbf" "from_utc,until_utc,step_ms,address,protocol_id,metric,metric_name,unit,statistic,value\r\n";
static constexpr char selected_header[]="\xef\xbb\xbf" "window_end_utc,boot_session,uptime_ms,duration_ms,address,metric,unit,samples,errors,average,min,max,last,time_basis,protocol_id,metric_name\r\n";
struct Destination {
    const uint32_t epoch=Journal::epoch();
    bool current() const {return !isolated() && epoch==Journal::epoch();}
    const ChartCapture *chart=nullptr;
    uint32_t selected=0;
    // Raw-window validation and summary presentation never run in the
    // same copy. Protocol entries are published immutably for this mount.
    struct Prefix {
        const Metric *field;
        char id[9];  // "247,255," plus terminator
        uint8_t len,key,title,unit;
    };
    static_assert(sizeof(Prefix)<=sizeof(WindowSet));
    union {
        WindowSet scanned[max_lines]{};
        Prefix labels[max_lines];
    };
    FILE *file=nullptr;
    CopySpace (*space)()=nullptr;
    size_t budget=0;
    uint32_t rows=0,parts=0,limit=0;
    struct Part {uint32_t bytes,crc;};
    Part first[8]{},*sizes=first;
    uint32_t reserved=8;
    uint64_t total_bytes=0;
    Destination()=default;
    Destination(const Destination &)=delete;
    Destination &operator=(const Destination &)=delete;
    ~Destination() {if(sizes!=first) free(sizes);}
    bool reserve() {
        if(parts<reserved) return true;
        const auto capacity=reserved*2;
#ifdef ESP_PLATFORM
        auto mem=heap_caps_malloc(sizeof(Part)*capacity,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        auto mem=malloc(sizeof(Part)*capacity);
#endif
        if(!mem) return false;
        memcpy(mem,sizes,sizeof(Part)*parts);
        if(sizes!=first) free(sizes);
        sizes=static_cast<Part*>(mem);
        reserved=capacity;
        return true;
    }
    CopySpace capacity=CopySpace::ready;
    bool rejected=false,close_fault=false;
    CopyControl *job=nullptr;
    uint64_t lines=0;
    char folder[184]{};

    bool write(const char *buf,size_t size) {
        if(size>budget) {
            if(space && (capacity=space())!=CopySpace::ready) return false;
            budget=65536;
        }
        if(!current() || (job && job->stopped())) return false;
        budget-=size;
        if(!parts || size>UINT32_MAX-sizes[parts-1].bytes || fwrite(buf,1,size,file)!=size) return false;
        auto &part=sizes[parts-1];
        part.crc=extend_checksum(part.crc,reinterpret_cast<const uint8_t*>(buf),size);
        part.bytes+=uint32_t(size);
        total_bytes+=size;
        return true;
    }
    bool close(bool sync) {
        if(!file) return true;
        bool ok=!sync || fflush(file)==0;
#ifdef _WIN32
        if(sync && ok) ok=!_commit(_fileno(file));
#else
        if(sync && ok) ok=!fsync(fileno(file));
#endif
        if(fclose(file)) {close_fault=true;ok=false;}
        file=nullptr;
        return ok;
    }
    void name(char (&path)[208],unsigned i) const {
        snprintf(path,sizeof(path),"%s/%08u.CSV",folder,i);
    }
    bool begin() {
        if(!current() || !close(true) || (job && job->stopped()) || parts>=99999999 || !reserve()) return false;
        char path[208];name(path,parts+1);
        {
            SegmentLock lock;
            if(!current() || (job && job->stopped())) return false;
            int flags=O_WRONLY|O_CREAT|O_EXCL;
#ifdef _WIN32
            flags|=O_BINARY;
#endif
            int fd=open(path,flags,0600);
            if(fd<0) return false;
            sizes[parts++]={};
            file=fdopen(fd,"wb");
            if(!file) {close_fault=::close(fd)!=0;return false;}
        }
        rows=0;budget=0;
        if(chart && chart->content!=Contents::selected) return write(summary_header,sizeof(summary_header)-1);
        if(chart) return write(selected_header,sizeof(selected_header)-1);
        return write(source_header,sizeof(source_header)-1);
    }
    bool file_size(const struct stat &s,unsigned i) const {
        return S_ISREG(s.st_mode) && s.st_size>0 && uint64_t(s.st_size)==sizes[i].bytes;
    }
    // Consume one expected length per distinct name, in any directory
    // order. Every file contains a header, so zero marks a duplicate.
    bool consume(const char *base,uint64_t size) {
        if(!size || strlen(base)!=12 || strcmp(base+8,".CSV")) return false;
        uint32_t ordinal=0;
        for(int i=0;i<8;++i) {
            if(base[i]<'0' || base[i]>'9') return false;
            ordinal=10*ordinal+unsigned(base[i]-'0');
        }
        if(!ordinal || ordinal>parts || size!=sizes[ordinal-1].bytes) return false;
        sizes[ordinal-1].bytes=0;
        return true;
    }
    bool volumes(const char *path) {
#ifdef ESP_PLATFORM
        return read_fat_parts(path,*this);
#else
        DIR *dir=card_open(path);
        if(!dir) return false;
        unsigned count=0;
        bool complete=false;
        while(current()) {
            errno=0;
            auto entry=readdir(dir);
            if(!entry) {complete=!errno && count==parts;break;}
            const char *base=entry->d_name;
            if(!strcmp(base,".") || !strcmp(base,"..")) continue;
            if(strlen(base)!=12) break;
            char part[208];
            int n=snprintf(part,sizeof part,"%s/%.12s",path,base);
            struct stat info{};
            if(n<=0 || n>=int(sizeof part) || card_stat(part,&info) || !S_ISREG(info.st_mode) ||
               info.st_size<=0 || !consume(base,uint64_t(info.st_size))) break;
            ++count;
        }
        if(closedir(dir)) {close_fault=true;return false;}
        return complete && current();
#endif
    }
    bool names(const char *before,const char *after,struct stat &info) const {
        return current() && card_stat(before,&info)!=0 && errno==ENOENT &&
               current() && !card_stat(after,&info) && current();
    }
    // Rename owns the result now. Read back the actual public name, outside
    // SegmentLock, without claiming that an already published file can stop.
    [[gnu::noinline]] bool verify(const char *base,Staging *single=nullptr) {
        uint8_t buffer[1024];
        uint64_t checked=0;
        if(!parts || !total_bytes) return false;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_VERIFY)
        FatSource proof;
        if(!proof.prepare()) return false;
        FatSource::File *opened=nullptr;
#endif
        if(single) {
            if(parts!=1) return false;
            struct stat info{};
            bool clean=false;
            {
                // A stale TMP entry or a free CSV cluster must be noticed
                // before a queued log append can allocate it. Do not nest
                // SegmentLock or keep it for payload reads or close.
                AllocationLock allocation;
                SegmentLock lock;
                if(!current() || !remove_directory()) return false;
                single->finish();
                const bool missing=card_stat(folder,&info)!=0;
                clean=missing && errno==ENOENT;
                if(!clean) {
                    if(!missing || errno!=ETIMEDOUT || isolated() || !card_stat(folder,&info) || errno!=ENOENT) {
                        Staging::unsafe_allocation();
                        return false;
                    }
                    // A second lookup can protect the next writer, never
                    // turn the timed-out attempt into a successful export.
                }
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_VERIFY)
                opened=proof.export_input(base,sizes[0].bytes);
                if(!opened) return false;
#endif
            }
            if(!clean || !current() || card_stat(base,&info) || !file_size(info,0)) return false;
        }
        uint32_t percent=0;
        for(unsigned i=0;i<parts;++i) {
            if(job) job->checking(i+1);
            char path[208];
            auto n=parts==1?snprintf(path,sizeof path,"%s",base):
                snprintf(path,sizeof path,"%s/%08u.CSV",base,i+1);
            if(n<=0 || n>=int(sizeof path) || !current()) return false;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_VERIFY)
            auto in=single?opened:proof.export_input(path,sizes[i].bytes);
#else
            auto in=fopen(path,"rb");
#endif
            if(!in) return false;
            uint32_t left=sizes[i].bytes,crc=0;
            while(left && current()) {
                size_t take=left>sizeof buffer?sizeof buffer:left;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_VERIFY)
                if(!proof.read_exact(in,buffer,take)) break;
#else
                if(fread(buffer,1,take,in)!=take || ferror(in)) break;
#endif
                crc=extend_checksum(crc,buffer,take);
                left-=uint32_t(take);
                uint64_t prior=checked;
                checked+=take;
                if(job && ((prior>>16)!=(checked>>16) || !left)) {
                    // Keep the multiply bounded even at the volume count limit.
                    while(percent<99 && checked>=(total_bytes/100)*(percent+1)+
                          ((total_bytes%100)*(percent+1)+99)/100) ++percent;
                    job->progress(percent);
                    if(job->service && checked<total_bytes) job->service();
                }
            }
            bool matches=!left && current() && crc==sizes[i].crc;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_VERIFY)
            matches=matches && f_eof(in);
            if(!proof.close_file(in)) return false;
#else
            matches=matches && fgetc(in)==EOF && feof(in) && !ferror(in);
            if(fclose(in)){close_fault=true;return false;}
#endif
            if(!matches || !current()) return false;
        }
        return checked==total_bytes;
    }
    bool published(const char *before,const char *after) {
        struct stat info{};
        if(!names(before,after,info) ||
           !(parts>1?S_ISDIR(info.st_mode):file_size(info,0))) return false;
        // The first lookup can reuse the just-written FAT sector even
        // when the block device acknowledged a write it did not retain.
        // Traversing the child directory displaces that sector.
        if(parts>1) return verify(after) && volumes(after) &&
                           names(before,after,info) && S_ISDIR(info.st_mode);
        // FR_NO_PATH also maps to ENOENT if the parent became a file.
        // IDF's rmdir would unlink that file. Check the parent separately.
        return names(before,after,info) && file_size(info,0) && !card_stat(folder,&info) && S_ISDIR(info.st_mode) && current();
    }
    bool cleanup() {
#ifdef _WIN32
        unsigned waits=5;
        const auto valid=[this](){return current();};
#endif
        // Only own files in this attempt. Never enumerate another export or remove the input archive.
        for(unsigned n=parts;n>0;n--) {
            char path[208];name(path,n);
            SegmentLock lock;
            if(!current()) return false;
            struct stat info{};
            if(card_stat(path,&info) || !S_ISREG(info.st_mode)) return false;
#ifdef _WIN32
            if(!host_cleanup::discard(path,false,waits,[&](){return remove(path)==0;},valid))return false;
#else
            if(remove(path)!=0)return false;
#endif
        }
        SegmentLock lock;
        if(!current()) return false;
        struct stat info{};
        if(card_stat(folder,&info) || !S_ISDIR(info.st_mode)) return false;
#ifdef _WIN32
        return host_cleanup::discard(folder,true,waits,[&](){return remove_directory();},valid);
#else
        return remove_directory();
#endif
    }
    bool remove_directory() const {
#ifdef _WIN32
        return !_rmdir(folder);
#else
        return !rmdir(folder);
#endif
    }
};
static bool stream_file(const char *buf,size_t size,void *p) {
    auto &out=*static_cast<Destination *>(p);
    if(!out.write(buf,size)) return false;
    ++out.rows;
    return true;
}
static bool row(const Stored &,void *);
struct Writer {Send send;void *ctx;uint64_t *lines=nullptr;bool precise=false;CsvFormat format=CsvFormat::source;};
static bool file_window(const Stored &entry,void *ctx) {
    auto &d=*static_cast<Destination *>(ctx);
    if(d.job && d.job->stopped()) return false;
    unsigned n=0;
    for(int j=0;j<width;j++) if(entry.snap.sensor.selected&(1u<<j)) ++n;
    n+=entry.snap.window.alarm.rows();
    if(n>d.limit || (d.rows+n>d.limit && !d.begin())) return false;
    Writer target{stream_file,ctx,nullptr,d.chart!=nullptr};
    if(!row(entry,&target)) return false;
    d.lines+=n;
    if(d.job) d.job->advance(d.lines>=UINT32_MAX?UINT32_MAX:uint32_t(d.lines));
    return true;
}
#include "chart_file.inc"
static bool emit_copy(const Stored &entry,void *ctx) {
    auto &out=*static_cast<Destination *>(ctx);
    out.rejected=!(out.chart?selected_window(entry,ctx):file_window(entry,ctx));
    return !out.rejected;
}
static CopyStatus copy_attempt(const char *root,Span span,uint32_t identifier,CopySpace (*space)(),uint32_t limit,CopyControl *job,bool (*cancel)(),const ChartCapture *chart) {
    CopyStatus result{};result.state=FileState::failed;result.range=span;
    if(!root || !limit || limit>max_part_rows) return result;
    Destination d;
    d.space=space;d.limit=limit;d.job=job;d.chart=chart;
    if(chart) {
        result.content=chart->content;result.ticket=chart->ticket;
        if(!chart->valid(span)) return result;
    }
    if(job && job->stopped()) {result.state=FileState::cancelled;return result;}
    if(isolated() || export_directory_health()!=ReadHealth::ready || read_health()!=ReadHealth::ready) {result.state=FileState::read_failed;return result;}
    // A chart may predate the click. Both may predate a queue delay.
    // A matching filename or even identical rows cannot renew either one.
    if((chart && chart->report.epoch!=d.epoch) || (job && job->epoch!=d.epoch)) {
        result.state=job && job->stopped()?FileState::cancelled:FileState::read_failed;
        return result;
    }
    char one[192],many[192];
    if(snprintf(d.folder,sizeof(d.folder),"%s/%08lX.TMP",root,(unsigned long)identifier)>=int(sizeof(d.folder))) return result;
    snprintf(one,sizeof(one),"%s/%08lX.CSV",root,(unsigned long)identifier);
    snprintf(many,sizeof(many),"%s/%08lX",root,(unsigned long)identifier);
    struct stat exists{};
    if(!card_stat(one,&exists) || errno!=ENOENT || !card_stat(many,&exists) || errno!=ENOENT) return result;
    [[maybe_unused]] Staging staging;
    {
        SegmentLock lock;
        if(job && job->stopped()) {result.state=FileState::cancelled;return result;}
        if(!d.current()) {result.state=FileState::read_failed;return result;}
#ifdef _WIN32
        if(_mkdir(d.folder)) return result;
#else
        if(mkdir(d.folder,0755)) return result;
#endif
    }
    bool ok=d.begin();
    if(ok && chart && chart->content!=Contents::selected) {
        result.report=chart->report;
        ok=write_summary(*chart,d,cancel);
    } else if(ok) {
        ok=visit(root,span,emit_copy,&d,result.report,cancel);
        // A writer refusal is not a read fault. Job cancellation wins below.
        if(!ok && !d.rejected && (job || !cancel)) result.state=FileState::read_failed;
        if(chart) {
            result.report.records=d.selected;
            if(ok && !d.selected) {result.empty=true;ok=false;}
            for(int i=0;ok && i<chart->n;i++) {
                auto &seen=d.scanned[i];
                auto &expected=chart->source[i];
                if(seen.count!=expected.count || seen.sequence!=expected.sequence) {
                    result.empty=true;ok=false;
                }
            }
        }
    }
    if(!d.close(ok)) ok=false;
    result.parts=d.parts;
    char src[208];
    const bool single=d.parts==1;
    if(single) d.name(src,1);
    const char *from=single?src:d.folder,*to=single?one:many;
    bool moved=false;
    {
        SegmentLock lock;
        if(!d.current()) {ok=false;result.state=FileState::read_failed;}
        if(ok && job) {
            job->volumes(d.parts);
            if(!job->claim(CopyControl::publish)) ok=false;
        }
        if(ok) moved=rename(from,to)==0;
    }
    // Never clean either name after an uncertain FAT rename. Both may
    // still refer to the same cluster chain. Verify outside SegmentLock.
    if(ok && moved && !single) staging.finish();
    bool uncertain=isolated() || d.close_fault || (ok && (!moved || !d.published(from,to)));
    if(!uncertain && ok && single) {
        // Removing the staging directory can rewrite the same FAT directory
        // sector as the final CSV. Check that the public entry survived.
        struct stat info{};
        uncertain=!d.verify(to,&staging) || !d.current() || card_stat(to,&info) || !d.file_size(info,0) || !d.current();
    }
    if(uncertain) {
        // This includes a failed close during abort. Neither rename nor
        // delete this target. Losing more holders can stall acquisition.
        result.close_fault=d.close_fault;
        result.state=FileState::unconfirmed;
        result.uncertain_id=identifier;
        result.uncertain_epoch=d.epoch;
        result.parts=0;result.residue=true;
        return result;
    }
    if(!ok) {
        result.residue=!d.cleanup();
        result.parts=0;
        if(d.capacity==CopySpace::low) result.state=FileState::low_space;
        else if(d.capacity==CopySpace::unknown) result.state=FileState::space_unknown;
        else if(job && job->stopped()) result.state=FileState::cancelled;
        return result;
    }
    snprintf(result.name,sizeof(result.name),"%08lX%s",(unsigned long)identifier,result.parts==1?".CSV":"");
    result.rows=d.lines;
    result.state=FileState::done;
    return result;
}
CopyStatus copy_csv(const char *root,Span span,uint32_t identifier,CopySpace (*space)(),uint32_t limit,CopyControl *job,bool (*cancel)(),const ChartCapture *chart) {
    auto result=copy_attempt(root,span,identifier,space,limit,job,cancel,chart);
    // A cleanup fault may follow a successful rename. Never certify
    // an output whose final directory state we can no longer check.
    if(result.state==FileState::done && isolated()) {
        result.state=FileState::unconfirmed;
        result.uncertain_id=identifier;
        result.uncertain_epoch=result.report.epoch;
        result.name[0]=0;result.parts=0;result.rows=0;result.residue=true;
    }
    // Close the stop race on every exit, including stat and mkdir failures.
    // A failed close still requires preserving both names and the warning.
    if(job && !job->claim(CopyControl::settled) && job->stopped() && result.state!=FileState::unconfirmed)
        result.state=FileState::cancelled;
    return result;
}
bool csv_range(const char *query,Span &span,CsvFormat *format) {
    if(!query) return false;
    Span out{};
    CsvFormat parsed=CsvFormat::legacy;
    Zone offset{};
    unsigned seen=0;
    while(*query) {
        if(format && !strncmp(query,"format=",7)) {
            if((seen&8) || (query[7]!='1' && query[7]!='2')) return false;
            parsed=query[7]=='2'?CsvFormat::source:CsvFormat::legacy;
            seen|=8;query+=8;
            if(*query && (*query!='&' || !*++query)) return false;
            continue;
        }
        if(!strncmp(query,"offset=",7)) {
            if(seen&4) return false;
            seen|=4;query+=7;
            int sign=*query=='-'?-1:1;
            if(sign<0) ++query;
            size_t len=strcspn(query,"&");
            if(!len || len>3) return false;
            for(size_t i=0;i<len;i++) {
                if(*query<'0' || *query>'9') return false;
                offset.minutes=offset.minutes*10+(*query++-'0');
            }
            offset.minutes*=sign;
            if(!offset.valid() || (*query && !*++query)) return false;
            continue;
        }
        bool end=strncmp(query,"to=",3)==0;
        if(!end && strncmp(query,"from=",5)!=0) return false;
        unsigned bit=end?2:1;
        if(seen&bit) return false;
        seen|=bit;
        query+=end?3:5;
        size_t len=strcspn(query,"&");
        if(len) {
            if(len!=10) return false;
            char value[11]{};
            memcpy(value,query,len);
            int64_t date;
            if(!date_utc(value,date)) return false;
            if(end) out.until_ms=date+86400000LL;else out.from_ms=date;
        }
        query+=len;
        if(*query && !*++query) return false;
    }
    if(out.until_ms && out.from_ms>=out.until_ms) return false;
    if(out.from_ms) out.from_ms-=offset.delta();
    if(out.until_ms) out.until_ms-=offset.delta();
    span=out;
    if(format) *format=parsed;
    return true;
}
bool date_utc(const char *text,int64_t &ms) {
    if(!text || strlen(text)!=10 || text[4]!='-' || text[7]!='-') return false;
    int y=0,m=0,d=0;
    for(int i=0;i<10;i++) {
        if(i==4 || i==7) continue;
        if(text[i]<'0' || text[i]>'9') return false;
        auto &v=i<4?y:i<7?m:d;
        v=v*10+text[i]-'0';
    }
    if(y<2000 || y>2099 || m<1 || m>12) return false;
    int len[]={31,28+(y%4==0),31,30,31,30,31,31,30,31,30,31};
    if(d<1 || d>len[m-1]) return false;
    int days=10957+365*(y-2000)+(y-1997)/4+d-1;
    for(int i=0;i<m-1;i++) days+=len[i];
    ms=86400000LL*days;return true;
}
bool minute_utc(const char *text,int64_t &ms) {
    if(!text || strlen(text)!=16 || text[10]!=' ' || text[13]!=':') return false;
    char day[11]{};
    memcpy(day,text,10);
    int64_t date;
    if(!date_utc(day,date)) return false;
    for(int k=11;k<16;k++) if(k!=13 && (text[k]<'0'||text[k]>'9')) return false;
    int h=10*(text[11]-'0')+text[12]-'0',m=10*(text[14]-'0')+text[15]-'0';
    if(h>=24 || m>=60) return false;
    ms=date+60000LL*(h*60+m);return true;
}
// One directory pass for up to 65535 ascending segment numbers (about 256 GiB).
// Sparse higher IDs and low-memory builds retain the bounded batch fallback.
struct Directory {
    // Check unseen IDs before every fallback batch. Enumeration order varies.
    // One replacement changes sum. Mix IDs before adding the second checksum:
    // even both first moments coincide for {65,69,70} and {66,67,71}.
    // Bounded accidental-change detection, not proof of file identity.
    struct Suffix {
        uint64_t sum=0,check=0;
        uint32_t count=0;
        static uint64_t mix(uint64_t v) {
            // SplitMix64 finalizer. All arithmetic wraps modulo 2^64.
            v=(v^(v>>30))*0xbf58476d1ce4e5b9ULL;
            v=(v^(v>>27))*0x94d049bb133111ebULL;
            return v^(v>>31);
        }
        void add(uint32_t id){++count;sum+=id;check+=mix(id);}
        void consume(uint32_t id){--count;sum-=id;check-=mix(id);}
        bool matches(const Suffix &s) const {return count==s.count && sum==s.sum && check==s.check;}
    } pending;
    uint8_t *bitmap=nullptr;
    static constexpr uint32_t limit=65536;
    void mark(uint32_t id) {bitmap[id/8]|=uint8_t(1u<<(id%8));}
    // Up to 64 segment names already fit in the sorted batch on the stack.
    // At the first overflow the list still contains all preceding IDs.
    // If allocation fails, keep the checked directory re-enumeration path.
    void start(const uint32_t (&list)[64]) {
#ifdef ESP_PLATFORM
        bitmap=static_cast<uint8_t*>(heap_caps_calloc(limit/8,1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
        bitmap=static_cast<uint8_t*>(calloc(limit/8,1));
#endif
        if(bitmap) for(auto id:list)mark(id);
    }
    ~Directory() {free(bitmap);}
    int next(uint32_t after,uint32_t last,uint32_t (&list)[64]) const {
        int count=0;
        for(uint32_t v=after+1;v<=last && count<64;++v)
            if(bitmap[v/8]&(1u<<(v%8))) list[count++]=v;
        return count;
    }
};
static int batch(LogSource &source,const char *dir,uint32_t after,uint32_t &last,uint32_t (&list)[64],
                 Directory &ids,bool (*cancel)()) {
    if(last && last<Directory::limit && ids.bitmap) return ids.next(after,last,list);
    if(!source.directory(dir)) return -1;
    bool ok=false;
    int n=0;
    bool initial=!last;
    Directory::Suffix seen_ids{};
    unsigned seen=0;
    for(;;) {
        if(!(seen++%128) && cancel && cancel()) {source.closed();return -1;}
        auto e=source.next(ok);
        if(!e) break;
        uint32_t v;
        if(!segment_id(e,v)) {source.closed();return -1;}
        if(!v) continue;
        if(initial && v>last) last=v;
        if(initial && last<Directory::limit) {
            if(seen_ids.count==64)ids.start(list);
            if(ids.bitmap)ids.mark(v);
        }
        if(v<=after || v>last) continue;
        seen_ids.add(v);
        int j=n;
        while(j>0 && list[j-1]>v) {
            if(j<64) list[j]=list[j-1];
            --j;
        }
        if(j<64) list[j]=v;
        if(n<64) ++n;
    }
    if(!source.closed() || !ok) return -1;
    if(initial) ids.pending=seen_ids;
    else if(!ids.pending.matches(seen_ids)) return -1;
    return n;
}
static bool outside(const SegmentRange &range,Span span) {
    return (span.from_ms || span.until_ms) &&
           (!range.first || range.last<span.from_ms || (span.until_ms && range.first>=span.until_ms));
}
// Only the highest-numbered segment can still grow. Do not keep it open while
// rendering a result or sending CSV to a slow phone.
struct BlockReader {
    LogSource source;
    static constexpr size_t block=16384;
    size_t next_tail=0;
    uint8_t *data=nullptr;
    // Keep the full signature without requiring an aligned uint64_t array
    // for every variable-length tail. The PSRAM byte heap is 4-aligned.
    struct Check {
        uint32_t words[2];
        void set(uint64_t value) {memcpy(words,&value,sizeof value);}
        uint64_t get() const {uint64_t value;memcpy(&value,words,sizeof value);return value;}
    };
    static_assert(sizeof(Check)==sizeof(uint64_t) && alignof(Check)<=4);
    Check *checks=nullptr;
    ~BlockReader() {free(checks);free(data);}
    bool prepare() {
        if(!data) {
#ifdef ESP_PLATFORM
            data=static_cast<uint8_t*>(heap_caps_malloc(block,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
            data=static_cast<uint8_t*>(malloc(block));
#endif
            if(!data) return false;
        }
        return true;
    }
    // Detect an accidental change between snapshot and delivery. Fold all
    // bytes in order, including errors, padding and the stored row checks.
    // Not authentication or evidence of physical media identity.
    uint64_t signature(size_t length) const {
        uint64_t result=length;
        for(size_t i=0;i<length;) {
            uint32_t v=0;
            auto n=length-i<sizeof v?length-i:sizeof v;
            memcpy(&v,data+i,n);
            result=(result^v)*1099511628211ULL;
            i+=n;
        }
        return result;
    }
    // Both passes must select exactly the same blocks. The single reader
    // updates ranges only after consuming their complete block in pass two.
    static bool skip(const TimeIndex *index,uint32_t id,size_t pos,size_t end,Span span) {
        if(!index || pos>=segment_size || pos+block>end) return false;
        auto &range=index->tail_blocks[pos/block];
        return range.id==id && outside(range,span);
    }
    bool pin(const char *path,size_t end,uint32_t epoch,Report &report,bool (*cancel)(),
             const TimeIndex *index,uint32_t id,Span span) {
        if(end<=block) return true;
        if(index) {
            unsigned wanted=0;
            for(size_t pos=0;pos<end && wanted<2;pos+=block)
                if(!skip(index,id,pos,end,span)) ++wanted;
            if(wanted<2) return true;
        }
        if(!prepare() || end>recoverable_size || checks) return false;
        size_t bytes=((end+block-1)/block)*sizeof(*checks);
#ifdef ESP_PLATFORM
        checks=static_cast<Check*>(heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
        checks=static_cast<Check*>(malloc(bytes));
#endif
        if(!checks) return false;
        for(size_t pos=0;pos<end;pos+=block) {
            if(skip(index,id,pos,end,span)) continue;
            if(epoch!=Journal::epoch() || (cancel && cancel())) return false;
            const size_t len=end-pos<block?end-pos:block;
            ++report.payload_reads;
            {
                SegmentLock lock;
                auto f=source.input(path);
                if(!f) return false;
                bool ok=source.seek(f,pos) && source.read_exact(f,data,len);
                if(!source.close_file(f) || !ok) return false;
            }
            checks[pos/block].set(signature(len));
        }
        return epoch==Journal::epoch();
    }
    // Closed segments are immutable. Reuse the tail buffer but don't hold the
    // writer lock, and never expose the previous block after a short read.
    bool sealed(LogSource::File *f,size_t pos,size_t end,Entry &item,Report &report) {
        if(!prepare()) return false;
        const auto offset=pos%block;
        if(!offset) {
            ++report.payload_reads;
            const size_t len=end-pos<block?end-pos:block;
            if(!source.read_exact(f,data,len)) return false;
        }
        memcpy(&item,data+offset,sizeof(item));
        return true;
    }
    bool load(const char *path,size_t pos,size_t len) {
        bool changed=false;
        {
            SegmentLock lock;
            auto f=source.input(path);
            if(!f) return false;
            // The active segment is reopened between blocks. Check the last
            // delivered record again before exposing any of the new block.
            // A skipped block offers no witness. This does not identify a card.
            const bool adjacent=pos && pos==next_tail;
            Entry seam{};
            bool ok=source.seek(f,pos-(adjacent?sizeof seam:0));
            if(ok && adjacent) {
                ok=source.read_exact(f,&seam,sizeof seam);
                changed=ok && memcmp(&seam,data+block-sizeof seam,sizeof seam);
            }
            if(ok && !changed) ok=source.read_exact(f,data,len);
            if(!source.close_file(f) || !ok) return false;
        }
        if(changed || (checks && checks[pos/block].get()!=signature(len))) {
            Journal::discontinuity();
            return false;
        }
        return true;
    }
    bool entry(const char *path,size_t pos,size_t end,Entry &item,Report &report) {
        if(!prepare()) return false;
        size_t offset=pos%block;
        if(!offset) {
            ++report.payload_reads;
            size_t len=end-pos<block?end-pos:block;
            if(!load(path,pos,len)) return false;
            next_tail=pos+len;
        }
        memcpy(&item,data+offset,sizeof(item));return true;
    }
};
static void include(SegmentRange &range,int64_t first,int64_t last) {
    if(first && (!range.first || first<range.first)) range.first=first;
    if(last>range.last) range.last=last;
}
bool visit(const char *root,Span span,Visit yield,void *ctx,Report &r,bool (*cancel)(),TimeIndex *index) {
    r={};
    if(isolated() || !yield || !root || span.from_ms<0 || span.until_ms<0 ||
        (span.until_ms && span.until_ms<=span.from_ms)) return false;
    // One reader owns this index. The mounted library only grows, so ranges
    // that decoded every row remain valid. A failed row may become readable.
    // Sample the size before scanning: additions during this visit will
    // trigger invalidation on the next visit as well.
    const auto published=catalog?catalog->size():0u;
    const auto epoch=Journal::epoch();
    r.epoch=epoch;
    if(index) {
        auto revision=Journal::index_revision();
        if(index->epoch!=epoch || index->index_revision!=revision) {
            memset(&index->segments,0,sizeof index->segments);
            memset(index->tail_blocks,0,sizeof index->tail_blocks);
            index->epoch=epoch;
            index->index_revision=revision;
        }
        if(index->published_models!=published) {
            index->segments.invalidate_bad();
            for(auto &b:index->tail_blocks) if(b.bad) b={};
            index->published_models=published;
        }
    }
    char dir[160],path[192];
    if(snprintf(dir,sizeof(dir),"%s/HC7LOG",root)>=int(sizeof(dir))) return false;
    uint32_t after=0,last=0,list[64];
    size_t tail=0;
    Directory ids;
    BlockReader reader;
    auto &source=reader.source;
    if(!source.prepare()) return false;
    do {
        int n=batch(source,dir,after,last,list,ids,cancel);
        if(n<0) return false;
        if(!n) return !last && epoch==Journal::epoch();
        if(!after) {
            snprintf(path,sizeof(path),"%s/%08lX.HC7",dir,(unsigned long)last);
            SegmentLock lock;
            struct stat info{};
            if(card_stat(path,&info) || info.st_size<0 || uint64_t(info.st_size)>recoverable_size) return false;
            // Capture both lengths while the writer is excluded. Later
            // legitimate appends must not alter this visit's cutoff.
            auto current=source.input(path);
            if(!current) return false;
            bool exact=source.length(current,size_t(info.st_size));
            if(!source.close_file(current) || !exact) return false;
            tail=size_t(info.st_size);
        }
        for(int j=0;j<n;j++) {
            if(epoch!=Journal::epoch() || (cancel && cancel())) return false;
            if(list[j]<=after || !ids.pending.count) return false;
            after=list[j];
            ids.pending.consume(after);
            const auto cached=index?index->segments.get(SealedIndex::slot(after)):SegmentRange{};
            if(cached.id==after && outside(cached,span)) {
                r.corrupt+=cached.bad;
                r.undated+=cached.undated;
                ++index->skipped;
                ++r.sealed_skips;
                continue;
            }
            SegmentRange range{},block{};
            static_assert(BlockReader::block%sizeof(Entry)==0);
            auto before=r;
            size_t consumed=0;
            snprintf(path,sizeof(path),"%s/%08lX.HC7",dir,(unsigned long)after);
            // HCT1 checks its footer, not the preceding records. Only trust
            // ranges built from the body in this index generation.
            // Legacy closed segments can be smaller than the 4 MiB limit.
            // Snapshot their actual length before streaming. EOF alone cannot
            // distinguish the real end from an interrupted SD read.
            size_t end=tail;
            if(after!=last) {
                struct stat info{};
                if(card_stat(path,&info) || info.st_size<0 || uint64_t(info.st_size)>recoverable_size) return false;
                end=size_t(info.st_size);
            }
            if(after==last && !reader.pin(path,end,epoch,r,cancel,index,after,span)) return false;
            auto f=after==last?nullptr:source.input(path);
            if(after!=last && !f) return false;
            // A closed, apparently short segment may have lost a whole row
            // from its directory size. Cross-check the stream before sending
            // its prefix. The active tail can legitimately grow after capture.
            if(f && end!=segment_size && (!source.length(f,end) || !source.seek(f,0))) {
                source.close_file(f);
                return false;
            }
            bool ok=true;
            for(size_t pos=0;pos<end;pos+=sizeof(Entry)) {
                if(!(pos%8192) && (epoch!=Journal::epoch() || (cancel && cancel()))) {ok=false;break;}
                const auto offset=pos%BlockReader::block;
                auto hit=!f && index && pos<segment_size?&index->tail_blocks[pos/BlockReader::block]:nullptr;
                if(hit && !offset) {
                    if(BlockReader::skip(index,after,pos,tail,span)) {
                        include(range,hit->first,hit->last);
                        r.corrupt+=hit->bad;r.undated+=hit->undated;
                        ++index->skipped_blocks;
                        consumed+=BlockReader::block;
                        pos+=BlockReader::block-sizeof(Entry);
                        continue;
                    }
                    block={};block.id=after;
                }
                Entry e{};
                if(pos+sizeof(e)>end) {++r.corrupt;break;}
                if(!(f?reader.sealed(f,pos,end,e,r):reader.entry(path,pos,end,e,r))) {
                    ok=false;
                    break;
                }
                consumed+=sizeof(e);
                if(pos+sizeof(Entry)==segment_size) {
                    Seal seal{};
                    if(seal.read(e,after)) {
                        if(hit) *hit=block;
                        continue;
                    }
                }
                Stored w{};
                bool valid=decode_entry(e,w,published);
                if(hit) {
                    if(!valid) ++block.bad;
                    else if(!w.epoch_ms) ++block.undated;
                    else include(block,w.epoch_ms,w.epoch_ms);
                    if(offset+sizeof(Entry)==BlockReader::block) *hit=block;
                }
                if(!valid) {++r.corrupt;continue;}
                include(range,w.epoch_ms,w.epoch_ms);
                if(!w.epoch_ms) {
                    ++r.undated;
                    if(span.from_ms || span.until_ms) continue;
                }
                if(w.epoch_ms<span.from_ms || (span.until_ms && w.epoch_ms>=span.until_ms)) continue;
                if(!yield(w,ctx)) {ok=false;break;}
                ++r.records;
            }
            if((f && !source.close_file(f)) || !ok) return false;
            if(index && consumed==segment_size && end==segment_size) {
                range.id=after;
                // Keep report totals full-width. Never publish an impossible
                // per-segment count if a future reader changes the invariant.
                const auto bad=r.corrupt-before.corrupt,unknown=r.undated-before.undated;
                constexpr size_t rows=segment_size/sizeof(Entry);
                if(bad>rows || unknown>rows-bad) return false;
                range.bad=uint16_t(bad);
                range.undated=uint16_t(unknown);
                index->segments.remember(range);
            }
        }
    } while(after!=last);
    return !ids.pending.count && epoch==Journal::epoch();
}
static bool row(const Stored &w,void *context) {
    auto &target=*static_cast<Writer*>(context);
    auto &s=w.snap;
    auto &v=s.window;
    char iso[26]{};
    if(target.precise || w.epoch_ms) {
        if(!csv_utc(w.epoch_ms,iso)) return false;
        // Keep whole-second archive rows byte-compatible. Never truncate a cut
        // between seconds, e.g. when time is corrected or a plan is changed.
        if(!target.precise && !(w.epoch_ms%1000)) {iso[19]='Z';iso[20]=0;}
    }
    const auto &alarm=v.alarm;
    for(int j=0;j<width+int(alarm.rows());j++) {
        char values[120]=",,,",line[330];
        const char *key,*unit="";
        unsigned long samples=v.good,errors=v.errors;
        if(j>=width) {
            const bool event=j>width;
            key=event?"warning_nonzero":"warning";
            samples=event?alarm.nonzero:alarm.received;
            errors=v.good+v.errors-alarm.received;
            if(event || alarm.known) snprintf(values,sizeof(values),",,,%u",unsigned(event?alarm.last_nonzero:alarm.last));
        } else {
            if(!(s.sensor.selected&(1u<<j))) continue;
            auto &m=lookup(s.sensor.protocol)->field[j];
            key=m.key;unit=m.unit;
            if(v.good) snprintf(values,sizeof(values),"%.9g,%.9g,%.9g,%.9g",
                v.sum[j]/v.good,double(v.low[j]),double(v.high[j]),double(v.last[j]));
        }
        int n=snprintf(line,sizeof(line),"%s,%08lX,%lld,%lld,%u,%s,%s,%lu,%lu,%s,%s\r\n",
            iso,(unsigned long)w.session,(long long)s.end_ms,(long long)(s.end_ms-v.start_ms),
            s.sensor.address,key,unit,samples,errors,values,basis_name(w.basis));
        if(target.precise) {
            if(n<2 || n>=int(sizeof line) || j>=width) return false;
            const char *title=lookup(s.sensor.protocol)->field[j].title;
            n-=2;
            int extra=snprintf(line+n,sizeof(line)-n,",%u,%s\r\n",unsigned(s.sensor.protocol),title);
            if(extra<0) return false;
            n+=extra;
        } else if(target.format==CsvFormat::source) {
            if(n<2 || n>=int(sizeof line)) return false;
            // Only extension records have a verified catalog identity. In
            // built-in pH records those same bytes may contain alarm flags.
            char model[10]{};
            if(unsigned(s.sensor.protocol)>3) {
                auto stamp=model_stamp(s.sensor.protocol);
                if(!stamp) return false;
                snprintf(model,sizeof model,"M%08lX",(unsigned long)stamp);
            }
            n-=2;
            int extra=snprintf(line+n,sizeof(line)-n,",%u,%s,%s\r\n",
                unsigned(s.sensor.protocol),model,j<width?"measurement":"alarm");
            if(extra<0) return false;
            n+=extra;
        }
        if(n<=0 || n>=int(sizeof(line)) || !target.send(line,size_t(n),target.ctx)) return false;
        if(target.lines) ++*target.lines;
    }
    return true;
}
bool csv(const char *root,Span span,Send send,void *ctx,Report &r,bool (*cancel)(),uint64_t *lines,CsvFormat format) {
    if(lines) *lines=0;
    if(!send || (format!=CsvFormat::legacy && format!=CsvFormat::source)) return false;
    Writer out{send,ctx,lines,false,format};
    auto header=format==CsvFormat::source?source_header:csv_header;
    return !isolated() && send(header,strlen(header),ctx) && visit(root,span,row,&out,r,cancel);
}
}
