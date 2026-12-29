#pragma once
#include <stdint.h>
#include <stdio.h>
namespace hc {
// Offset of the local wall clock from UTC. Never alter an RTC, UTC stamp or trigger on a zone change.
struct Zone {
    int minutes=0;
    bool valid() const {return minutes>=-720 && minutes<=840 && !(minutes%15);}
    int64_t delta() const {return int64_t(minutes)*60000;}
    unsigned local(unsigned utc) const {return (utc+1440+minutes)%1440;}
    unsigned universal(unsigned wall) const {return (wall+1440-minutes)%1440;}
    int day_shift(unsigned utc) const {
        int local=int(utc)+minutes;
        return local<0?-1:local>=1440?1:0;
    }
    static uint8_t rotate(uint8_t mask,int delta) {
        unsigned k=unsigned((delta+7)%7);
        return uint8_t(((unsigned(mask)<<k)|(unsigned(mask)>>(7-k)))&127);
    }
    uint8_t local_days(uint8_t mask,unsigned utc) const {return rotate(mask,day_shift(utc));}
    uint8_t utc_days(uint8_t mask,unsigned utc) const {return rotate(mask,-day_shift(utc));}
    void format(char (&out)[12]) const {
        if(!minutes) {snprintf(out,sizeof(out),"UTC");return;}
        unsigned n=unsigned(minutes<0?-minutes:minutes);
        snprintf(out,sizeof(out),"UTC%c%02u:%02u",minutes<0?'-':'+',n/60%100,n%60);
    }
    uint32_t pack() const {
        if(!valid()) return 0;
        unsigned q=unsigned(minutes/15+48);
        return 0x5a310000u|(q<<8)|(q^255u);
    }
    static bool unpack(uint32_t word,Zone &out) {
        Zone z{(int((word>>8)&255)-48)*15};
        if(!word || z.pack()!=word) return false;
        out=z;return true;
    }
};
enum class ZoneState:uint8_t {idle,saving,ok,failed,damaged};
using SaveZone=bool(*)(Zone);
}
