#pragma once
#include "core.hpp"
#include "display_sum.hpp"
#include <math.h>
#include <string.h>
namespace hc {
// A pure numeric memo. A hit still requires full source, freshness and continuity
// validation on every tick. The output verifier never shares the engine's memo.
class MeanCalculation {
    float inputs[10]{},trip=0,recover=0;
    displayed::Sum exact{};
    uint8_t used=0;
public:
    int8_t trip_side=0,recovery_side=0;
    float value=0;
    void invalidate() {used=0;}
    bool evaluate(const float *x,unsigned n,const Condition &c) {
        if(!x || (n!=3 && n!=5 && n!=10) || !isfinite(c.trip) || !isfinite(c.recover)) return false;
        if(used==n && trip==c.trip && recover==c.recover && !memcmp(x,inputs,n*sizeof(float))) return true;
        for(unsigned j=0;j<n;j++) if(!isfinite(x[j])) return false;
        if(used==n && !memcmp(x+1,inputs,(n-1)*sizeof(float))) {
            // Readers supply newest first. Remove the actual oldest value,
            // even if the last two polls were identical.
            exact.add(displayed::Term::from(inputs[n-1]),-1);
            exact.add(displayed::Term::from(x[0]));
        } else {
            exact={};
            for(unsigned j=0;j<n;j++) exact.add(displayed::Term::from(x[j]));
        }
        value=float(exact.average(n));
        trip_side=int8_t(exact.compare(displayed::Term::from(c.trip),n));
        recovery_side=int8_t(exact.compare(displayed::Term::from(c.recover),n));
        memcpy(inputs,x,n*sizeof(float));trip=c.trip;recover=c.recover;used=uint8_t(n);
        return true;
    }
};
static_assert(sizeof(MeanCalculation)<=144);

// Written only on completed polls. The UI and decision ticks never append samples.
class PollHistory {
public:
    static constexpr int depth=10;
private:
    struct Row {int64_t ms;float values[width];};
    struct Ring {
        Row rows[depth];
        unsigned head,used;
        Protocol protocol;
        uint8_t address;
        const Row &back(unsigned offset=0) const {return rows[(head+depth-1-offset)%depth];}
        bool matches(const Sensor &s) const {return address==s.address && protocol==s.protocol;}
    } slots_[slots]{};
public:
    void clear() {for(auto &q:slots_) q.used=0;}
    void record(int slot,const Sensor &sensor,const Sample &s) {
        if(slot<0 || slot>=slots) return;
        auto &q=slots_[slot];
        if(s.status!=Status::valid || s.ms<0 || !sensor.period_s) {q.used=0;return;}
        if(q.used && q.matches(sensor) && s.ms<=q.back().ms) {
            // A reused timestamp cannot establish a second observation.
            if(s.ms<q.back().ms) q.used=0;
            return;
        }
        if(q.used && (s.skipped || !q.matches(sensor) || s.ms-q.back().ms>2000LL*sensor.period_s)) q.used=0;
        q.address=sensor.address;q.protocol=sensor.protocol;
        auto &dst=q.rows[q.head];dst.ms=s.ms;
        for(int k=0;k<width;k++) dst.values[k]=s.values[k];
        q.head=(q.head+1)%depth;
        if(q.used<depth) ++q.used;
    }
    bool recent(int slot,unsigned offset,unsigned field,float &value) const {
        if(slot<0 || slot>=slots || field>=width || offset>=slots_[slot].used) return false;
        value=slots_[slot].back(offset).values[field];
        return isfinite(value);
    }
    // Returns the number of contiguous observations, or -1 if the source is inconsistent.
    int read(int slot,const Sensor &sensor,const Sample &s,unsigned field,Reduction op,int64_t since,float &out,MeanCalculation *calc=nullptr,const Condition *condition=nullptr) const {
        if(slot<0 || slot>=slots || field>=width || !op.valid() || s.status!=Status::valid) return -1;
        auto &q=slots_[slot];
        if(!q.used) return 0;
        if(!q.matches(sensor) || q.back().ms!=s.ms || q.back().values[field]!=s.values[field]) return -1;
        if(op.displayed() && (!calc || !condition)) return -1;
        float inputs[depth];
        double sum=0;
        float extreme=s.values[field];
        unsigned n=0;
        for(;n<op.count() && n<q.used;n++) {
            const auto &row=q.back(n);
            if(row.ms<since) break;
            float x=row.values[field];
            if(!isfinite(x)) break;
            if((op.kind()==2 && x<extreme) || (op.kind()==3 && x>extreme)) extreme=x;
            if(op.displayed()) inputs[n]=x;
            else sum+=x;
        }
        if(n==op.count()) {
            if(op.displayed()) {
                if(!calc->evaluate(inputs,n,*condition)) return -1;
                out=calc->value;
            }
            else out=op.kind()==1?float(sum/n):extreme;
        }
        return int(n);
    }
};
static_assert(sizeof(PollHistory)<=3072);
}
