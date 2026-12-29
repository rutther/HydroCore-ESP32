// Synthetic 40 MiB FAT32 medium; no host disk, VFS or GPIO access.
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include "ff.h"
#include "diskio.h"
enum { blocks=81920, sector=512 };
PARTITION VolToPart[FF_VOLUMES]={{0,0},{1,0}};
static BYTE ram[blocks][sector];
void flip_head(DWORD fat,DWORD cluster) {
    DWORD pos=fat+cluster/(sector/4);
    assert(pos<blocks);
    BYTE *p=ram[pos]+(cluster%(sector/4))*4;
    for(int i=0;i<4;i++) p[i]^=0xff;
}
unsigned reads,writes,fail_at,drop_sector,dropped;
unsigned aborted;
void hc_sd_abort(void){++aborted;}
DSTATUS disk_initialize(BYTE p){assert(p==1);return 0;}
DSTATUS disk_status(BYTE p){assert(p==1);return 0;}
DRESULT disk_read(BYTE p,BYTE *dst,LBA_t pos,UINT n){
    assert(p==1 && pos<blocks && n<=blocks-pos);
    if(++reads==fail_at) return RES_ERROR;
    memcpy(dst,ram[pos],n*sector);
    return RES_OK;
}
DRESULT disk_write(BYTE p,const BYTE *src,LBA_t pos,UINT n){
    assert(p==1 && pos<blocks && n<=blocks-pos);
    ++writes;
    if(drop_sector && pos==drop_sector){++dropped;return RES_OK;}
    memcpy(ram[pos],src,n*sector);
    return RES_OK;
}
DRESULT disk_ioctl(BYTE p,BYTE cmd,void *buf){
    assert(p==1);
    switch(cmd) {
    case GET_SECTOR_COUNT:*(LBA_t*)buf=blocks;break;
    case GET_SECTOR_SIZE:*(WORD*)buf=sector;break;
    case GET_BLOCK_SIZE:*(DWORD*)buf=1;break;
    case CTRL_SYNC:break;
    default:return RES_PARERR;
    }
    return RES_OK;
}
int ff_mutex_create(int vol){(void)vol;return 1;}
void ff_mutex_delete(int vol){(void)vol;}
unsigned countdown, faults, timed_out;
int ff_mutex_take(int vol){
    if(vol==1 && faults && (!countdown || !--countdown)){
        --faults;++timed_out;return 0;
    }
    return 1;
}
void ff_mutex_give(int vol){(void)vol;}
DWORD get_fattime(void){return 0x5c010000;}
unsigned deny_lfn;
void *ff_memalloc(unsigned n){
    if(deny_lfn){--deny_lfn;return NULL;}
    return malloc(n);
}
void ff_memfree(void *p){free(p);}
