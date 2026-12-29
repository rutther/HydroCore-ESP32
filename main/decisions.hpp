#pragma once
#include "control.hpp"
#include "supervision.hpp"
#include <math.h>
namespace hc {
// Copied at admission, never reconstructed from the current plan or a time bucket.
struct TriggerProof {
    struct Reading {
        uint8_t address;
        Protocol protocol;
        uint8_t metric,comparison;
        constexpr Comparison op() const {return {comparison};}
        float trip,value;
        uint32_t age_ms;
    };
    Reading row[criteria]{};
    Trigger kind{};
    uint8_t count=0,met=0;
    uint16_t sustain=0;
    Reduction reduction{};
    float inputs[criteria][10]{}; // oldest first
    float last(int j) const {return inputs[j][reduction.count()-1];}
    bool has_strict() const {
        for(int j=0;j<count && j<criteria;++j) if(row[j].op().strict()) return true;
        return false;
    }
    double precise_mean(int j) const {
        displayed::Sum sum;
        for(unsigned n=0;n<reduction.count();++n) sum.add(displayed::Term::from(inputs[j][n]));
        return sum.average(reduction.count());
    }
    int side(int j) const {
        auto &a=row[j];
        if(!reduction.displayed()) return (a.value>a.trip)-(a.value<a.trip);
        displayed::Sum sum;
        for(unsigned n=0;n<reduction.count();++n) sum.add(displayed::Term::from(inputs[j][n]));
        return sum.compare(displayed::Term::from(a.trip),reduction.count());
    }
    bool consistent(int j) const {
        const auto n=reduction.count();
        displayed::Sum exact;
        double sum=0;
        float extreme=last(j);
        for(unsigned i=n;i>0;--i) {
            float x=inputs[j][i-1];
            if(!isfinite(x)) return false;
            if(reduction.displayed()) exact.add(displayed::Term::from(x));
            else sum+=x;
            if((reduction.kind()==2 && x<extreme) || (reduction.kind()==3 && x>extreme)) extreme=x;
        }
        if(reduction.displayed()) return row[j].value==float(exact.average(n));
        return row[j].value==(reduction.kind()==1?float(sum/n):extreme);
    }
    bool valid(int64_t at) const {
        if(!reduction.valid()) return false;
        if(!count) return !reduction.code && !met && !sustain && kind==Trigger::unused;
        if(count>criteria || !met || (met>>count) || sustain>3600 ||
           (kind!=Trigger::any && kind!=Trigger::all) ||
           (kind==Trigger::all && met!=(1u<<count)-1)) return false;
        for(int j=0;j<count;++j) {
            auto &a=row[j];auto *m=lookup(a.protocol);
            if(!m || a.metric>=m->count || !a.address || a.address>247 || !a.op().valid() ||
               a.age_ms>7200000 || int64_t(a.age_ms)>at || !isfinite(a.trip) || !isfinite(a.value)) return false;
            if(reduction.code && !consistent(j)) return false;
            bool hit=a.op().accepts(side(j));
            if((met&(1u<<j))?!hit:(!sustain && hit)) return false;
        }
        return true;
    }
    static TriggerProof capture(const Config &cfg,const Plan &rule,const Sample *samples,
                                int64_t now,uint8_t mask,const float *compared=nullptr,const PollHistory *polls=nullptr) {
        TriggerProof proof{};
        if(!samples || rule.count>criteria) return {};
        proof.reduction=rule.reduction;
        if(rule.reduction.code && (!rule.reduction.valid() || !compared || !polls)) return {};
        proof.kind=rule.trigger;proof.count=rule.count;proof.met=mask;proof.sustain=rule.sustain_s;
        for(int j=0;j<rule.count;++j) {
            auto &c=rule.when[j];
            int k=source(cfg,c);
            if(k<0 || samples[k].ms<0 || freshness(samples[k],cfg.sensors[k],now)!=Status::valid) return {};
            if(rule.reduction.code) {
                unsigned n=rule.reduction.count();
                for(unsigned i=0;i<n;++i)
                    if(!polls->recent(k,n-1-i,c.metric,proof.inputs[j][i])) return {};
                if(proof.last(j)!=samples[k].values[c.metric]) return {};
            }
            proof.row[j]={c.address,c.protocol,c.metric,c.comparison,c.trip,rule.reduction.code?compared[j]:samples[k].values[c.metric],uint32_t(now-samples[k].ms)};
        }
        return proof.valid(now)?proof:TriggerProof{};
    }
};
struct LogItem {
    int64_t ms;
    Decision result;
    uint8_t plan,mask;
    int8_t levels[2];
    bool reconfigured;
    Pause pause;
    Load load;  // Meaningful for a single-channel event.
    int64_t utc;
    uint32_t batch;
    uint8_t blockers; // DI1, DI2, NC or incomplete binding.
    uint32_t blocked_by=0; // One nibble per port. Zero for legacy aggregate-only events.
    uint8_t verify=0;
    TriggerProof proof{};
    unsigned cause(int k) const {return (blocked_by>>(4*k))&15;}
    bool mapping_valid() const {
        if(!proof.valid(ms) || (proof.count && (result!=Decision::running || reconfigured || blockers))) return false;
        if(verify>3 || (verify&~blockers)) return false;
        if(!blocked_by) return !verify;
        if(result!=Decision::interlock || blocked_by>>(4*channels)) return false;
        unsigned seen=0;
        for(int k=0;k<channels;k++) {
            auto a=cause(k);
            if(a && (!(mask&(1<<k)) || (a&(a-1)))) return false;
            seen|=a;
        }
        return seen==blockers;
    }
};
struct DecisionLog {
    static constexpr int capacity=30;
    int used,head;
    uint64_t produced;
    void add(LogItem item) {
        entries[head]=item;
        head=(head+1)%capacity;
        if(used<capacity) ++used;
        ++produced;
    }
    LogItem entries[capacity];
    uint32_t last_blocks[plans];
    void record(const Config &cfg,const Result &before,const Result &after,const int8_t (&levels)[2],int64_t now,bool editing=false,Pause pause=Pause::active,int64_t utc=0,const Sample *samples=nullptr,const PollHistory *polls=nullptr) {
        for(int i=0;i<plans;i++) {
            const auto &r=cfg.rules[i];
            if(!r.enabled) continue;
            auto v=after.state[i];
            const bool missed=(after.missed_now&(1u<<i)) && !editing;
            if(v==Decision::skipped && !missed) continue;
            const bool changed=before.state[i]!=v;
            if(!changed && !missed && v!=Decision::interlock) continue;
            bool cut=before.state[i]==Decision::running;
            if(editing && !cut && pause!=Pause::configuration) continue;
            if(!cut && !missed && (v==Decision::off || v==Decision::collecting || v==Decision::waiting || v==Decision::ready ||
                (v==Decision::cooldown && before.state[i]==Decision::complete))) continue;
            unsigned mask=0;
            for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
                unsigned n=cfg.commands[j].target;
                if(n && n<=channels) mask|=1u<<(n-1);
            }
            Load load=Load::unused;
            uint8_t blocked=0;
            uint32_t mapping=0;
            for(int k=0;k<channels;k++) if(mask&(1u<<k)) {
                auto &b=cfg.bindings[k];
                if(mask==(1u<<k)) load=b.load;
                if(v!=Decision::interlock) continue;
                unsigned reason=0;
                switch(check_guard(b,levels)) {
                    case Interlock::pass:
                        if(held_for_tank(b.guard,after.verify)) reason=1u<<guarded_tank(b.guard);
                        break;
                    case Interlock::nc: reason=4;break;
                    case Interlock::not_set: reason=8;break;
                    case Interlock::unknown:
                    case Interlock::blocked: reason=b.guard>=Guard::d2_open?2:1;break;
                    default:break;
                }
                blocked|=reason;mapping|=reason<<(4*k);
            }
            // Keep the cause next to a missed appointment even if the original
            // interlock record has already rolled out of the history.
            uint8_t verify=blocked&after.verify;
            uint32_t snapshot=mapping|(uint32_t(verify)<<28);
            for(int k=0;k<2;k++) if(blocked&(1<<k))
                snapshot|=uint32_t(levels[k]+1)<<(24+2*k);
            const bool record_reason=changed || snapshot!=last_blocks[i] || (missed && v==Decision::interlock);
            if(!record_reason && !missed) continue;
            last_blocks[i]=snapshot;
            LogItem entry{now,v,uint8_t(i+1),uint8_t(mask),{levels[0],levels[1]},editing,pause,load,utc,0,blocked,mapping,verify};
            if(v==Decision::running && r.count && !editing)
                entry.proof=TriggerProof::capture(cfg,r,samples,now,after.qualified[i],after.compared[i],polls);
            if(record_reason && v!=Decision::skipped) add(entry);
            if(missed) {
                entry.result=Decision::skipped;
                entry.blockers=entry.verify=0;entry.blocked_by=0;
                add(entry);
            }
        }
    }
    LogItem at(int i) const {
        if(i<0 || i>=used) return {};
        return entries[(head+capacity-i-1)%capacity];
    }
};
}
