#pragma once
// Native FatFs owners for the three concurrent archive visitors. The BSP
// mounts a single volume once. Never reclaim objects by path or descriptor.
#include "volume.hpp"
#include "hc_head.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include <new>
#endif
namespace hc {
class FatSource {
    static_assert(FF_FS_LOCK>3 && FF_FS_REENTRANT && FF_VOLUMES<=10);
#if FF_USE_DYN_BUFFER
#error Validate f_close ownership again before enabling dynamic FatFs buffers
#endif
    enum State : uint32_t { idle, active, export_pending, export_retry, export_failed, pending, retrying, unresolved };
    enum Kind { none, reading, listing, exporting };
    struct Handles {
        FIL input;
        FF_DIR folder;
        FILINFO info;
        Kind kind;
        FRESULT release() {
            auto r=kind==reading?f_close(&input):f_closedir(&folder);
            if(r==FR_OK) kind=none;
            else Staging::failed_io();
            return r;
        }
    };
    struct Slot {
        uint32_t state;
        Handles *p;
        bool take(uint32_t from,uint32_t to) {
            return __atomic_compare_exchange_n(&state,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        }
        void give(State next) {
            if(next==idle) {free(p);p=nullptr;}
            __atomic_store_n(&state,uint32_t(next),__ATOMIC_RELEASE);
        }
    };
    static inline Slot slots_[3]{};
    static inline uint32_t releases_=0;
    static void settled(Slot &s,FRESULT result,bool retried_file) {
        // This FF_DIR can never lock an HC7LOG file. Reserve the owner
        // but leave the other two reader slots available to visitors.
        auto state=after(result);
        if(result!=FR_OK && s.p->kind==exporting)
            state=result==FR_TIMEOUT?export_pending:export_failed;
        s.give(state);
        if(retried_file && result==FR_OK) __atomic_add_fetch(&releases_,1u,__ATOMIC_RELEASE);
    }
    Slot *slot=nullptr;
    FRESULT failure=FR_OK;
    static bool map(const char *path,char (&out)[40]) {
        constexpr char mount[]=BSP_SD_MOUNT_POINT "/";
        if(!bsp_sdcard || strncmp(path,mount,sizeof mount-1)) return false;
        auto name=path+sizeof mount-1;
        if(strcmp(name,"HC7LOG") && (strncmp(name,"HC7LOG/",7) || strlen(name)!=19 ||
           strspn(name+7,"0123456789ABCDEF")!=8 || strcmp(name+15,".HC7"))) return false;
        unsigned drive=ff_diskio_get_pdrv_card(bsp_sdcard);
        if(drive>=FF_VOLUMES) return false;
        snprintf(out,sizeof out,"%u:/%.19s",drive,name);
        return true;
    }
    static State after(FRESULT r) {return r==FR_OK?idle:r==FR_TIMEOUT?pending:unresolved;}
    static bool completed(FRESULT result) {
        if(result==FR_TIMEOUT) Staging::failed_io();
        return result==FR_OK;
    }
    bool finish() {
        failure=slot->p->release();
        return failure==FR_OK;
    }
public:
    using File=FIL;
    FatSource()=default;
    FatSource(const FatSource &)=delete;
    FatSource& operator=(const FatSource &)=delete;
    ~FatSource() {
        if(!slot) return;
        // Run only after caller's per-block SegmentLock is gone. A timeout
        // precedes dec_share in the pinned IDF. Other errors are not retried.
        if(failure==FR_OK && slot->p->kind!=none) finish();
        const bool retried_file=failure==FR_TIMEOUT && slot->p->kind==reading;
        if(failure==FR_TIMEOUT && !isolated()) finish();
        settled(*slot,failure,retried_file);
    }
    static bool export_damaged() {
        for(auto &s:slots_) if(__atomic_load_n(&s.state,__ATOMIC_ACQUIRE)==export_failed) return true;
        return false;
    }
    static bool export_paused() {
        for(auto &s:slots_) {
            auto st=__atomic_load_n(&s.state,__ATOMIC_ACQUIRE);
            if(st==export_pending || st==export_retry || st==export_failed) return true;
        }
        return false;
    }
    static bool blocked() {
        for(auto &s:slots_) if(__atomic_load_n(&s.state,__ATOMIC_ACQUIRE)>=pending) return true;
        return false;
    }
    static bool damaged() {
        for(auto &s:slots_) if(__atomic_load_n(&s.state,__ATOMIC_ACQUIRE)==unresolved) return true;
        return false;
    }
    static uint32_t releases() {return __atomic_load_n(&releases_,__ATOMIC_ACQUIRE);}
    static void recover_one() {
        if(isolated()) return;
        // One background consumer, no acquisition or network mutex.
        static unsigned cursor=0;
        for(unsigned n=0;n<3;++n) {
            auto &s=slots_[cursor];cursor=(cursor+1)%3;
            if(s.take(pending,retrying) || (!Staging::busy() && s.take(export_pending,export_retry))) {
                const bool file=s.p->kind==reading;
                settled(s,s.p->release(),file);
                return;
            }
        }
    }
    bool prepare() {
        if(slot || isolated() || blocked()) return false;
        for(auto &s:slots_) if(s.take(idle,active)) {
            auto raw=heap_caps_malloc(sizeof(Handles),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(!raw) {s.give(idle);return false;}
            s.p=new(raw) Handles{};
            slot=&s;
            return !blocked();
        }
        return false;
    }
    bool directory(const char *path) {
        char name[40];
        if(!slot || slot->p->kind!=none || !map(path,name) || !completed(f_opendir(&slot->p->folder,name))) return false;
        slot->p->kind=listing;return true;
    }
    // Use the same owner and retry policy without widening the log whitelist.
    bool export_directory(const char *path) {
        constexpr char mount[]=BSP_SD_MOUNT_POINT "/";
        if(!slot || !path || export_paused() || !bsp_sdcard || strncmp(path,mount,sizeof mount-1)) return false;
        const char *id=path+sizeof mount-1;
        if(strlen(id)!=8 || strspn(id,"0123456789ABCDEF")!=8) return false;
        const unsigned drive=ff_diskio_get_pdrv_card(bsp_sdcard);
        char name[16];
        if(drive>=FF_VOLUMES || snprintf(name,sizeof name,"%u:/%.8s",drive,id)!=11) return false;
        auto &h=*slot->p;
        if(h.kind!=none || !completed(f_opendir(&h.folder,name))) return false;
        h.kind=exporting;return true;
    }
    const FILINFO *export_entry() {
        if(!slot || slot->p->kind!=exporting || failure!=FR_OK) return nullptr;
        auto &h=*slot->p;
        return completed(f_readdir(&h.folder,&h.info))?&h.info:nullptr;
    }
    bool close_export_directory(bool &fault) {
        if(!slot || slot->p->kind!=exporting || failure!=FR_OK) return false;
        if(finish()) return true;
        if(failure!=FR_TIMEOUT) fault=true;
        return false;
    }
    const char *next(bool &ok) {
        auto &h=*slot->p;
        ok=completed(f_readdir(&h.folder,&h.info));
        return ok && *h.info.fname?h.info.fname:nullptr;
    }
    bool closed() {return finish();}
    File *input(const char *path) {
        char name[40];
        auto &h=*slot->p;
        if(h.kind!=none || !map(path,name) || !completed(f_open(&h.input,name,FA_READ))) return nullptr;
        h.kind=reading;return &h.input;
    }
    // Public exports live directly under the mounted root, or in a
    // numbered directory. Keep archive lookup's separate whitelist.
    File *export_input(const char *path,uint32_t bytes) {
        constexpr char mount[]=BSP_SD_MOUNT_POINT "/";
        if(!slot || !bsp_sdcard || strncmp(path,mount,sizeof mount-1)) return nullptr;
        const char *id=path+sizeof mount-1;
        auto len=strlen(id);
        if((len!=12 && len!=21) || strspn(id,"0123456789ABCDEF")!=8 ||
           (len==21 && (id[8]!='/' || strspn(id+9,"0123456789")!=8)) ||
           strcmp(id+len-4,".CSV")) return nullptr;
        const unsigned drive=ff_diskio_get_pdrv_card(bsp_sdcard);
        char name[28];
        if(drive>=FF_VOLUMES || snprintf(name,sizeof name,"%u:/%.21s",drive,id)!=int(len+3)) return nullptr;
        auto &h=*slot->p;
        if(h.kind!=none) return nullptr;
        // Both the volume lock and heap-backed name buffer can fail
        // before inspecting the chain in ff.c. Retry only for allocation
        // safety. Never issue a positive receipt after a missed check.
        bool interrupted=false;
        auto opened=f_open(&h.input,name,FA_READ);
        if(opened==FR_TIMEOUT || opened==FR_NOT_ENOUGH_CORE) {
            if(opened==FR_TIMEOUT) Staging::failed_io();
            if(isolated()) return nullptr;
            interrupted=true;
            opened=f_open(&h.input,name,FA_READ);
        }
        if(opened!=FR_OK) {
            // The public entry was just seen. No usable FIL means no
            // evidence that a subsequent append can safely allocate.
            if(!isolated()) Staging::unsafe_allocation();
            return nullptr;
        }
        h.kind=reading;
        auto head=hc_export_head(&h.input);
        if(head==FR_TIMEOUT) {
            Staging::failed_io();
            if(isolated()) return nullptr;
            interrupted=true;
            head=hc_export_head(&h.input);
        }
        if(head!=FR_OK && !isolated()) Staging::unsafe_allocation();
        // Destruction releases this original FIL outside SegmentLock.
        if(interrupted || head!=FR_OK || f_size(&h.input)!=bytes) return nullptr;
        return &h.input;
    }
    bool owns(File *f) const {return slot && slot->p->kind==reading && f==&slot->p->input && failure==FR_OK;}
    bool close_file(File *f) {return owns(f) && finish();}
    // A broken start cluster must never reach f_lseek's create_chain
    // branch. Also traverse the advertised length before exposing a prefix.
    bool valid_start(File *f) const {
        return owns(f) && f->obj.fs && (!f_size(f) || (f->obj.sclust>=2 && f->obj.sclust<f->obj.fs->n_fatent));
    }
    bool length(File *f,size_t expected) {return owns(f) && f_size(f)==expected && seek(f,expected);}
    bool seek(File *f,size_t pos) {return valid_start(f) && completed(f_lseek(f,pos)) && f_tell(f)==pos;}
    bool read_exact(File *f,void *buf,size_t n) {
        UINT got=0;
        return valid_start(f) && completed(f_read(f,buf,n,&got)) && got==n;
    }
};
}
