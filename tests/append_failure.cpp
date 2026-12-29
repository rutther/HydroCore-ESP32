// Host-only fault injection. Call the actual journal and read the resulting files.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <assert.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include "archive.hpp"
#include "segment_lock.hpp"
using namespace hc;
static int fault;
static unsigned attempt,readbacks;
static bool seed_prefix;
static bool denied,fail_release,watch_release,inside;
struct Exclusive {
    Exclusive(){assert(!inside);inside=true;}
    ~Exclusive(){inside=false;}
};
static unsigned release_checks,other_writers;
static int probe_fd=-1;
static const char sealed_path[]="locked/HC7LOG/00000001.HC7";
static FILE *read_guard(const char *path,const char *mode) {
    if(denied && !strcmp(path,sealed_path)) {errno=EACCES;return nullptr;}
    return fopen(path,mode);
}
static int guarded_open(const char *path,int flags,int perm=0600) {
    if(!strcmp(path,sealed_path) && !(flags&O_CREAT) && watch_release) {
        ++release_checks;
        assert(inside && flags==O_WRONLY);
        if(denied){errno=EACCES;return -1;}
        probe_fd=open(path,flags,perm);
        return probe_fd;
    }
    if(denied) ++other_writers;
    return open(path,flags,perm);
}
static int guarded_close(int fd) {
    auto rc=close(fd);
    if(fd==probe_fd) {
        assert(inside);probe_fd=-1;
        if(fail_release) {fail_release=false;errno=EIO;return -1;}
    }
    return rc;
}
static int sync_simulated(int fd) {
    if(seed_prefix) return 0; // Only for bulk creation, never at the tested transition.
    if(fault==7) {fault=0;return -1;}
#ifdef _WIN32
    return _commit(fd);
#else
    return fsync(fd);
#endif
}
static size_t reads(void *buf,size_t unit,size_t n,FILE *in) {
    ++readbacks;
    if(fault==6) {fault=0;return 0;}
    auto k=fread(buf,unit,n,in);
    if(fault==4 && k) {static_cast<unsigned char *>(buf)[0]^=1;fault=0;}
    return k;
}
static size_t writes(const void *buf, size_t unit, size_t count, FILE *f) {
    if(unit==1 && count==sizeof(Entry)) ++attempt;
    if(unit==1 && count==sizeof(Entry) && fault && fault<=2) {
        auto mode=fault;fault=0;
        size_t n=mode==1?37:count;
        assert(fwrite(buf,1,n,f)==n);
        return n-1; // write returned a short count, even if the whole entry landed
    }
    return fwrite(buf,unit,count,f);
}
static int closes(FILE *f) {
    int result=fclose(f);
    if(fault==9) {fault=0;denied=watch_release=true;return EOF;}
    if(fault==3 || fault==8) {fault=0;return EOF;}
    if(fault==4 || fault==6) return EOF;
    if(fault==5) {fault=8;return EOF;} // verification handle also failed on close
    return result;
}
#ifdef _WIN32
#define _commit sync_simulated
#else
#define fsync sync_simulated
#endif
#define fread reads
#define fclose closes
#define fwrite writes
static bool short_stat=false;
static int drift=0;
static int observed(const char *path,struct stat *out) {
    int rc=stat(path,out);
    if(!rc && short_stat) {out->st_size-=sizeof(Entry);short_stat=false;}
    if(!rc && drift) {out->st_size+=drift;drift=0;}
    return rc;
}
#define stat(path,out) observed(path,out)
#define fopen read_guard
#define open guarded_open
#define close guarded_close
#define SegmentLock Exclusive
#include "journal.cpp"
#undef SegmentLock
#undef close
#undef open
#undef fopen
#undef stat
#undef fwrite
#undef fclose
#undef fread
#ifdef _WIN32
#undef _commit
#else
#undef fsync
#endif
static bool collect(const Stored &r,void *p) {
    auto &mask=*static_cast<unsigned*>(p);
    unsigned id=unsigned(r.snap.end_ms)/10000;
    assert(id>=1 && id<=2 && !(mask&(1u<<id)));
    mask|=1u<<id;
    return true;
}
static void run(const char *base,int mode) {
    Journal writer;Recorder health;
    unsigned first=1, lost=0;
    fault=mode;attempt=readbacks=0;
    if(!mode) {
        auto f=fopen(base,"wb");assert(f && !fclose(f)); // file instead of a mounted directory
    }
    int final=mode?1:3;
    for(int pass=0;pass<=final;pass++) {
        if(pass==final && !mode) {
            assert(!remove(base));
#ifdef _WIN32
            assert(!_mkdir(base));
#else
            assert(!mkdir(base,0755));
#endif
        }
        auto t=pass*180000;
        assert(health.inspect(t));
        if(pass) {
            assert(writer.capacity(health,t-120000,true,0));
            assert(health.state()==Media::full && health.defer());
            assert(writer.capacity(health,t-60000,false,0));
            assert(health.state()==Media::inaccessible && health.defer());
        }
        assert(writer.capacity(health,t,true,128*journal_floor));
        if(pass) assert(health.permitted() && health.state()==Media::write_error);
        while(first<=2 && !health.defer()) {
            Snapshot s{};
            s.sensor={Protocol::ec,10,1,0,3,10};
            s.end_ms=first*10000;s.window.start_ms=s.end_ms-10000;
            s.window.good=1;
            const auto stamp=1704153600000LL+s.end_ms;
            auto result=writer.try_append(base,12,s,stamp,TimeBasis::network,nullptr,&health);
            bool ok=archived(result);
            if(first==1 && mode==3) assert(result==AppendResult::verified_after_close);
            assert(ok || result==(mode?AppendResult::uncertain:AppendResult::not_started));
            health.attempted(t,result);
            if(keep_queued(result)) break;
            ++first;
            if(!ok) ++lost;
            if(mode && first==2) assert(health.state()==Media::write_error);
        }
        if(pass<final) {
            assert(!health.permitted() && !health.inspect(t+59999));
            if(!mode) assert(first==1 && !attempt && !lost);
        }
    }
    assert(health.state()==Media::writable);
    unsigned found=0;
    Report report{};
    assert(visit(base,{},collect,&found,report));
    printf("%s windows=%u bad=%u mask=%u unconfirmed=%u\n",base,report.records,report.corrupt,found,lost);
    if(!mode) assert(found==6 && !report.corrupt && !lost);
    if(mode==1) assert(found==4 && report.corrupt==1 && lost==1);
    assert(attempt==2);
    if(mode>=2) assert(found==6 && report.corrupt==0 && lost==(mode==3?0u:1u));
    assert(readbacks==unsigned(mode>=3 && mode<=6));
}
static void test_tail(){
    Entry prefix{},raw{};raw.bytes[37]=231;
    Seal seal{13,samples_per_seal,0,1766200000000LL,1766200100000LL};
    Entry footer=seal.encode();
    auto file=fopen("footer.tmp","wb");assert(file);
    assert(fwrite(&prefix,1,128,file)==128 && fwrite(&raw,1,128,file)==128 && fwrite(&footer,1,128,file)==128);
    assert(!fclose(file));
    assert(verify_closed("footer.tmp",128,raw,&seal));
    assert(!verify_closed("footer.tmp",0,raw,&seal));
    assert(!verify_closed("footer.tmp",128,raw,nullptr));
    ++seal.last;
    assert(!verify_closed("footer.tmp",128,raw,&seal));
    file=fopen("footer.tmp","ab");assert(file && fputc('x',file)!=EOF && !fclose(file));
    --seal.last;
    assert(!verify_closed("footer.tmp",128,raw,&seal));
}
static void full_size(){
    Snapshot s{};s.sensor={Protocol::ec,10,1,0,3,10};s.end_ms=10000;s.window.good=1;
    auto row=encode_entry({7,1766400000000LL,s,TimeBasis::manual});
    const char *path="HC7LOG/00000001.HC7";
    auto f=fopen(path,"wb");
    assert(f && row.bytes[0]);
    for(unsigned i=0;i<segment_size/sizeof row;++i) assert(fwrite(&row,sizeof row,1,f)==1);
    assert(!fclose(f));
    Journal file;short_stat=true;
    auto status=file.try_append(".",11,s,1766400010000LL,TimeBasis::manual);
    struct stat info{};
    assert(!stat(path,&info));
    printf("understated full segment: bytes %lld result %d\n",(long long)info.st_size,int(status));fflush(stdout);
    assert(!short_stat && info.st_size==segment_size && status==AppendResult::not_started);
    assert(file.append(".",11,s,1766400010000LL,TimeBasis::manual));
    assert(!stat("HC7LOG/00000002.HC7",&info) && info.st_size==sizeof row);
}
static void seal_replacement() {
#ifdef _WIN32
    assert(!_mkdir("seal"));
#else
    assert(!mkdir("seal",0755));
#endif
    constexpr int64_t past=1766400000000LL,today=past+86400000;
    Snapshot s{};s.sensor={Protocol::ec,10,1,0,3,10};s.end_ms=10000;s.window.good=1;
    Journal log;
    seed_prefix=true;
    for(unsigned i=0;i<samples_per_seal-1;i++) assert(log.append("seal",10,s,past));
    seed_prefix=false;
    // Equal length with an earlier record replaced. A capacity fault was
    // observed by a separate worker while the writer still held credits.
    Journal::discontinuity();
    auto f=fopen("seal/HC7LOG/00000001.HC7","r+b");
    auto row=encode_entry({11,today,s,TimeBasis::manual});
    assert(f && fwrite(&row,1,sizeof row,f)==sizeof row && !fclose(f));
    assert(log.append("seal",11,s,past));
    assert(log.append("seal",11,s,today));
    assert(log.append("seal",11,s,past));
    Report r{};
    auto scan=[](const Stored &,void *) {return true;};
    assert(visit("seal",{},scan,nullptr,r) && r.records==samples_per_seal+2 && !r.corrupt);
    assert(visit("seal",{today,today+1},scan,nullptr,r) && r.records==2 && !r.corrupt);
    auto output=copy_csv("seal",{today,today+1},123);
    assert(output.state==FileState::done && output.rows==2);
    puts("PASS: pre-seal interruption: two records in date export, no old time range leaked");
}
static void position_guard() {
#ifdef _WIN32
    assert(!_mkdir("pin"));
#else
    assert(!mkdir("pin",0755));
#endif
    Snapshot s{};s.sensor={Protocol::ph,9,1,0,3,10};s.end_ms=10000;s.window.good=1;
    Journal writer;
    for(int i=0;i<4;i++) assert(writer.append("pin",1,s,10000));
    auto send=[&](AppendAt at){
        Journal cold;
        return cold.try_append("pin",1,s,10000,TimeBasis::manual,&at);
    };
    const int offsets[]={-1,1,-128,128,4194304-512};
    for(int diff:offsets) {
        drift=diff;
        assert(keep_queued(send({1,512,Journal::epoch()})) && !drift);
    }
    assert(keep_queued(send({1,384,Journal::epoch()})));
    assert(keep_queued(send({1,512,Journal::epoch()-1u})));
    assert(keep_queued(send({2,0,Journal::epoch()})));
    struct stat st{};
    assert(stat("pin/HC7LOG/00000002.HC7",&st) && errno==ENOENT);
    assert(!stat("pin/HC7LOG/00000001.HC7",&st) && st.st_size==512);
    assert(archived(send({1,512,Journal::epoch()})));
    assert(!stat("pin/HC7LOG/00000001.HC7",&st) && st.st_size==640);
    puts("PASS: exact position under lock, eight stale or wrong destinations refused before append");
}
static void close_at_rotation(){
#ifdef _WIN32
    assert(!_mkdir("locked"));
#else
    assert(!mkdir("locked",0755));
#endif
    Journal file;Recorder media;
    Snapshot s{};s.sensor={Protocol::ph,9,1,0,3,10};s.end_ms=10000;s.window.good=1;
    constexpr int64_t now=1766400000000LL;
    seed_prefix=true;
    for(unsigned i=0;i<samples_per_seal-1;i++) assert(file.append("locked",1,s,now));
    seed_prefix=false;fault=9;
    assert(file.capacity(media,1,true,export_floor));
    auto result=file.try_append("locked",1,s,now,TimeBasis::network,nullptr,&media);
    media.attempted(1,result);
    assert(denied && result==AppendResult::uncertain && !keep_queued(result));
    const unsigned before=attempt;
    auto epoch=Journal::epoch();
    for(int i=1;i<=60;i++){
        int t=1+i*60000;
        assert(media.inspect(t) && file.capacity(media,t,true,export_floor));
        if(media.permitted()) {
            auto r=file.try_append("locked",1,s,now+10000,TimeBasis::network,nullptr,&media);
            media.attempted(t,r);
        }
        if(i==1) {
            printf("rotation: extra writes=%u different opens=%u release checks=%u granted=%d\n",
                   attempt-before,other_writers,release_checks,media.permitted());fflush(stdout);
        }
        assert(!media.permitted() && media.state()==Media::write_error && !media.inspect(t+59999));
        assert(!other_writers && attempt==before && Journal::epoch()==epoch);
    }
    assert(release_checks==60);
    assert(!file.append("locked",1,s,now+10000));
    denied=false;fail_release=true;
    assert(file.capacity(media,3660001,true,export_floor) && !media.permitted() && !fail_release);
    auto stale=Journal::probe();
    Journal::discontinuity();
    assert(!file.capacity(media,3720001,true,export_floor,stale) && !media.permitted() && release_checks==62);
    assert(file.capacity(media,3720002,true,export_floor) && media.permitted());
    assert(release_checks==63 && !inside);
    watch_release=false;
    assert(file.try_append("locked",1,s,now+10000,TimeBasis::network,nullptr,&media)==AppendResult::confirmed);
    assert(attempt==before+1 && !other_writers);
    struct stat info{};
    assert(!stat(sealed_path,&info) && info.st_size==segment_size);
    assert(!stat("locked/HC7LOG/00000002.HC7",&info) && info.st_size==sizeof(Entry));
    puts("PASS: 60 denied releases, no new segment until confirmed unlock and fresh capacity");
}
int main() {
    close_at_rotation();
    position_guard();
    seal_replacement();
    full_size();
    assert(!keep_queued(AppendResult::invalid));
    assert(keep_queued(AppendResult::not_started));
    run("absent",0);run("torn",1);run("landed",2);run("close",3);
    run("changed",4);run("readclose",5);run("readfailed",6);run("syncfailed",7);
    test_tail();
    Journal invalid;
    auto outcome=invalid.try_append("absent",1,{},0,TimeBasis::unsynced);
    assert(outcome==AppendResult::invalid);
    Recorder media;media.capacity(0,true,3*journal_floor);
    media.attempted(0,outcome);
    assert(media.permitted() && media.state()==Media::writable);
    puts("PASS: open failures, torn tail, partial receipt, sync, verified close, readback, seal, EOF and invalid window");
}
