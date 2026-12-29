#pragma once
#include "core.hpp"
namespace hc {
// Fixed cost per sensor. Count accepted scheduled polls only, never maintenance reads.
struct Register07 {
    int64_t last_age_ms;
    uint16_t code,last;
    bool known;
};
struct Quality {
    static constexpr int capacity=32;
    Status results[capacity];
    uint32_t durations[capacity];
    uint32_t measured;
    uint8_t used,next,exception;
    int64_t bad_ms;
    uint32_t skipped;
    int64_t reported_ms;
    uint16_t reported;
    Register07 alarm(const Sample &s,const Sensor &meter,int64_t now) const {
        if(meter.protocol!=Protocol::ph) return {};
        const bool known=s.mode_observed && now>=s.ms && now-s.ms<=2000LL*meter.period_s;
        const bool prior=reported && now>=reported_ms;
        return {prior?now-reported_ms:-1,known?s.warning:uint16_t{},prior?reported:uint16_t{},known};
    }
    int index(int i) const {return (next+capacity-used+i)%capacity;}
    Status at(int i) const {return results[index(i)];}
    void add(const Sample &s,const Telegram *p) {
        skipped=s.skipped>UINT32_MAX-skipped?UINT32_MAX:skipped+s.skipped;
        if(s.mode_observed && s.warning) {reported=s.warning;reported_ms=s.ms;}
        results[next]=s.status;
        uint32_t bit=uint32_t(1)<<next;
        if(p) {measured|=bit;durations[next]=p->duration;}
        else measured&=~bit;
        if(s.status!=Status::valid) {bad_ms=s.ms;exception=s.exception;}
        next=(next+1)%capacity;
        if(used<capacity) ++used;
    }
    struct Summary {
        int good,streak,counts[6];
        Status last;
        bool timed;
        uint32_t peak;
    };
    Summary summary() const {
        Summary r{};
        for(int i=0;i<used;++i) {
            auto j=index(i);
            if(measured&(uint32_t(1)<<j)) {
                r.timed=true;
                if(durations[j]>r.peak) r.peak=durations[j];
            }
            auto s=results[j];
            if(s==Status::valid) {++r.good;r.streak=0;continue;}
            ++r.streak;r.last=s;
            int k=s==Status::timeout?0:s==Status::bad_crc?1:s==Status::wrong_slave?2:
                  s==Status::exception?3:s==Status::io || s==Status::malformed?4:5;
            ++r.counts[k];
        }
        return r;
    }
};
static_assert(sizeof(Quality)<=208);
}
