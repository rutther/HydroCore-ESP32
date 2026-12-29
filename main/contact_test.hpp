#pragma once
#include "supervision.hpp"
namespace hc {
// Observe only. A test has no reference to actuators, bindings, alarm confirmation or flash.
struct ContactTest {
    enum Fault : uint8_t { ok, wrong, coupled, gap, unstable, timeout, inhibited };
    static constexpr int stable_ms=500;
    int64_t started=0,previous=0,since=0,unknown=-1,completed_start=0;
    uint32_t passes=0;
    int8_t base=-1,candidate=-1,step=-1;
    Fault error=ok;
    bool active() const {return step>=0 && step<5 && error==ok;}
    bool can_restart(int d1,int d2) const {
        return !active() && (step<0 || base<0 || (d1==(base&1) && d2==(base>>1)));
    }
    void close() {step=-1;error=ok;}
    void start(int64_t now) {
        started=previous=now;unknown=-1;step=0;error=ok;base=candidate=-1;
    }
    void observe(int64_t now,int d1,int d2) {
        if(!active()) return;
        if(now<previous || now-previous>Contacts::limit_ms) {error=gap;return;}
        previous=now;
        if(now-started>=180000) {error=timeout;return;}
        if((d1!=0 && d1!=1) || (d2!=0 && d2!=1)) {
            if(unknown<0) unknown=now;
            if(now-unknown>=1000) error=unstable;
            candidate=-1;
            return;
        }
        unknown=-1;
        int bits=d1+2*d2;
        if(step) {
            int delta=bits^base;
            if(delta==3) {error=coupled;return;}
            if(delta && delta!=(step<=2?1:2)) {error=wrong;return;}
            if(bool(delta)!=bool(step&1)) {candidate=-1;return;}
        }
        if(bits!=candidate) {candidate=int8_t(bits);since=now;return;}
        if(now-since<stable_ms) return;
        if(!step) base=int8_t(bits);
        candidate=-1;
        if(++step==5) {++passes;completed_start=started;}
    }
};
using ContactRequest=bool(*)(bool begin);
}
