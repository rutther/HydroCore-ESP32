// Real IDF FatFs and application directory traversal. Private RAM disk only.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "ff.h"
extern "C" unsigned reads,writes,fail_at,drop_sector,dropped;
static int token,*bsp_sdcard=&token;
static unsigned drive=1;
static unsigned ff_diskio_get_pdrv_card(int *card){assert(card==&token);return drive;}
#define BSP_SD_MOUNT_POINT "/card"

static FATFS volume;
static char buf[32768];
static unsigned interruptions,failures;
extern "C" unsigned countdown,faults,timed_out;
static unsigned available() {
    static FIL probes[FF_FS_LOCK];
    unsigned count=0;
    for(;count<FF_FS_LOCK;count++) {
        char path[40];snprintf(path,sizeof path,"1:/A1234567/%08u.CSV",1+count);
        auto code=f_open(&probes[count],path,FA_READ);
        if(code==FR_TOO_MANY_OPEN_FILES) break;
        assert(code==FR_OK);
    }
    for(unsigned i=0;i<count;i++) assert(f_close(&probes[i])==FR_OK);
    return count;
}
#if __has_include(<new>)
#include <new>
#else
inline void *operator new(size_t,void *p) noexcept {return p;}
#endif
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static bool deny=false;
static void *heap_caps_malloc(size_t bytes,unsigned flags) {
    assert(flags==3);return deny?nullptr:malloc(bytes);
}
#include "fat_source.hpp"
#include "fat_volume.hpp"
#include "writer_directory.hpp"
#include "journal.hpp"
static void writer_directory() {
    hc::WriterDirectory dir;
    unsigned original=writes;
    uint32_t highest=42;
    assert(!dir.scan(FF_VOLUMES,highest,hc::segment_id) && highest==42);
    // Refuse a malformed listing and discard even a valid prefix.
    assert(!dir.scan(1,highest,[](const char*,uint32_t&){return false;}));
    assert(highest==42 && available()==FF_FS_LOCK);
    const unsigned counts[]={1,2,5,8};
    for(unsigned count: counts) {
        // No dependency on how many mutex acquisitions f_opendir needs.
        // Trigger at EOF (1) and close (2) independently.
        for(unsigned when=1;when<=2;when++) {
            highest=42;timed_out=0;
            const bool ok=dir.scan(1,highest,[&](const char *name,uint32_t &id) {
                countdown=when;faults=count;
                return hc::segment_id(name,id);
            });
            assert(!ok && highest==42 && timed_out>0);
            unsigned retries=0;
            while(!dir.released()) assert(++retries<count);
            assert(!faults && timed_out==count && available()==FF_FS_LOCK);
            assert(dir.scan(1,highest,hc::segment_id) && highest==1 && available()==FF_FS_LOCK);
            printf("journal scan stage=%u timeouts=%u recovered=%u slots=%u\n",when,count,highest,available());
        }
    }
    {
        hc::FatSource a,b,c;
        assert(a.prepare() && b.prepare() && c.prepare());
        deny=true;
        assert(dir.scan(1,highest,hc::segment_id) && highest==1);
        deny=false;
    }
    assert(available()==FF_FS_LOCK && writes==original);
}
static void lost_directory_control() {
    // Reproduce vfs_fat_closedir's error path without actually losing
    // the FF_DIR. Nothing except that original handle may release it.
    FF_DIR held{};
    assert(f_opendir(&held,"1:/HC7LOG")==FR_OK);
    countdown=0;faults=1;
    assert(f_closedir(&held)==FR_TIMEOUT && !faults);
    for(int i=0;i<3;i++) {
        FF_DIR other{};
        assert(f_opendir(&other,"1:/HC7LOG")==FR_OK);
        assert(f_closedir(&other)==FR_OK && available()==FF_FS_LOCK-1);
    }
    assert(f_closedir(&held)==FR_OK && available()==FF_FS_LOCK);
    puts("CONTROL closing a replacement directory still loses one lock after timeout");
}
static void ownership() {
    using Source=hc::FatSource;
    constexpr auto file="/card/HC7LOG/00000001.HC7";
    constexpr auto path="1:/HC7LOG/00000001.HC7";
    auto can_write=[](bool allowed) {
        FIL f{};
        auto r=f_open(&f,"1:/HC7LOG/00000001.HC7",FA_WRITE);
        assert(r==(allowed?FR_OK:FR_LOCKED));
        if(allowed) assert(f_close(&f)==FR_OK);
    };
    deny=true;
    {Source s;assert(!s.prepare());}
    deny=false;
    {
        Source a,b,c,d;
        assert(a.prepare() && b.prepare() && c.prepare() && !d.prepare());
        assert(!a.prepare() && !a.directory("/card/../HC7LOG") && !a.input("/card/HC7LOG/../00000001.HC7"));
        auto f=a.input(file);
        char block[128];
        assert(f && a.length(f,128) && a.seek(f,0) && a.read_exact(f,block,sizeof block));
        assert(!a.read_exact(f,block,1) && !a.seek(f,129));
        assert(!b.close_file(f) && !b.seek(f,0));
        assert(a.close_file(f) && !a.close_file(f) && !a.read_exact(f,block,1));
    }
    unsigned start=writes;
    {
        Source a;assert(a.prepare());
        auto f=a.input(file);assert(f);
        auto original=f->obj.sclust;
        // Directory size claims more clusters than the chain contains.
        f->obj.objsize=32768;
        assert(!a.length(f,32768));
        assert(a.close_file(f));
        f=a.input(file);assert(f);
        auto free=volume.free_clst;
        f->obj.sclust=0;
        assert(!a.length(f,128) && !a.seek(f,0) && !a.read_exact(f,buf,1));
        assert(!volume.wflag && volume.free_clst==free && writes==start);
        f->obj.sclust=original;
        assert(a.close_file(f));
    }
    const unsigned attempts[]={1,2,3,7};
    for(int step=0;step<3;++step) for(auto count:attempts) {
        auto before=Source::releases();
        timed_out=0;
        {
            Source a;
            assert(a.prepare());
            if(!step) {
                bool ok=false;
                assert(a.directory("/card/HC7LOG") && !strcmp(a.next(ok),"00000001.HC7") && ok);
                faults=count;countdown=1;
                assert(!a.closed());
            } else {
                auto f=a.input(file);assert(f);
                faults=count;countdown=step;
                assert(!a.close_file(f));
            }
            assert(timed_out==1);
        }
        assert(timed_out==(count>1?2:1));
        assert(Source::blocked()==(count>1));
        unsigned retries=0;
        while(Source::blocked()){
            Source other;assert(!other.prepare());
            if(!faults && step) can_write(false);
            Source::recover_one();assert(++retries<10);
        }
        assert(timed_out==count && !faults && retries==count-1);
        assert(Source::releases()==before+(step?1:0));
        assert(available()==FF_FS_LOCK);
        can_write(true);
        printf("source stage=%d faults=%u background=%u remaining=%u\n",step,count,retries,available());
    }
    {
        Source a,b,c;
        assert(a.prepare() && b.prepare() && c.prepare());
        auto f=a.input(file),g=b.input(file);
        assert(f && g && c.directory("/card/HC7LOG"));
        faults=6;
        assert(!a.close_file(f) && !b.close_file(g) && !c.closed());
    }
    assert(!faults && Source::blocked());
    can_write(false);
    for(int i=0;i<3;i++){assert(Source::blocked());Source::recover_one();}
    assert(!Source::blocked() && available()==FF_FS_LOCK);
    can_write(true);
    FILINFO s{};assert(f_stat(path,&s)==FR_OK && s.fsize==128 && writes==start);
    printf("PASS simultaneous obligations, FIL=%zu FF_DIR=%zu info=%zu\n",sizeof(FIL),sizeof(FF_DIR),sizeof(FILINFO));
}
struct Scan {
    unsigned parts=256,n=0;
    bool interleave=false,close_fault=false;
    bool current() const {return n!=interruptions;}
    bool consume(const char *name,uint64_t bytes) {
        char expected[20];
        snprintf(expected,sizeof expected,"%08u.CSV",++n);
        if(interleave) {
            FF_DIR log{};
            assert(f_opendir(&log,"1:/HC7LOG")==FR_OK);
            FILINFO row{};
            assert(f_readdir(&log,&row)==FR_OK && !strcmp(row.fname,"00000001.HC7"));
            assert(f_closedir(&log)==FR_OK);
        }
        if(failures && n==256) {countdown=2;faults=failures;}
        return !strcmp(name,expected) && bytes==250+(n%9);
    }
};
static const char *target="/card/A1234567";
static void create(const char *path,unsigned len) {
    FIL f{};
    UINT wrote=0;
    assert(f_open(&f,path,FA_WRITE|FA_CREATE_NEW)==FR_OK);
    assert(f_write(&f,buf,len,&wrote)==FR_OK && wrote==len);
    assert(f_close(&f)==FR_OK);
}
static bool names_ok(){
    FILINFO s{};
    return f_stat("1:/A1234567.TMP",&s)==FR_NO_FILE && f_stat("1:/A1234567",&s)==FR_OK && (s.fattrib&AM_DIR);
}
int main(){
    setbuf(stdout,nullptr);
    MKFS_PARM fmt{};
    fmt.fmt=FM_FAT32|FM_SFD;fmt.n_fat=2;fmt.au_size=512;
    assert(f_mkfs("1:",&fmt,buf,sizeof buf)==FR_OK);
    assert(f_mount(&volume,"1:",1)==FR_OK && volume.fs_type==FS_FAT32);
    assert(f_mkdir("1:/HC7LOG")==FR_OK);
    create("1:/HC7LOG/00000001.HC7",128);
    assert(f_mkdir("1:/A1234567.TMP")==FR_OK);
    for(unsigned i=1;i<=256;i++) {
        char name[40];snprintf(name,sizeof name,"1:/A1234567.TMP/%08u.CSV",i);
        create(name,250+i%9);
    }
    interruptions=300;
    drop_sector=volume.database;
    assert(f_rename("1:/A1234567.TMP","1:/A1234567")==FR_OK && dropped);
    drop_sector=0;
    bool early=names_ok();
    Scan a;
    bool directory=hc::read_fat_parts(target,a);
    bool late=names_ok();
    printf("lost root sector: early=%d enumeration=%d late=%d drops=%u\n",early,directory,late,dropped);
    assert(early && directory && !late);
    assert(f_rename("1:/A1234567.TMP","1:/A1234567")==FR_OK && names_ok());
    auto saved=writes;
    for(int pass=0;pass<=1;pass++) {
        Scan s;s.interleave=pass;
        unsigned start=reads;
        assert(hc::read_fat_parts(target,s) && s.n==256 && names_ok());
        printf("interleave=%d parts=%u reads=%u writes=%u\n",pass,s.n,reads-start,writes-saved);
    }
    Scan b;
    drive=255;assert(!hc::read_fat_parts(target,b));drive=1;
    bsp_sdcard=nullptr;assert(!hc::read_fat_parts(target,b));bsp_sdcard=&token;
    assert(!hc::read_fat_parts("/other/A1234567",b) && !hc::read_fat_parts("/card/../A1234567",b));
    unsigned cuts[]={1,129,256};for(unsigned n:cuts) {
        interruptions=n;Scan fault;
        assert(!hc::read_fat_parts(target,fault) && fault.n==n);
    }
    interruptions=300;
    fail_at=reads+5;
    Scan short_read;
    assert(!hc::read_fat_parts(target,short_read));
    fail_at=0;
    assert(hc::read_fat_parts(target,b) && writes==saved);
    unsigned slots=available();assert(slots==FF_FS_LOCK);
    lost_directory_control();
    writer_directory();
    FIL input{},writer{};
    assert(f_open(&input,"1:/HC7LOG/00000001.HC7",FA_READ)==FR_OK);
    countdown=2;faults=3;
    auto failed=f_close(&input);
    assert(failed==FR_TIMEOUT);
    auto again=f_close(&input);
    assert(again==FR_TIMEOUT);
    faults=0;
    auto blocked=f_open(&writer,"1:/HC7LOG/00000001.HC7",FA_WRITE);
    printf("retained timeout result=%d,%d writer=%d available=%u\n",failed,again,blocked,available());
    assert(blocked==FR_LOCKED && available()==slots-1);
    assert(f_close(&input)==FR_OK);
    assert(f_open(&writer,"1:/HC7LOG/00000001.HC7",FA_WRITE)==FR_OK && f_close(&writer)==FR_OK);
    assert(available()==slots);
    ownership();
    using Source=hc::FatSource;
    const unsigned runs[]={1,2,5};
    for(unsigned times:runs) {
        failures=times;
        Scan timeout;
        timed_out=0;
        unsigned original=writes;
        assert(!hc::read_fat_parts(target,timeout));
        failures=0;
        assert(!timeout.close_fault && timeout.n==256 && timed_out==(times==1?1:2));
        assert(Source::export_paused()==(times>1) && !Source::blocked());
        unsigned retries=0;
        while(Source::export_paused()) {
            assert(!Source::export_damaged() && retries<times);
            // No competing export. The two independent visitors retain
            // their slots. Wait for the injected lock failures to drain.
            Scan refused;
            assert(!hc::read_fat_parts(target,refused) && !refused.n);
            Source first,second,extra;
            assert(first.prepare() && second.prepare() && !extra.prepare());
            if(!faults) {
                assert(available()==slots-1);
                bool ok=false;
                assert(first.directory("/card/HC7LOG") && first.next(ok) && ok && first.closed());
                auto f=second.input("/card/HC7LOG/00000001.HC7");
                assert(f && second.length(f,128) && second.close_file(f));
            }
            Source::recover_one();
            ++retries;
        }
        assert(!faults && timed_out==times && retries==times-1 && available()==slots);
        Scan good;
        assert(hc::read_fat_parts(target,good) && good.n==256 && writes==original);
        printf("export close timeouts=%u background=%u free=%u of %u\n",times,retries,available(),slots);
    }
    deny=true;
    Scan oom;
    assert(!hc::read_fat_parts(target,oom) && !oom.n && !Source::export_paused());
    deny=false;
    assert(available()==slots);
    puts("PASS real FatFs, volume 1, interleaved directory, interrupted reads and root loss");
}
