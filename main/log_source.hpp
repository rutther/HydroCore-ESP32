#pragma once
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SOURCE)
#include "fat_source.hpp"
namespace hc {using LogSource=FatSource;}
#else
#include "card_directory.hpp"
#include <stdio.h>
namespace hc {
struct LogSource {
    using File=FILE;
    DIR *dir=nullptr;
    LogEntry entry;
    bool prepare() {return true;}
    bool directory(const char *name) {dir=card_open(name);return dir!=nullptr;}
    const char *next(bool &ok) {
        auto item=entry.next(dir);
        ok=item || errno==0;
        return item?item->d_name:nullptr;
    }
    bool closed() {return closedir(dir)==0;}
    File *input(const char *name) {return fopen(name,"rb");}
    bool close_file(File *file) {return fclose(file)==0;}
    bool length(File *file,size_t end) {return !fseek(file,0,SEEK_END) && ftell(file)==long(end);}
    bool seek(File *file,size_t pos) {return !fseek(file,long(pos),SEEK_SET);}
    bool read_exact(File *file,void *buf,size_t n) {return fread(buf,1,n,file)==n && !ferror(file);}
};
}
#endif
