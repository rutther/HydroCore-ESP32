#pragma once
#include "core.hpp"
namespace hc {
// A switch reports a contact only. Do not infer level, wiring continuity or pump feedback.
enum class TankState:uint8_t {unused,unstable,alarm,settling,verify,normal};
struct Tank {
    LowLevel policy=LowLevel::unused;
    int last=-1;
    int64_t normal_since=-1;
    uint32_t revision=0;
    bool needs_check=true;
    static constexpr int stable_ms=2000;
    void configure(LowLevel mode) {
        if(policy==mode) return;
        policy=mode;last=-1;normal_since=-1;needs_check=true;++revision;
    }
    void observe(int v,int64_t now) {
        if(v!=0 && v!=1) v=-1;
        if(v!=last) {last=v;++revision;}
        if(policy==LowLevel::unused || v<0) {normal_since=-1;return;}
        if(v==(policy==LowLevel::open)) {needs_check=true;normal_since=-1;return;}
        if(normal_since<0 || now<normal_since) normal_since=now;
    }
    TankState state(int64_t now) const {
        if(policy==LowLevel::unused) return TankState::unused;
        if(last<0) return TankState::unstable;
        if(last==(policy==LowLevel::open)) return TankState::alarm;
        if(!needs_check) return TankState::normal;
        return normal_since<0 || now<normal_since || now-normal_since<stable_ms?TankState::settling:TankState::verify;
    }
    bool confirm(uint32_t shown,int64_t now) {
        if(revision!=shown || state(now)!=TankState::verify) return false;
        needs_check=false;++revision;return true;
    }
    bool pending() const {return policy!=LowLevel::unused && needs_check && normal_since>=0;}
};
inline const char *tank_text(TankState s) {
    switch(s) {
        case TankState::alarm:return "输入报警";
        case TankState::settling:return "等待稳定";
        case TankState::verify:return "待复核";
        case TankState::normal:return "未报警";
        case TankState::unstable:return "接点未稳定";
        default:return "未启用";
    }
}
using TankConfirm=bool(*)(int,uint32_t);
}
