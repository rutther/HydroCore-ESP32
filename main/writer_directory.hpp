#pragma once
#include "volume.hpp"
#include "ff.h"
#include <stdio.h>
namespace hc {
// One owner in the archive task. In the pinned IDF, closedir() destroys the
// VFS wrapper on FR_TIMEOUT, before FatFs decrements the directory lock.
// Keep the real FF_DIR until f_closedir confirms release. No reader slot,
// FIL, or heap allocation is needed for finding the newest segment.
class WriterDirectory {
    static_assert(FF_FS_REENTRANT!=0 && FF_FS_LOCK>0 && FF_VOLUMES<=10);
    FF_DIR folder{};
    FRESULT status=FR_OK;
public:
    WriterDirectory()=default;
    WriterDirectory(const WriterDirectory &)=delete;
    WriterDirectory &operator=(const WriterDirectory &)=delete;
    bool released() {
        if(status==FR_OK) return true;
        if(status!=FR_TIMEOUT || isolated()) return false;
        status=f_closedir(&folder);
        if(status!=FR_OK) Staging::failed_io();
        return status==FR_OK;
    }
    template<class Parse> bool scan(unsigned drive,uint32_t &highest,Parse parse) {
        if(isolated() || drive>=FF_VOLUMES || !released()) return false;
        char path[]="0:/HC7LOG";
        path[0]=char('0'+drive);
        auto rc=f_opendir(&folder,path);
        if(rc!=FR_OK) {
            if(rc==FR_TIMEOUT) Staging::failed_io();
            return false;
        }
        FILINFO info{};
        uint32_t last=0;
        bool complete=false;
        while(!isolated()) {
            rc=f_readdir(&folder,&info);
            if(rc!=FR_OK) {
                if(rc==FR_TIMEOUT) Staging::failed_io();
                break;
            }
            if(!info.fname[0]) {complete=true;break;}
            uint32_t id=0;
            if(!parse(info.fname,id)) break;
            if(id>last) last=id;
        }
        status=f_closedir(&folder);
        if(status!=FR_OK) {
            Staging::failed_io();
            // Retry only on the writer's next capacity/append cycle.
            // A partial listing must never select a file for writing.
            return false;
        }
        if(!complete || isolated()) return false;
        highest=last;
        return true;
    }
};
}
