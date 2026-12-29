// Rebuild a saved directory sector on card A, then replace the in-memory
// image only. FatFs still owns A's window and all original locks.
#include "diskio_impl.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef HC_GATE_TEST
void hc_sd_abort(void){assert(!"control must not request isolation");}
#endif
#ifdef HC_GATE_TEST
#include "sd_gate.h"
void hc_sd_register(BYTE p,const ff_diskio_impl_t *impl);
// Only the fields touched by sd_status.h. The full SDK driver is compiled
// by tools/firmware.py; this checks dispatch boundaries on the desktop.
typedef int esp_err_t;
enum { ESP_ERR_INVALID_STATE=0x103,MMC_SEND_STATUS=13,SCF_CMD_AC=0 };
#define SCF_CMD(flags) ((flags)&0xf0)
#define MMC_ARG_RCA(rca) ((rca)<<16)
typedef struct {uint32_t opcode,arg,flags;void *data;int error;} sdmmc_command_t;
typedef struct {
    struct {int slot;esp_err_t (*do_transaction)(int,sdmmc_command_t*);} host;
    uint16_t rca;
} sdmmc_card_t;
#include "sd_status.h"
static unsigned commands;
static int transact(int slot,sdmmc_command_t *cmd){
    ++commands;
    if(slot==1)return 42;
    if(cmd->error==3)hc_sd_abort(); // while the first transaction is in flight
    return cmd->error==1?-1:0;
}
static void status_failed(unsigned which){
    sdmmc_card_t card={{0,transact},0x8888},aux={{1,transact},0x8888};
    assert(!hc_watch_status(NULL) && !hc_watch_status(&aux));
    assert(hc_watch_status(&card) && !hc_watch_status(&card));
    sdmmc_command_t c={.opcode=13,.arg=0x88880000u};
    assert(card.host.do_transaction(0,&c)==0 && !hc_sd_failure());
    c.error=1;c.data=&card;
    assert(card.host.do_transaction(0,&c)==-1 && !hc_sd_failure());
    c.data=NULL;c.flags=0x10;
    assert(card.host.do_transaction(0,&c)==-1 && !hc_sd_failure());
    c.flags=0;c.arg=0x22220000u;
    assert(card.host.do_transaction(0,&c)==-1 && !hc_sd_failure());
    c.arg=0x88880000u;c.error=which-13;
    if(which==16)c.opcode=24;
    assert(card.host.do_transaction(0,&c)==(which==14?-1:0));
    assert(commands==5 && hc_sd_failure());
    c.opcode=24;c.error=0;
    assert(card.host.do_transaction(0,&c)==ESP_ERR_INVALID_STATE && commands==5);
    assert(aux.host.do_transaction(1,&c)==42 && commands==6);
}
#endif
enum { blocks=81920, sector=512 };
static BYTE ram[blocks][sector],other[blocks][sector],buffer[32768];
static unsigned drive_calls,writes,fail,mode;
static DSTATUS peer(BYTE p){assert(!p);return 0;}
static DSTATUS init(BYTE p){assert(p==1);++drive_calls;return mode==1?STA_NOINIT:0;}
static DSTATUS status(BYTE p){assert(p==1);++drive_calls;return mode==2?STA_NODISK:0;}
static DRESULT rd(BYTE p,BYTE *to,DWORD s,UINT n){
    assert(p==1 && s<blocks && n<=blocks-s);++drive_calls;
    if(mode==3)return RES_ERROR;
    memcpy(to,ram[s],n*sector);return RES_OK;
}
static DRESULT wr(BYTE p,const BYTE *src,DWORD s,UINT n){
    assert(p==1 && s<blocks && n<=blocks-s);++drive_calls;
    if(mode==4 || (fail && s==fail))return RES_ERROR;
    ++writes;memcpy(ram[s],src,n*sector);return RES_OK;
}
static DRESULT io(BYTE p,BYTE command,void *b){
    assert(p==1);++drive_calls;
    if(mode==5)return RES_ERROR;
    switch(command){
        case GET_SECTOR_COUNT:*(DWORD*)b=blocks;return RES_OK;
        case GET_SECTOR_SIZE:*(WORD*)b=sector;return RES_OK;
        case CTRL_SYNC:return RES_OK;
        case CTRL_TRIM:return RES_PARERR;
        default:return RES_ERROR;
    }
}
int ff_mutex_create(int vol){(void)vol;return 1;}
void ff_mutex_delete(int vol){(void)vol;}
static int refuse=-1;
int ff_mutex_take(int vol){if(vol==refuse){refuse=-1;return 0;}return mode!=8 && !(mode==10 && vol==FF_VOLUMES);}
void ff_mutex_give(int vol){(void)vol;}
void *ff_memalloc(unsigned n){return malloc(n);}
void ff_memfree(void *p){free(p);}
static void cross_card(void){
    static FATFS vol;
    MKFS_PARM fmt={0};fmt.fmt=FM_FAT32|FM_SFD;fmt.n_fat=2;fmt.au_size=512;
    assert(f_mkfs("1:",&fmt,buffer,sizeof buffer)==FR_OK && f_mount(&vol,"1:",1)==FR_OK);
    assert(f_mkdir("1:/HC7LOG")==FR_OK);
    FIL f={0};
    UINT sent=0;
    const char *name="1:/HC7LOG/00000001.HC7";
    assert(f_open(&f,name,FA_WRITE|FA_CREATE_NEW)==FR_OK);
    memset(buffer,0x61,128);
    assert(f_write(&f,buffer,128,&sent)==FR_OK && sent==128 && f_close(&f)==FR_OK);
    memcpy(other,ram,sizeof ram);
#ifdef HC_GATE_TEST
    if(mode>=11){
        FILINFO file={0};
        refuse=mode==12?FF_VOLUMES:1;
        assert(f_stat(name,&file)==FR_TIMEOUT && !hc_sd_failure());
        assert(f_stat(name,&file)==FR_OK && file.fsize==128);
        hc_sd_staging(true);
    }
#endif
    assert(f_open(&f,name,FA_WRITE|FA_OPEN_APPEND)==FR_OK);
    memset(buffer,0x62,128);
    assert(f_write(&f,buffer,128,&sent)==FR_OK && sent==128);
#ifdef HC_GATE_TEST
    if(mode>=11){
        refuse=mode==12?FF_VOLUMES:1;
        FILINFO entry={0};
        assert((mode==13?f_close(&f):f_stat(name,&entry))==FR_TIMEOUT && hc_sd_failure());
        memcpy(ram,other,sizeof ram);
        drive_calls=writes=0;
        assert(f_close(&f)!=FR_OK);
        assert(!drive_calls && !writes && !memcmp(ram,other,sizeof ram));
        hc_sd_staging(false);
        return;
    }
#endif
    fail=f.dir_sect;
    unsigned at=(unsigned)(f.dir_ptr-vol.win)+28;
    assert(at<sector-3 && other[fail][at]==128);
    assert(f_sync(&f)!=FR_OK && vol.wflag);
    memcpy(ram,other,sizeof ram);
    unsigned dir=fail;
    drive_calls=writes=fail=0;
    FF_DIR d={0};
    FRESULT r=f_opendir(&d,"1:/HC7LOG");
    if(!r)assert(f_closedir(&d)==FR_OK);
    unsigned bytes=ram[dir][at]+256u*ram[dir][at+1];
    printf("directory=%u open=%u calls_on_B=%u writes_on_B=%u length=128->%u\n",
           dir,r,drive_calls,writes,bytes);
#ifdef HC_GATE_TEST
    assert(r!=FR_OK && !drive_calls && !writes && bytes==128 && !memcmp(ram,other,sizeof ram));
#else
    assert(writes && bytes==256);
#endif
}
int main(int argc,char **argv){
    setbuf(stdout,NULL);
    const ff_diskio_impl_t driver={init,status,rd,wr,io};
#ifdef HC_GATE_TEST
    hc_sd_register(1,&driver);assert(hc_sd_bound(1) && !hc_sd_fault(1));
    ff_diskio_impl_t independent={.status=peer};
    ff_diskio_register(0,&independent);
    if(argc>1 && atoi(argv[1])==9){
        assert(!hc_sd_select(0) && hc_sd_failure()==UINT32_MAX && !hc_sd_select(1));
        puts("PASS unguarded registration rejected");return 0;
    }
    assert(hc_sd_select(1) && !hc_sd_select(1));
#else
    ff_diskio_register(1,&driver);
#endif
    assert(disk_ioctl(1,GET_BLOCK_SIZE,buffer)==RES_ERROR);
    assert(disk_ioctl(1,CTRL_TRIM,buffer)==RES_PARERR);
#ifdef HC_GATE_TEST
    assert(!hc_sd_failure());
#endif
    mode=argc>1?atoi(argv[1]):0;
    switch(mode){
    case 0:cross_card();break;
    case 1:assert(disk_initialize(1));break;
    case 2:assert(disk_status(1));break;
    case 3:assert(disk_read(1,buffer,0,1)!=RES_OK);break;
    case 4:assert(disk_write(1,buffer,0,1)!=RES_OK);break;
    case 5:assert(disk_ioctl(1,CTRL_SYNC,NULL)!=RES_OK);break;
#ifdef HC_GATE_TEST
    case 11:case 12:case 13:cross_card();break;
    case 14:case 15:case 16:status_failed(mode);break;
    case 6:hc_sd_abort();break;
    case 7:hc_sd_register(1,&driver);break;
    case 10:{
        extern int hc_sd_mutex_take(int);
        hc_sd_staging(true);hc_sd_staging(true);hc_sd_staging(false);
        assert(hc_sd_mutex_take(0) && !hc_sd_mutex_take(FF_VOLUMES) && !hc_sd_failure());
        assert(hc_sd_mutex_take(1) && !hc_sd_mutex_take(FF_VOLUMES) && hc_sd_failure());
        hc_sd_staging(false);break;
    }
    case 8:{
        extern int hc_sd_mutex_take(int);
        assert(!hc_sd_mutex_take(1) && !hc_sd_failure());
        hc_sd_staging(true);
        assert(!hc_sd_mutex_take(0) && !hc_sd_mutex_take(FF_VOLUMES) && !hc_sd_failure());
        assert(!hc_sd_mutex_take(1) && hc_sd_failure());
        hc_sd_staging(false);
        break;
    }
#endif
    default:abort();
    }
#ifdef HC_GATE_TEST
    unsigned code=hc_sd_fault(1);
    assert(code && code!=UINT32_MAX && !hc_sd_bound(0));
    assert((code>>8)==(mode>=8?6:mode?mode:4) && hc_sd_failure()==code && !disk_status(0));
    unsigned before=drive_calls;
    assert(disk_initialize(1) && disk_status(1));
    assert(disk_read(1,buffer,0,1)!=RES_OK && disk_write(1,buffer,0,1)!=RES_OK);
    assert(disk_ioctl(1,CTRL_SYNC,NULL)!=RES_OK && drive_calls==before);
    hc_sd_stop(1);assert(hc_sd_fault(1)==code);
    printf("PASS first=%u code=%u post-fault calls=%u\n",mode,code,drive_calls-before);
#endif
}
