#pragma once
#include "core.hpp"

namespace hc {
// For up to six distinct terminals: 1..6! identifies the chosen permutation,
// zero preserves simultaneous activation. Decode only on the bounded mask.
struct Order {
    int count=0;
    uint8_t id[actions]{};
    constexpr static int permutations(int n) {
        int k=1;
        while(n>1) k*=n--;
        return k;
    }
    static constexpr unsigned explicit_steps=1023;
    static int decode_visits(const Plan &r,uint8_t *out=nullptr) {
        unsigned used=0,v=r.visits;
        int n=0;
        while(v) {
            unsigned action=v&15u;
            if(!action || action>actions || n>=channels) return -1;
            if(out) out[n]=uint8_t(action-1);
            ++n;used|=1u<<(action-1);v>>=4;
        }
        return used==r.mask?n:-1;
    }
    static bool valid(const Plan &r) {
        if(r.bordered() && (!r.mask || r.lead_s>3600 || r.tail_s>3600 ||
           (r.lead_s && r.trigger!=Trigger::daily && r.trigger!=Trigger::interval))) return false;
        if(bool(r.visits)!=(r.sequence==explicit_steps)) return false;
        if(!r.sequence) return !r.pause_s && !r.varied();
        int n=r.visits?decode_visits(r):__builtin_popcount(r.mask);
        for(int k=2;k<channels;++k) {
            unsigned g=r.gaps[k-2];
            if(g && (k>=n || g>3601 || g==r.pause_s+1u)) return false;
        }
        return n>=2 && n<=channels && (r.visits || r.sequence<=permutations(n)) && r.pause_s<=3600;
    }
    Order()=default;
    explicit Order(const Plan &r) {
        if(r.visits) {
            if(valid(r)) count=decode_visits(r,id);
            return;
        }
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) id[count++]=uint8_t(j);
        if(!r.sequence || !valid(r)) return;
        int rank=r.sequence-1;
        for(int i=0;i<count-1;++i) {
            int unit=permutations(count-1-i);
            int k=i+rank/unit;
            rank%=unit;
            auto selected=id[k];
            for(;k>i;--k) id[k]=id[k-1];
            id[i]=selected;
        }
    }
    bool ambiguous(const Config &c) const {
        for(int k=1;k<count;k++) for(int u=0;u<k;u++)
            if(id[k]!=id[u] && c.commands[id[k]].target==c.commands[id[u]].target) return true;
        return false;
    }
    bool same_port(const Config &c) const {
        if(count<2) return false;
        for(int i=1;i<count;i++)
            if(c.commands[id[i]].target!=c.commands[id[0]].target) return false;
        return true;
    }
    bool repeats_one() const {
        if(count<2) return false;
        for(int k=1;k<count;k++) if(id[k]!=id[0]) return false;
        return true;
    }
    uint16_t rank() const {
        int r=0;
        for(int j=0;j<count;j++) {
            int smaller=0;
            for(int k=j+1;k<count;k++) if(id[k]<id[j]) ++smaller;
            r+=smaller*permutations(count-1-j);
        }
        return uint16_t(r+1);
    }
};
// Rebinding a disabled serial plan may either merge or separate terminals.
// Keep order and delays while switching between explicit visits and a rank.
inline void normalize_reassigned(Config &cfg,int command) {
    if(command<0 || command>=actions) return;
    for(auto &r:cfg.rules) if(!r.enabled && r.sequence && (r.mask&(1u<<command)) && Order::valid(r)) {
        Order order(r);
        unsigned targets=0;
        for(int i=0;i<order.count;i++) {
            auto t=cfg.commands[order.id[i]].target;
            if(!t || t>channels) {targets=0;break;}
            targets|=1u<<t;
        }
        if(!targets) continue;
        if(__builtin_popcount(targets)==order.count) {
            r.visits=0;
            r.sequence=order.rank();
        } else if(!r.visits) {
            for(int i=0;i<order.count;i++) r.visits|=uint32_t(order.id[i]+1)<<(4*i);
            r.sequence=Order::explicit_steps;
        }
    }
}
struct Schedule : Order {
    unsigned offset[actions]{};
    unsigned total=0;
    Schedule(const Config &cfg,const Plan &r):Order(r) {
        for(int i=0;i<count;i++) {
            int j=id[i];
            offset[i]=r.sequence && i?total+r.before(i):r.lead_s;
            unsigned end=offset[i]+cfg.commands[j].seconds;
            if(end>total) total=end;
        }
        if(count) total+=r.tail_s;
    }
};
static_assert(Order::permutations(channels)<1024 && actions==8 && criteria==3);
}
