#pragma once
#include "app.hpp"
namespace hc {
// Independent timed output preview. No GPIO, command queue or persistence access.
struct ManualPulse {
    int channel=-1;
    Binding reviewed{};
    unsigned seconds=10,duty=100;
    enum State { setup, review, running, stopped, elapsed, cut } state=setup;
    int64_t start=-1,last=0;
    const char *reason=nullptr;
    // A late observation is not evidence of the order of fault and timeout.
    bool ambiguous=false;
    int8_t final_input=-1;
    uint32_t changes=0,losses=0,revision=0;
    int input(const Display &d) const {
        return channel<0 || channel>=channels?-1:guarded_tank((state==setup?d.config.bindings[channel]:reviewed).guard);
    }
    static constexpr const char *reserved="通道保护中";
    unsigned protection(const Display &d) const {
        if(channel<0 || channel>=channels || d.now<0 || d.now>=d.protected_until[channel]) return 0;
        auto remain=(d.protected_until[channel]-d.now-1)/1000+1;
        return unsigned(remain>69135?69135:remain);
    }
    static const char *global_block(const Display &d,bool underway) {
        if(d.config_fault || d.pin_fault || d.pin_sample.current(d.now)!=0 ||
           d.hold.reason==Pause::pins ||
           d.save==SaveState::pending || d.firmware.blocking()) return "请检查配置或引脚状态";
        if(d.review_object || d.hold.reason==Pause::configuration) return "请先在自动计划核对并恢复调度";
        if(d.hold.reason==Pause::unreadable) return "停止状态未知，无法试动";
        if(d.hold.reason==Pause::gap) return "监控中断，无法试动";
        if(d.hold.reason==Pause::command) return "输出指令异常，无法试动";
        if(d.hold.write==PauseWrite::failed) return "停止或恢复未确认";
        if(d.decision.stopped || d.hold.reason!=Pause::active || d.hold.requested!=Pause::active)
            return underway?"收到全部停止请求":"全部模拟已停止";
        if(d.hold.write!=PauseWrite::idle) return "停止或恢复待确认";
        return nullptr;
    }
    const char *block(const Display &d) const {
        if(channel<0 || channel>=channels || seconds<1 || seconds>3600 || !duty || duty>100 ||
           (channel<4 && duty!=100)) return "请选择端子和时长";
        if(d.now<0 || ((state==running || state==review) && (d.now<last || revision!=d.config_revision)))
            return "时间或配置已改变";
        if(auto why=global_block(d,state==running || state==review)) return why;
        const auto &b=d.config.bindings[channel];
        auto g=check_guard(b,d.levels);
        if(g==Interlock::unbound) return "请先在执行器接入绑定此端子";
        if(g==Interlock::nc) return "常闭接线，禁止试动";
        if(g!=Interlock::pass && g!=Interlock::bypassed) return "输入联锁阻止";
        int i=input(d);
        if(i>=0 && d.config.tank[i]!=LowLevel::unused && d.tanks[i].state(d.now)!=TankState::normal)
            return "输入报警或待复核";
        if(d.decision.duty[channel] || (d.decision.resting&(1u<<channel))) return "端子由计划占用";
        for(auto &p:d.config.rules) if(p.enabled) for(int j=0;j<actions;j++)
            if((p.mask&(1<<j)) && d.config.commands[j].target==channel+1) return "请先停用关联的自动计划";
        if(protection(d)) return reserved;
        if(state==running || state==review) {
            if(i>=0 && d.changes[i]!=changes) return "输入已变化";
            if(i>=0 && d.input_losses[i]!=losses) return "输入曾不稳定";
        }
        return nullptr;
    }
    bool prepare(const Display &d) {
        if(state!=setup || block(d)) return false;
        int i=input(d);
        reviewed=d.config.bindings[channel];
        start=-1;ambiguous=false;reason=nullptr;final_input=-1;
        losses=i>=0?d.input_losses[i]:0;
        changes=i>=0?d.changes[i]:0;revision=d.config_revision;
        last=d.now;state=review;return true;
    }
    bool begin(const Display &d) {
        if(state!=review) return false;
        tick(d);
        if(state!=review) return false;
        start=last=d.now;state=running;return true;
    }
    void tick(const Display &d) {
        if(state!=running && state!=review) return;
        int i=input(d);
        final_input=i<0 || revision!=d.config_revision || d.now<last?-1:d.levels[i];
        if(auto why=block(d)) {
            ambiguous=state==running && d.now>=last && d.now-start>=1000LL*seconds;
            reason=why;if(d.now>=last) last=d.now;
            state=cut;return;
        }
        last=d.now;
        if(state==running && d.now-start>=1000LL*seconds) state=elapsed;
    }
    void stop() {if(state==running) state=stopped;}
    unsigned left() const {return state==running?seconds-unsigned((last-start)/1000):0;}
    unsigned duration_ms() const {
        if(start<0 || last<start) return 0;
        const auto end=1000LL*seconds;
        return unsigned(last-start>=end?end:last-start);
    }
    unsigned duration() const {return duration_ms()/1000;}
    unsigned output() const {return state==running?duty:0;}
};

// Volatile UI simulation history. Never enqueue these entries as hardware events.
struct TrialBook {
    struct Receipt {
        int64_t began;
        Binding binding;
        int channel;
        unsigned seconds,duty,ms;
        ManualPulse::State result;
        const char *cause;
        int8_t final_input;
        bool ambiguous;
        uint8_t plan=0,action=0,steps=0,step=0;
        char title[19]{};
    };
    static constexpr int capacity=16;
    Receipt entries[capacity]{};
    int head=0,used=0;
    uint32_t total=0;
    bool pending=false;
    void started(const ManualPulse &m) {pending=m.state==ManualPulse::running;}
    bool finish(const ManualPulse &m) {
        if(!pending || m.start<0 || (m.state!=ManualPulse::stopped &&
           m.state!=ManualPulse::elapsed && m.state!=ManualPulse::cut)) return false;
        append({m.start,m.reviewed,m.channel,m.seconds,m.duty,m.duration_ms(),m.state,
                m.state==ManualPulse::cut?m.reason:nullptr,m.final_input,m.ambiguous});
        pending=false;return true;
    }
    void append(const Receipt &record) {
        entries[head]=record;
        head=(head+1)%capacity;
        if(used<capacity) ++used;
        ++total;
    }
    const Receipt &at(int newest) const {return entries[(head+capacity-1-newest)%capacity];}
};
static_assert(sizeof(TrialBook)<=1792);
}
