#pragma once
#include <stdio.h>
#include "volume.hpp"
#include "update.hpp"
namespace hc {
// The last read, the end marker and close all belong to the check.
// Never call the installer finish callback on an unsettled input.
class CardInput {
    FILE *file;
    int (*release)(FILE *);
public:
    explicit CardInput(FILE *f,int (*closer)(FILE *)=fclose):file(f),release(closer){}
    CardInput(const CardInput&)=delete;
    CardInput& operator=(const CardInput&)=delete;
    ~CardInput(){if(file)close();}
    bool close(){
        auto p=file;
        file=nullptr;
        return p && release(p)==0 && !isolated();
    }
    bool read(uint8_t *buf,size_t n){
        return file && !isolated() && fread(buf,1,n,file)==n && !ferror(file) && !isolated();
    }
    Install end_result(){
        if(!file) return Install::io;
        bool extra=!isolated() && fgetc(file)!=EOF;
        bool failed=ferror(file) || (!extra && !feof(file));
        if(!close() || failed) return Install::io;
        return extra?Install::changed:Install::idle;
    }
};
}
