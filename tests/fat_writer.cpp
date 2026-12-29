// Test the actual Journal/Recorder path against IDF FatFs. The initial
// directory scan runs in RAM. Only the append uses the private host volume.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ff.h"
extern "C" unsigned countdown,faults,timed_out;
static FATFS volume;
static unsigned char scratch[32768];
static int card,*bsp_sdcard=&card;
static unsigned ff_diskio_get_pdrv_card(const int *p) {assert(p==&card);return 1;}
static unsigned inject,attempt;
static FF_DIR *original;
static FRESULT close_directory(FF_DIR *dir) {
    ++attempt;
    if(inject) {
        assert(!original);
        original=dir;
        countdown=0;faults=inject;inject=0;
    }
    if(original) assert(dir==original);
    auto code=f_closedir(dir);
    if(code==FR_OK) original=nullptr;
    return code;
}
#define HC_TEST_FAT_SCAN 1
#undef CONFIG_BSP_SD_MOUNT_POINT
#define CONFIG_BSP_SD_MOUNT_POINT "private"
#define BSP_SD_MOUNT_POINT CONFIG_BSP_SD_MOUNT_POINT
#define f_closedir close_directory
#include "journal.cpp"
#undef f_closedir
using namespace hc;
int main() {
    MKFS_PARM fmt{};
    fmt.fmt=FM_FAT32|FM_SFD;fmt.n_fat=2;fmt.au_size=512;
    assert(f_mkfs("1:",&fmt,scratch,sizeof scratch)==FR_OK);
    assert(f_mount(&volume,"1:",1)==FR_OK);
    assert(f_mkdir("1:/HC7LOG")==FR_OK);
    assert(_mkdir("private")==0);
    constexpr char path[]="private/HC7LOG/00000001.HC7";
    const unsigned series[]={1,2,8,32};
    for(unsigned n:series) {
        Journal file;
        Recorder writer;
        Snapshot sample{};
        sample.sensor={Protocol::ec,10,1,0,3,10};
        sample.end_ms=n*10000;
        sample.window.start_ms=sample.end_ms-10000;
        sample.window.good=1;
        const auto stamp=1704153600000LL+sample.end_ms;
        auto write_one=[&](){return file.try_append("private",12,sample,stamp,TimeBasis::network,nullptr,&writer);};
        inject=n;timed_out=attempt=0;
        assert(file.capacity(writer,0,true,128*journal_floor));
        auto first=write_one();
        assert(first==AppendResult::not_started && keep_queued(first));
        writer.attempted(0,first);
        assert(writer.state()==Media::write_error && writer.defer());
        struct stat st{};
        for(unsigned i=1;i<=n;i++) {
            assert(original && attempt==i && timed_out==i);
            assert(stat(path,&st)!=0 && errno==ENOENT);
            int64_t ms=60000LL*i;
            assert(writer.inspect(ms));
            assert(file.capacity(writer,ms,true,128*journal_floor));
            if(i<n) {
                assert(writer.defer() && writer.state()==Media::write_error);
                assert(write_one()==AppendResult::recheck);
            }
        }
        assert(writer.permitted() && !original && !faults);
        auto success=write_one();
        writer.attempted(60000LL*n,success);
        assert(success==AppendResult::confirmed && !keep_queued(success));
        assert(writer.state()==Media::writable && attempt==n+2);
        auto expected=encode_entry({12,stamp,sample,TimeBasis::network});
        Entry actual{};
        auto stream=fopen(path,"rb");
        assert(stream && fread(&actual,1,sizeof actual,stream)==sizeof actual);
        assert(!memcmp(&expected,&actual,sizeof actual) && fgetc(stream)==EOF && feof(stream) && !ferror(stream));
        assert(!fclose(stream));
        assert(!remove(path));
        printf("PASS writer close=%u retained until release, one exact %zu-byte record\n",n,sizeof actual);
    }
}
