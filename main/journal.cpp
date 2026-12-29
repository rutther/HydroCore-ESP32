#include "journal.hpp"
#include "catalog.hpp"
#include "audit.hpp"
#include "segment_lock.hpp"
#include "allocation_lock.hpp"
#include "card_directory.hpp"
#include "storage.hpp"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#include "diskio_sdmmc.h"
#include "bsp/esp-bsp.h"
#if !CONFIG_FATFS_FS_LOCK
#error "The journal close probe needs FatFs file locking"
#endif
#endif
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace hc {
#ifdef ESP_PLATFORM
SemaphoreHandle_t SegmentLock::mutex;
#endif
static void put(uint8_t *b,uint64_t v,int n=4){
    for(int i=0;i<n;i++) b[i]=uint8_t(v>>(8*i));
}
static uint64_t get(const uint8_t *b,int n=4){
    uint64_t v=0;
    for(int i=0;i<n;i++) v|=uint64_t(b[i])<<(8*i);
    return v;
}
void Seal::include(int64_t utc) {
    ++count;
    if(!utc) {++undated;return;}
    if(!first || utc<first) first=utc;
    if(utc>last) last=utc;
}
Entry Seal::encode() const {
    Entry e{};
    auto b=e.bytes;
    memcpy(b,"HCT1",4);
    put(b+4,segment);put(b+8,count);put(b+12,undated);
    put(b+16,first,8);put(b+24,last,8);
    put(b+124,checksum(b,124));
    return e;
}
bool Seal::read(const Entry &e,uint32_t id) {
    auto b=e.bytes;
    if(!id || memcmp(b,"HCT1",4) || get(b+4)!=id || get(b+8)!=samples_per_seal ||
       get(b+124)!=checksum(b,124)) return false;
    auto missing=get(b+12),lo=get(b+16,8),hi=get(b+24,8);
    if(missing>samples_per_seal || lo>hi || hi>INT64_MAX ||
       (missing==samples_per_seal ? hi!=0 : lo==0)) return false;
    *this={id,samples_per_seal,uint32_t(missing),int64_t(lo),int64_t(hi)};
    return true;
}
static void real(uint8_t *b,float value) {
    uint32_t bits;memcpy(&bits,&value,4);put(b,bits);
}
static float load(const uint8_t *b){
    uint32_t bits=uint32_t(get(b));
    float v;memcpy(&v,&bits,4);return v;
}
// Legacy zero encodes a complete period in both HCW versions. "0MS!" is
// outside the supported duration range and denotes one instantaneous sample.
static constexpr uint32_t instant_ms=0x21534d30u;
static bool valid_span(const Snapshot &s) {
    const auto &w=s.window;
    uint64_t n=uint64_t(w.good)+w.errors;
    return n && n<=UINT32_MAX && w.start_ms>=0 && s.end_ms>=w.start_ms &&
        s.end_ms-w.start_ms<=1000LL*s.sensor.persist_s && (w.start_ms!=s.end_ms || n==1);
}
// The wire stores a rounded float mean. Check that value directly on both
// paths, without recomputing a second mean for each historical point.
static bool valid_field_stats(const Window &w,int i,float mean) {
    const float lo=w.low[i],hi=w.high[i],last=w.last[i];
    return isfinite(lo) && isfinite(hi) && lo<=mean && mean<=hi &&
           lo<=last && last<=hi && (w.good!=1 || lo==hi);
}
static bool valid_alarm(const Window &w) {
    const auto &a=w.alarm;
    const auto total=uint64_t(w.good)+w.errors;
    return !((!a.received && a.known) || a.received>total || a.received<w.good ||
             a.nonzero>a.received || bool(a.nonzero)!=bool(a.last_nonzero) ||
             (!a.known && (a.last || a.received==total)) ||
             (a.last && a.last!=a.last_nonzero) ||
             (a.known && !a.last && a.nonzero==a.received));
}
Entry encode_entry(const Stored &data){
    Entry out{};
    auto p=out.bytes;
    const auto &s=data.snap;
    const auto &w=s.window;
    if(s.index<0 || s.index>=slots || validate_sensor(s.sensor)!=Error::ok ||
       !valid_span(s) || data.basis>TimeBasis::estimated || data.epoch_ms<0 ||
       (data.basis!=TimeBasis::legacy && ((data.basis==TimeBasis::unsynced)!=(data.epoch_ms==0)))) return out;
    static_assert(slots<=16);
    memcpy(p,data.basis==TimeBasis::legacy?"HCW1":"HCW2",4);
    put(p+4,data.session);
    put(p+8,s.end_ms,8);put(p+16,data.epoch_ms,8);
    p[24]=uint8_t(s.index|(uint8_t(data.basis)<<4));
    p[25]=uint8_t(s.sensor.protocol);
    p[26]=s.sensor.address;p[27]=s.sensor.selected;
    put(p+28,s.sensor.period_s,2);put(p+30,s.sensor.persist_s,2);
    put(p+32,w.good);put(p+36,w.errors);
    if(w.good) for(int i=0;i<width;i++) if(s.sensor.selected&(1<<i)) {
        auto f=p+40+16*i;
        const float mean=float(w.sum[i]/w.good);
        if(!valid_field_stats(w,i,mean)) return {};
        real(f,mean);real(f+4,w.low[i]);
        real(f+8,w.high[i]);real(f+12,w.last[i]);
    }
    if(auto id=model_stamp(s.sensor.protocol)) put(p+104,id);
    // pH has three measurements. Older readers ignore both unselected slots.
    if(s.sensor.protocol==Protocol::ph && w.alarm.tracked) {
        if(!valid_alarm(w)) return {};
        auto &a=w.alarm;
        memcpy(p+88,"A701",4);
        put(p+92,a.received);put(p+96,a.nonzero);
        put(p+100,a.last,2);put(p+102,a.last_nonzero,2);
        p[104]=uint8_t(a.known);
    }
    put(p+120,s.end_ms==w.start_ms?instant_ms:uint32_t(s.end_ms-w.start_ms));
    put(p+124,checksum(p,124));
    return out;
}
bool decode_entry(const Entry &entry,Stored &data,unsigned published_limit){
    const auto p=entry.bytes;
    bool legacy=!memcmp(p,"HCW1",4);
    if((!legacy && memcmp(p,"HCW2",4)) || get(p+124)!=checksum(p,124)) return false;
    Stored tmp{};
    auto &s=tmp.snap;
    tmp.record_check=uint32_t(get(p+124));
    tmp.session=uint32_t(get(p+4));
    tmp.epoch_ms=int64_t(get(p+16,8));
    s.end_ms=int64_t(get(p+8,8));s.index=p[24]&15;
    if(s.index>=slots) return false;
    tmp.basis=TimeBasis(p[24]>>4);
    if(legacy) {
        if(tmp.basis!=TimeBasis::legacy) return false;
        if(!tmp.epoch_ms) tmp.basis=TimeBasis::unsynced;
    } else if(tmp.basis<TimeBasis::unsynced || tmp.basis>TimeBasis::estimated ||
              (tmp.basis==TimeBasis::unsynced)!=(tmp.epoch_ms==0)) return false;
    s.sensor={Protocol(p[25]),p[26],p[27],0,uint16_t(get(p+28,2)),uint16_t(get(p+30,2))};
    if(unsigned(s.sensor.protocol)>3) {
        const auto *model=catalog?catalog->get(unsigned(s.sensor.protocol),published_limit):nullptr;
        if(!model || !model->identity || get(p+104)!=model->identity) return false;
    }
    if(validate_sensor(s.sensor)!=Error::ok||tmp.epoch_ms<0||
       s.end_ms<0) return false;
    auto &w=s.window;
    auto duration=get(p+120);
    w.good=uint32_t(get(p+32));w.errors=uint32_t(get(p+36));
    if(!duration) duration=s.sensor.persist_s*1000u;
    else if(duration==instant_ms && uint64_t(w.good)+w.errors==1) duration=0;
    if(duration>s.sensor.persist_s*1000u || duration>uint64_t(s.end_ms)) return false;
    w.start_ms=s.end_ms-int64_t(duration);
    if((!w.good && !w.errors) || w.good>UINT32_MAX-w.errors) return false;
    if(w.good) for(int i=0;i<width;i++) if(s.sensor.selected&(1<<i)){
        auto f=p+40+16*i;
        const float mean=load(f);
        w.low[i]=load(f+4);w.high[i]=load(f+8);w.last[i]=load(f+12);
        if(!valid_field_stats(w,i,mean)) return false;
        w.sum[i]=double(mean)*w.good;
    }
    if(s.sensor.protocol==Protocol::ph) {
        static constexpr uint8_t empty[32]={};
        if(memcmp(p+88,empty,sizeof empty)) {
            if(memcmp(p+88,"A701",4) || p[104]>1 || memcmp(p+105,empty,15)) return false;
            auto &a=w.alarm;
            a.tracked=true;
            a.received=uint32_t(get(p+92));a.nonzero=uint32_t(get(p+96));
            a.last=uint16_t(get(p+100,2));a.last_nonzero=uint16_t(get(p+102,2));a.known=p[104]!=0;
            if(!valid_alarm(w)) return false;
        }
    }
    data=tmp;return true;
}
static bool durable(FILE *f){
    if(fflush(f)) return false;
#ifdef _WIN32
    return _commit(_fileno(f))==0;
#else
    return fsync(fileno(f))==0;
#endif
}
#include "audit.inc"
// Called only after a successful flush and sync on the original handle.
// A read cannot prove that a short write or failed sync made it to disk.
// The segment lock is still held. Check both the offset and exact EOF.
static bool verify_closed(const char *path,long offset,const Entry &data,const Seal *sealed) {
    FILE *in=fopen(path,"rb");
    if(!in) return false;
    auto match=[&](const Entry &expected) {
        Entry actual{};
        return fread(&actual,1,sizeof(actual),in)==sizeof(actual) &&
               !memcmp(&actual,&expected,sizeof(actual));
    };
    const bool verified=fseek(in,offset,SEEK_SET)==0 && match(data) &&
        (!sealed || match(sealed->encode())) && fgetc(in)==EOF && feof(in) && !ferror(in);
    return fclose(in)==0 && verified;
}
void Journal::discontinuity() {
    SegmentLock lock;
    __atomic_add_fetch(&generation,1u,__ATOMIC_ACQ_REL);
}
void Journal::observe_free(uint64_t bytes) {
    // A successful capacity query can also carry a hard stop. Invalidate
    // writer credits only. A full card is still readable by long downloads.
    if(bytes>=journal_floor) return;
    SegmentLock lock;
    __atomic_add_fetch(&low,1u,__ATOMIC_ACQ_REL);
}
bool Journal::released() const {
    if(!pending_close[0]) return true;
    // No create, truncate, append or payload writes. FatFs rejects this
    // exact open while the old writer (or a reader) still owns the file.
    // Never close the failed descriptor again: VFS has already freed it.
    int fd=open(pending_close,O_WRONLY);
    return fd>=0 && close(fd)==0;
}
bool Journal::capacity(Recorder &writer,int64_t now,bool accessible,uint64_t bytes,CapacityProbe observed) {
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
    // The sole writer owns this directory. Never hold the segment lock
    // while waiting to release it. Check the capacity epoch afterwards.
    const bool directory_ready=!accessible || listing.released();
#else
    constexpr bool directory_ready=true;
#endif
    SegmentLock lock;
    // A fault may have arrived while the filesystem was answering this
    // query. Never redeem a capacity observation across that boundary.
    if(isolated()) return false;
    auto latest=probe();
    if(observed.epoch!=latest.epoch || observed.space!=latest.space) {
        writer.capacity(now,observed.epoch==latest.epoch,0);
        writer.retry_now();
        return false;
    }
    const auto prior=writer.state();
    // Exclude live-tail readers for the single open/close only. A stale
    // capacity observation must not touch this path or clear its guard.
    const bool can_write=accessible && bytes>=journal_floor;
    const bool ready=can_write && directory_ready && released();
    writer.capacity(now,accessible,bytes);
    if(isolated()) return false;
    if(ready) pending_close[0]=0;
    else if(can_write) writer.written(now,false);
    const bool grant=writer.permitted();
    const bool recovered=prior==Media::inaccessible || prior==Media::full || prior==Media::write_error;
    if(grant?recovered:prior!=writer.state()) {
        __atomic_add_fetch(&generation,1u,__ATOMIC_ACQ_REL);
        if(grant) writer.grant=probe();
    } else if(!grant) {
        // A stable full card remains readable for a long transfer, but
        // the next independent query must not reuse pre-recheck ranges.
        __atomic_add_fetch(&reread,1u,__ATOMIC_ACQ_REL);
    }
    return true;
}
AppendResult Journal::store(const char *root,uint32_t session,const Snapshot &item,int64_t epoch_ms,
                            TimeBasis basis,const AppendAt *position,const Recorder *budget){
    // Rotate instead of truncating a torn tail. Never append behind an incomplete record.
    char path[sizeof pending_close];
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
    static_assert(sizeof path==sizeof(BSP_SD_MOUNT_POINT "/HC7LOG/FFFFFFFF.HC7"));
    if(!bsp_sdcard || !root || strcmp(root,BSP_SD_MOUNT_POINT)) return AppendResult::not_started;
#endif
    Entry e=encode_entry({session,epoch_ms,item,basis});
    if(!e.bytes[0]) return AppendResult::invalid;
    if(pending_close[0]) {
        SegmentLock lock;
        if(seen!=epoch() || !released()) return AppendResult::not_started;
        pending_close[0]=0;
    }
    bool listed=false;
    if(!segment){
        if(snprintf(path,sizeof(path),"%s/HC7LOG",root)>=int(sizeof(path))) return AppendResult::not_started;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
        if(!listing.released()) return AppendResult::not_started;
#endif
        {
        SegmentLock lock;
        if(isolated()) return AppendResult::not_started;
        [[maybe_unused]] Staging writing;
#ifdef _WIN32
        int r=_mkdir(path);
#else
        int r=mkdir(path,0755);
#endif
        if(r!=0 && errno!=EEXIST) return AppendResult::not_started;
        }
        uint32_t highest=0;
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
        if(!listing.scan(ff_diskio_get_pdrv_card(bsp_sdcard),highest,segment_id)) return AppendResult::not_started;
#else
        DIR *dir=card_open(path);
        if(!dir) return AppendResult::not_started;
        errno=0;
        LogEntry listing;
        while(auto entry=listing.next(dir)) {
            uint32_t n;
            if(!segment_id(entry->d_name,n)) {closedir(dir);return AppendResult::not_started;}
            if(n>highest) highest=n;
        }
        bool ok=errno==0;
        if(closedir(dir)!=0 || !ok) return AppendResult::not_started;
#endif
        listed=highest!=0;
        segment=listed?highest:1;
    }
    SegmentLock lock;
    if(seen!=epoch() || (position && position->epoch!=seen)) return AppendResult::not_started;
    if(budget && !budget->permitted()) return AppendResult::not_started;
    if(isolated()) return AppendResult::not_started;
    [[maybe_unused]] Staging writing;
    while(segment){
        int len=snprintf(path,sizeof(path),"%s/HC7LOG/%08lX.HC7",root,(unsigned long)segment);
        if(len<0 || len>=int(sizeof(path))) return AppendResult::not_started;
        struct stat st{};
        bool create=card_stat(path,&st)!=0;
        if(create) {
            if(errno!=ENOENT || listed || expected) return AppendResult::not_started;
            st.st_size=0;
        }
        // A vanished or resized active segment breaks the single-writer
        // contract. No bytes issued: retain the queued window and rescan.
        if((!create && !listed && !expected) || st.st_size<0 || uint64_t(st.st_size)>recoverable_size ||
           (expected && uint64_t(st.st_size)!=expected)) return AppendResult::not_started;
        if(st.st_size%sizeof(Entry) || uint64_t(st.st_size)>=segment_size) {
            if(position && (st.st_size!=segment_size || segment+1u!=position->segment ||
                            position->offset)) return AppendResult::not_started;
            expected=0;listed=false;
            ++segment;
            continue;
        }
        if(position && (segment!=position->segment || uint64_t(st.st_size)!=position->offset ||
                        create!=(position->offset==0))) return AppendResult::not_started;
        // Never recreate a vanished existing file, or open a new part over
        // an unexpected file. fdopen does not truncate the descriptor.
        int flags=O_WRONLY|(create?(O_CREAT|O_EXCL):0);
#ifdef _WIN32
        flags|=O_BINARY;
#endif
        int fd=open(path,flags,0600);
        if(fd<0) return AppendResult::not_started;
        FILE *f=fdopen(fd,"wb");
        if(!f) {
            if(close(fd)) strcpy(pending_close,path);
            return AppendResult::not_started;
        }
        // A short directory size can make a full segment appear writable.
        // Verify the actual append offset before submitting even one byte.
        if(fseek(f,0,SEEK_END) || ftell(f)!=long(st.st_size)) {
            if(fclose(f)) strcpy(pending_close,path);
            return AppendResult::not_started;
        }
        // Only summarize a segment observed from byte zero by this writer.
        // A pre-existing prefix can include clock reversals, so it is never inferred.
        if(!st.st_size) {seal={};seal.segment=segment;}
        if(seal.segment!=segment || uint64_t(st.st_size)!=uint64_t(seal.count)*sizeof(Entry))
            seal={};
        bool ok=fwrite(&e,1,sizeof(e),f)==sizeof(e);
        if(ok && seal.segment) {
            seal.include(epoch_ms);
            if(seal.count==samples_per_seal) {
                auto footer=seal.encode();
                ok=fwrite(&footer,1,sizeof(footer),f)==sizeof(footer);
            }
        }
        const bool synced=ok && !ferror(f) && durable(f) && !ferror(f);
        const bool closed=fclose(f)==0;
        if(synced && closed) {
            expected=uint32_t(st.st_size)+sizeof(Entry)*(seal.count==samples_per_seal?2u:1u);
            return AppendResult::confirmed;
        }
        const bool verified=synced && !isolated() && !closed && verify_closed(path,long(st.st_size),e,
                              seal.count==samples_per_seal?&seal:nullptr);
        if(!closed && !verified) strcpy(pending_close,path);
        seal={};
        return verified?AppendResult::verified_after_close:AppendResult::uncertain;
    }
    return AppendResult::not_started;
}
}
