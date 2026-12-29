#pragma once
#include <stdint.h>
#include <string.h>

namespace hc {
enum class TimeMode:uint8_t {pool,local,off};
enum class TimeSave:uint8_t {idle,pending,ok,error,damaged};
struct TimeSource {
    TimeMode mode;
    char ip[16];
    bool valid() const {
        if(mode!=TimeMode::local) return mode<=TimeMode::off && ip[0]==0;
        size_t i=0;
        for(unsigned n=0;n<4;n++) {
            unsigned value=0,start=i;
            while(i<sizeof(ip) && ip[i]>='0' && ip[i]<='9') {
                if(i-start>=3) return false;
                value=10*value+(ip[i++]-'0');
            }
            if(i==start || i>=sizeof(ip) || value>255 || (i-start>1 && ip[start]=='0') ||
               (n==0 && (!value || value==127 || value>=224))) return false;
            if(ip[i++]!=(n==3?0:'.')) return false;
        }
        return true;
    }
    bool operator==(const TimeSource &other) const {
        return mode==other.mode && !strncmp(ip,other.ip,sizeof(ip));
    }
    const char *name() const {
        return mode==TimeMode::local?ip:mode==TimeMode::pool?"pool.ntp.org":"仅手动";
    }
};
struct TimeLink {
    TimeSource source;
    TimeSave save;
    uint32_t revision;
    bool accepts;
    bool current(uint32_t generation, bool online) const {
        return online && revision==generation && source.mode!=TimeMode::off &&
               save!=TimeSave::damaged && save!=TimeSave::pending && save!=TimeSave::error;
    }
};
}
