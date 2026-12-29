#pragma once
#include <stdint.h>
#include "compact.hpp"
namespace hc {
// Pauses are explicitly saved. Only a verified resume can remove a stop.
enum class Pause : uint8_t { active,manual,gap,unreadable,pins,command,configuration };
enum class PauseWrite : uint8_t { idle,pending,failed };
struct Hold {
    Pause reason=Pause::active;
    Pause requested=Pause::active;
    PauseWrite write=PauseWrite::idle;
    uint8_t previous_pins=0; // Saved at boot, distinct from this boot's observations.
    static constexpr uint32_t word(Pause v,uint8_t pins=0) {
        if(v==Pause::pins && pins) {
            if(pins>127) return 0;
            return 0x48500000u | (uint32_t(pins)<<8) | uint8_t(~pins);
        }
        return v==Pause::active?0x484301feu:v==Pause::manual?0x484302fdu:
            v==Pause::gap?0x484304fbu:v==Pause::pins?0x484308f7u:v==Pause::command?0x484310efu:
            v==Pause::configuration?0x484340bfu:0u;
    }
    // A prepared resume must carry both the outstanding review and the
    // earlier stop, even if power fails just after clearing hold_lock.
    // Top byte distinct from the legacy words and their complements.
    static constexpr uint32_t paired(uint8_t why,uint8_t object) {
        return 0x52000000u|(uint32_t(why)<<16)|(uint32_t(object)<<8)|uint8_t(~(why^object));
    }
    static constexpr uint8_t pair_code(uint32_t w) {
        const auto why=uint8_t(w>>16), id=uint8_t(w>>8);
        return id && (why>=128 || (why>0 && why<=uint8_t(Pause::configuration))) &&
               w==paired(why,id)?why:0;
    }
    HC7_COMPACT static constexpr uint8_t pins_in(uint32_t w) {
        if(auto code=pair_code(w)) return uint8_t(code>=128?code&127:0);
        uint8_t mask=uint8_t(w>>8);
        return mask && mask<=127 && word(Pause::pins,mask)==w?mask:0;
    }
    static constexpr uint32_t review(uint8_t object) {
        // Distance >= 2 from both 0x4850 (pins) and 0x4843 (pause).
        return object?0x485f0000u|(uint32_t(object)<<8)|uint8_t(~object):0;
    }
    HC7_COMPACT static constexpr uint8_t review_in(uint32_t w) {
        auto value=uint8_t(w>>8);
        return value && (review(value)==w || pair_code(w))?value:0;
    }
    HC7_COMPACT static constexpr Pause decode(uint32_t w) {
        if(auto code=pair_code(w)) return code>=128?Pause::pins:Pause(code);
        if(review_in(w)) return Pause::configuration;
        if(pins_in(w)) return Pause::pins;
        return w==word(Pause::active)?Pause::active:w==word(Pause::manual)?Pause::manual:
            w==word(Pause::gap)?Pause::gap:w==word(Pause::pins)?Pause::pins:
            w==word(Pause::command)?Pause::command:
            w==word(Pause::configuration)?Pause::configuration:Pause::unreadable;
    }
    void restore(Pause r,uint8_t pins=0) {
        reason=requested=r;write=PauseWrite::idle;
        previous_pins=r==Pause::pins?pins:0;
    }
    uint32_t target(uint8_t latched) const {
        return word(requested,uint8_t(previous_pins|latched));
    }
    bool request(Pause r) {
        if(!word(r)) return false;
        // A new stop can cancel a pending resume, but never erase the evidence
        // that the previous boot ended with a latched output discrepancy.
        if(reason==Pause::pins && r!=Pause::active) r=Pause::pins;
        // Never let a late resume readback release a newer interlock.
        if(write==PauseWrite::pending && !(r==Pause::pins || (r!=Pause::active && requested==Pause::active))) return false;
        if(r!=Pause::active) reason=r;
        requested=r;write=PauseWrite::pending;
        return true;
    }
    // Preserve a known earlier stop and its evidence. Cancel any permission
    // that has not yet been acknowledged. A pin discrepancy takes priority.
    void unconfirmed_config() {
        if(reason==Pause::active) request(Pause::configuration);
        else if(requested==Pause::active || write==PauseWrite::failed)
            request(reason==Pause::unreadable?Pause::configuration:reason);
    }
    bool confirm(Pause written,bool ok) {
        if(write!=PauseWrite::pending || written!=requested) return false;
        if(ok) {reason=requested;if(reason!=Pause::pins) previous_pins=0;}
        write=ok?PauseWrite::idle:PauseWrite::failed;
        return ok && reason==Pause::active;
    }
};
struct Contacts {
    static constexpr unsigned limit_ms=250;
    int64_t last=-1;
    unsigned max_gap=0,stable=0;
    uint8_t filter[2]{};
    int8_t state[2]={-1,-1};
    bool observe(int64_t now,bool d1,bool d2) {
        auto gap=last<0?0:now-last;
        bool missed=gap<0 || gap>limit_ms;
        if(gap>max_gap) max_gap=gap>UINT32_MAX?UINT32_MAX:unsigned(gap);
        if(missed) stable=0;
        last=now;
        if(stable<8) ++stable;
        for(int i=0;i<2;i++) {
            filter[i]=uint8_t((filter[i]<<1)|(i?d2:d1));
            state[i]=stable<8?-1:filter[i]==0xff?1:filter[i]==0?0:-1;
        }
        return missed;
    }
};
}
