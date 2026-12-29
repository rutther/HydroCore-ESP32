#include <assert.h>
#include "diskio_impl.h"
#include "sd_gate.h"

/* Only diskio_sdmmc.c is compiled with ff_diskio_register=hc_sd_register.
   All other callers, including this file, see the original dispatcher.
   Registration happens at boot, before any filesystem workers start.
   The normal single mapped volume's FatFs mutex serializes backend calls. */
typedef struct {
    ff_diskio_impl_t next;
    uint32_t cause;
    bool installed;
} Gate;
static Gate sd[FF_VOLUMES];
/* Set once by app_main before the first SD consumer starts. */
static uint8_t selected=UINT8_MAX;
static bool refused;
static uint32_t output_open;
void hc_sd_staging(bool writing){
    if(writing) __atomic_add_fetch(&output_open,1u,__ATOMIC_ACQ_REL);
    else __atomic_sub_fetch(&output_open,1u,__ATOMIC_ACQ_REL);
}
// Only ff.c is compiled with this remapping. The original lock remains
// authoritative. A failure here has not touched the backend. Protect a
// pending file from a later buffered flush through the VFS too.
// In this pinned ff.c lock_volume takes the shared system mutex only
// immediately after its logical volume mutex, on the same task.
static _Thread_local bool selected_lock;
int hc_sd_mutex_take(int vol);
int hc_sd_mutex_take(int vol){
    int ok=ff_mutex_take(vol);
    if(vol==FF_VOLUMES){
        if(!ok && selected_lock && __atomic_load_n(&output_open,__ATOMIC_ACQUIRE)) hc_sd_abort();
        selected_lock=false;
        return ok;
    }
    selected_lock=false;
    if(vol>=0 && vol<FF_VOLUMES && selected!=UINT8_MAX){
        bool local;
#if FF_MULTI_PARTITION
        local=VolToPart[vol].pd==selected;
#else
        local=vol==selected;
#endif
        selected_lock=local && ok;
        if(!ok && local && __atomic_load_n(&output_open,__ATOMIC_ACQUIRE)) hc_sd_abort();
    }
    return ok;
}
bool hc_sd_select(uint8_t p){
    if(selected!=UINT8_MAX || refused)return false;
    if(!hc_sd_bound(p)){refused=true;return false;}
    selected=p;
    return !hc_sd_fault(p);
}
uint32_t hc_sd_failure(void){return refused?UINT32_MAX:selected==UINT8_MAX?0:hc_sd_fault(selected);}
void hc_sd_abort(void){hc_sd_stop(selected);}
enum {INIT=1,STATUS,READ_SECTOR,WRITE_SECTOR,IOCTL,EXTERNAL,DUPLICATE};
bool hc_sd_bound(uint8_t p){return p<FF_VOLUMES && sd[p].installed;}
uint32_t hc_sd_fault(uint8_t p){
    if(!hc_sd_bound(p))return UINT32_MAX;
    return __atomic_load_n(&sd[p].cause,__ATOMIC_ACQUIRE);
}
static void trip(BYTE p,unsigned op,unsigned code){
    uint32_t good=0;
    __atomic_compare_exchange_n(&sd[p].cause,&good,(op<<8)|code,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
void hc_sd_stop(uint8_t p){if(hc_sd_bound(p))trip(p,EXTERNAL,0);}
static DSTATUS check(BYTE p,unsigned op){
    if(hc_sd_fault(p))return STA_NOINIT;
    DSTATUS r=(op==INIT?sd[p].next.init:sd[p].next.status)(p);
    if(r&(STA_NOINIT|STA_NODISK))trip(p,op,r);
    return hc_sd_fault(p)?STA_NOINIT:r;
}
static DSTATUS init_guard(BYTE p){return check(p,INIT);}
static DSTATUS status_guard(BYTE p){return check(p,STATUS);}
static DRESULT complete(BYTE p,unsigned op,DRESULT r){
    if(r!=RES_OK){trip(p,op,r);return r;}
    return hc_sd_fault(p)?RES_NOTRDY:RES_OK;
}
static DRESULT read_guard(BYTE p,BYTE *b,uint32_t l,UINT n){
    if(hc_sd_fault(p))return RES_NOTRDY;
    return complete(p,READ_SECTOR,sd[p].next.read(p,b,l,n));
}
static DRESULT write_guard(BYTE p,const BYTE *b,uint32_t l,UINT n){
    if(hc_sd_fault(p))return RES_NOTRDY;
    return complete(p,WRITE_SECTOR,sd[p].next.write(p,b,l,n));
}
static DRESULT ioctl_guard(BYTE p,BYTE cmd,void *b){
    if(hc_sd_fault(p))return RES_NOTRDY;
    DRESULT r=sd[p].next.ioctl(p,cmd,b);
    /* This IDF driver returns RES_ERROR for GET_BLOCK_SIZE and unknown
       commands, RES_PARERR for unsupported trim. None is a card fault. */
    if(cmd==CTRL_SYNC || cmd==GET_SECTOR_COUNT || cmd==GET_SECTOR_SIZE ||
       (cmd==CTRL_TRIM && r!=RES_PARERR))return complete(p,IOCTL,r);
    return hc_sd_fault(p)?RES_NOTRDY:r;
}
void hc_sd_register(BYTE p,const ff_diskio_impl_t *impl);
void hc_sd_register(BYTE p,const ff_diskio_impl_t *impl){
    static const ff_diskio_impl_t hooks={
        .init=init_guard,.status=status_guard,.read=read_guard,
        .write=write_guard,.ioctl=ioctl_guard
    };
    if(p>=FF_VOLUMES || !impl)return;
    if(sd[p].installed){trip(p,DUPLICATE,0);return;}
    sd[p].next=*impl;
    sd[p].installed=true;
    ff_diskio_register(p,&hooks);
}
