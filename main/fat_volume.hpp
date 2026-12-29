#pragma once
// The BSP mounts exactly this SD card before starting the copy worker.
// Read its directory entries directly. vfs_fat caches the last name and
// directory path per volume, not per handle. Never assume drive zero.
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "ff.h"
#include "diskio_sdmmc.h"
#include "bsp/esp-bsp.h"
#endif
#include "fat_source.hpp"
namespace hc {
template<class Consumer>
bool read_fat_parts(const char *path,Consumer &out) {
    static_assert(FF_FS_REENTRANT && FF_VOLUMES<=10,"Check FatFs volume mapping");
    FatSource source;
    if(!out.current() || !source.prepare() || !source.export_directory(path)) return false;
    bool complete=false;
    unsigned count=0;
    while(out.current()) {
        auto file=source.export_entry();
        if(!file) break;
        if(!*file->fname) {complete=count==out.parts;break;}
        if((file->fattrib&AM_DIR) || !out.consume(file->fname,file->fsize)) break;
        ++count;
    }
    // The destructor and background worker own any timeout. Never certify
    // this attempt after an initial close error, even if release succeeds.
    return source.close_export_directory(out.close_fault) && complete && out.current();
}
}
