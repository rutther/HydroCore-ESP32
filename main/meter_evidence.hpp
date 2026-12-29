#pragma once
#include "core.hpp"
#include <stdio.h>
namespace hc {
// Indices are stable only during an unmodified boot. The verifier enforces epoch zero.
struct MeterEvidence {
    unsigned epoch,read[slots],saved[slots],skipped[slots];
    void completed(int i,const Sample &s) {
        if(unsigned(i)>=slots) return;
        if(s.status==Status::valid) ++read[i];
        skipped[i]=s.skipped>UINT32_MAX-skipped[i]?UINT32_MAX:skipped[i]+s.skipped;
    }
    void written(const Snapshot &s) {
        if(unsigned(s.index)<slots && s.window.good) ++saved[s.index];
    }
    static constexpr int capacity=slots*52+1;
    void describe(const Sensor (&meters)[slots],char (&out)[capacity]) const {
        int used=0;
        for(int i=0;i<slots;i++) {
            const auto &s=meters[i];
            if(s.protocol==Protocol::none) continue;
            int n=snprintf(out+used,capacity-used,"%s%u:%u:%u:%u:%u:%u:%u",used?",":"",
                unsigned(s.address),unsigned(s.protocol),unsigned(s.period_s),unsigned(s.persist_s),read[i],saved[i],skipped[i]);
            if(n<1 || n>=capacity-used) {out[0]='!';out[1]=0;return;}
            used+=n;
        }
        if(!used) {out[0]='-';out[1]=0;}
    }
};
}
