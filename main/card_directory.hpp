#pragma once
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif

namespace hc {
// IDF 5.5.5 vfs_fat.c keeps one path and a stat cache per volume,
// partly outside its mutex. Guard opendir and stat even when the
// log and export scanners bypass the VFS readdir cache.
// Lock order: SegmentLock -> CardMetadata. Never the other way around.
// No loop over multiple entries, writes or callbacks under CardMetadata.
class CardMetadata {
public:
#ifdef ESP_PLATFORM
    static inline SemaphoreHandle_t gate=nullptr;
    static bool initialize() {gate=xSemaphoreCreateMutex();return gate!=nullptr;}
    CardMetadata(){xSemaphoreTake(gate,portMAX_DELAY);}
    ~CardMetadata(){int saved=errno;xSemaphoreGive(gate);errno=saved;}
#else
    CardMetadata(){}
    ~CardMetadata(){}
#endif
    CardMetadata(const CardMetadata &)=delete;
    CardMetadata &operator=(const CardMetadata &)=delete;
};
static inline int card_stat(const char *path,struct stat *s) {
    CardMetadata guard;
    errno=0;
    return stat(path,s);
}
static inline DIR *card_open(const char *path) {
    CardMetadata guard;
    return opendir(path);
}
// History files may grow between listing and stat. On the P4 bypass
// readdir's volume-wide size cache entirely for the log directory.
struct LogEntry {
#ifdef ESP_PLATFORM
    struct dirent item;
#endif
    dirent *next(DIR *dir) {
        errno=0;
#ifdef ESP_PLATFORM
        dirent *out=nullptr;
        int error=readdir_r(dir,&item,&out);
        if(error) {errno=error>0?error:EIO;return nullptr;}
        errno=0;
        return out;
#else
        return readdir(dir);
#endif
    }
};
}
