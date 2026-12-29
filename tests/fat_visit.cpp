// Actual archive visitor + IDF FatFs inputs. Output is in the host runner's
// private temporary directory. No mount, SD hardware, sockets or GPIO.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "segment_lock.hpp"
#include "card_directory.hpp"
#if __has_include(<new>)
#include <new>
#else
inline void *operator new(size_t,void *p) noexcept {return p;}
#endif
extern "C" unsigned countdown,faults,timed_out,writes;
extern "C" void flip_head(DWORD,DWORD);
extern "C" unsigned aborted,deny_lfn;
static unsigned depth,closed,inject,fail_count;
static int card,*bsp_sdcard=&card;
static unsigned ff_diskio_get_pdrv_card(int *c){assert(c==&card);return 1;}
#define BSP_SD_MOUNT_POINT "."
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void *heap_caps_malloc(size_t n,unsigned flags){assert(flags==3);return malloc(n);}
struct Track {
    Track(){assert(!depth);++depth;}
    ~Track(){assert(depth==1);--depth;}
};
static void trap() {
    if(++closed==inject) {faults=fail_count;countdown=1;}
    if(inject && closed>inject) assert(!depth);
}
static FRESULT trapped_file(FIL *p){trap();return f_close(p);}
static FRESULT trapped_dir(FF_DIR *p){trap();return f_closedir(p);}
static int mapped(const char *path,struct stat *s) {
    if(strncmp(path,"./HC7LOG/",9)) return hc::card_stat(path,s);
    char real[48];
    snprintf(real,sizeof real,"1:%s",path+1);
    FILINFO file{};
    if(f_stat(real,&file)!=FR_OK){errno=EIO;return -1;}
    *s={};s->st_size=file.fsize;return 0;
}
#define SegmentLock Track
#define HC_TEST_FAT_SOURCE
#define f_close trapped_file
#define f_closedir trapped_dir
#define card_stat mapped
#include "archive.cpp"
#undef card_stat
#undef f_closedir
#undef f_close
#undef SegmentLock
using namespace hc;
constexpr int64_t base=1766400000000LL;
static void add(const char *path,unsigned start,unsigned n) {
    FIL file{};
    assert(f_open(&file,path,FA_WRITE|FA_OPEN_APPEND)==FR_OK);
    for(unsigned i=start;i<start+n;++i) {
        Stored w{};auto &s=w.snap;w.session=7;w.epoch_ms=base+(i+1)*10000LL;w.basis=TimeBasis::network;
        s.sensor={Protocol::ph,9,2,0,10,10};s.end_ms=w.epoch_ms-base;s.window.start_ms=s.end_ms-10000;
        Sample v{};v.status=Status::valid;v.values[1]=18.234567f+.01f*float(i%7);s.window.add(v,2);
        auto e=encode_entry(w);Stored check{};UINT sent;
        assert(decode_entry(e,check) && f_write(&file,&e,sizeof e,&sent)==FR_OK && sent==sizeof e);
    }
    assert(f_close(&file)==FR_OK);
}
static unsigned rows;
static bool next_row(const Stored &w,void *) {
    assert(!depth && w.epoch_ms==base+10000LL*(++rows));return true;
}
static bool socket_send(const char *,size_t,void *) {assert(!depth);return true;}
static bool check_cancel(){assert(!depth);return false;}
static bool run(unsigned mode) {
    Report r{};rows=0;
    if(!mode) return visit(".",{},next_row,nullptr,r,check_cancel);
    if(mode==1) {
        uint64_t lines=0;
        if(!csv(".",{},socket_send,nullptr,r,check_cancel,&lines))return false;
        assert(lines==r.records);rows=r.records;return true;
    }
    static unsigned job=1;
    CopyControl control{};
    control.reset(Journal::epoch());
    auto result=copy_csv(".",{},job++,nullptr,max_part_rows,&control,check_cancel);
    if(result.state==FileState::read_failed) {
        assert(!result.residue);return false;
    }
    assert(result.state==FileState::done && result.report.records==result.rows);
    rows=result.rows;return true;
}
int main() {
    setbuf(stdout,nullptr);
    static FATFS vol;
    static char buf[32768];
    MKFS_PARM fmt{};fmt.fmt=FM_FAT32|FM_SFD;fmt.n_fat=2;fmt.au_size=512;
    assert(f_mkfs("1:",&fmt,buf,sizeof buf)==FR_OK);
    assert(f_mount(&vol,"1:",1)==FR_OK && f_mkdir("1:/HC7LOG")==FR_OK);
    const char *tail="1:/HC7LOG/00000002.HC7";
    add("1:/HC7LOG/00000001.HC7",0,3);
    add(tail,3,257);
    unsigned original=writes;
    for(unsigned mode=0;mode<3;++mode) {
        closed=0;
        assert(run(mode) && rows==260);
        // Directory, tail length, short sealed file, two passes of three blocks.
        auto count=closed;assert(count==9);
        const unsigned times[]={1,2,5};
        for(unsigned i=1;i<=count;i++) for(auto n:times) {
            inject=i;fail_count=n;closed=timed_out=0;
            auto releases=reader_releases();
            assert(!run(mode) && !depth && timed_out==(n<2?n:2));
            if(n>1) {
                assert(read_health()==ReadHealth::recovering);
                assert(!run(0) && !rows);
                for(unsigned k=1;k<n;++k) recover_reader();
            }
            assert(!faults && timed_out==n && read_health()==ReadHealth::ready);
            assert(reader_releases()==releases+(i==1?0:1));
            assert(closed==i+n);
            inject=0;
            assert(run(mode) && rows==260 && !depth && writes==original);
        }
        printf("PASS archive mode=%u closes=%u fault runs=%u recovery rows=%u source writes=%u\n",
               mode,count,count*3,rows,writes-original);
    }
    add(tail,260,1);
    assert(run(0) && rows==261);
    puts("PASS append to original tail and read all 261 rows after recovery");
    FIL output{};UINT sent;
    const char *name="1:/00123456.CSV";
    assert(f_open(&output,name,FA_WRITE|FA_CREATE_NEW)==FR_OK);
    assert(f_write(&output,"abc",3,&sent)==FR_OK && sent==3 && f_close(&output)==FR_OK);
    FIL handle{};
    assert(f_open(&handle,name,FA_READ)==FR_OK);
    countdown=faults=1;
    assert(f_close(&handle)==FR_TIMEOUT);
    assert(f_open(&output,name,FA_WRITE)==FR_LOCKED);
    assert(f_close(&handle)==FR_OK);
    assert(f_open(&output,name,FA_WRITE)==FR_OK && f_close(&output)==FR_OK);
    puts("PASS close timeout leaves verified file locked until original FIL is closed");
    const unsigned times[]={1,2,5};
    for(auto n:times) {
        inject=1;closed=timed_out=0;fail_count=n;
        {
            FatSource proof;
            assert(proof.prepare());
            assert(!proof.export_input("./HC7LOG/00000001.HC7",3));
            assert(!proof.export_input("./00123456/../00123456.CSV",3));
            auto in=proof.export_input("./00123456.CSV",3);
            char bytes[3];
            assert(in && proof.read_exact(in,bytes,3) && !memcmp(bytes,"abc",3) && f_eof(in));
            assert(!proof.close_file(in));
        }
        if(n>1) {
            assert(read_health()==ReadHealth::recovering);
            if(n==2) assert(f_open(&output,name,FA_WRITE)==FR_LOCKED);
            for(unsigned k=1;k<n;++k) recover_reader();
        }
        assert(timed_out==n && read_health()==ReadHealth::ready);
        assert(f_open(&output,name,FA_WRITE)==FR_OK && f_close(&output)==FR_OK);
    }
    puts("PASS public CSV native FIL recovery after 1,2,5 timeouts without a writer");
    inject=0;
    unsigned previous=writes;
    assert(f_open(&handle,name,FA_READ)==FR_OK);
    DWORD cluster=handle.obj.sclust;
    assert(vol.fs_type==FS_FAT32 && hc_export_head(&handle)==FR_OK);
    assert(f_close(&handle)==FR_OK && !vol.wflag);
    {
        FatSource proof;
        assert(proof.prepare());
        deny_lfn=1;
        assert(!proof.export_input("./00123456.CSV",3) && !deny_lfn);
    }
    assert(!aborted && previous==writes);
    flip_head(vol.fatbase,cluster);
    vol.winsect=(LBA_t)-1;
    assert(f_open(&handle,name,FA_READ)==FR_OK);
    char data[3];UINT n;
    assert(f_read(&handle,data,3,&n)==FR_OK && n==3 && !memcmp(data,"abc",3));
    assert(f_close(&handle)==FR_OK);
    {
        FatSource proof;
        assert(proof.prepare());
        deny_lfn=1;
        assert(!proof.export_input("./00123456.CSV",3) && !deny_lfn);
    }
    assert(previous==writes && !vol.wflag && aborted==1);
    flip_head(vol.fatbase,cluster);
    vol.winsect=(LBA_t)-1;
    assert(f_open(&handle,name,FA_READ)==FR_OK && hc_export_head(&handle)==FR_OK && f_close(&handle)==FR_OK);
    puts("PASS refused intact public bytes on broken FAT32 head, zero additional writes");
}
