#pragma once
#include "manual.hpp"
#include "order.hpp"

namespace hc {
// Read-only simulation of a saved action or of a plan's output sequence.
// It cannot call the scheduler, acknowledge alarms, or submit an output.
struct SavedTrial {
    enum State {idle,review,running,elapsed,stopped,cut} state=idle;
    struct Step {
        Command cmd{};
        Binding binding{};
        unsigned offset=0;
        int index=-1;
        unsigned end() const {return offset+cmd.seconds;}
        unsigned active_ms(unsigned ms) const {
            if(ms<=offset*1000u) return 0;
            unsigned time=ms-offset*1000u;
            if(time>1000u*cmd.seconds) time=1000u*cmd.seconds;
            if(!cmd.patterned()) return time;
            unsigned cycle=cmd.cycle()*1000u,on=cmd.on_s*1000u,tail=time%cycle;
            return time/cycle*on+(tail>on?on:tail);
        }
    } steps[channels]{};
    struct Frame {
        uint8_t duty[channels]{};
        uint8_t working=0,resting=0,done=0;
    };
    int count=0,source=-1,failed_port=-1;
    unsigned total=0;
    bool group=false,serial=false,ambiguous=false;
    uint32_t revision=0,changes[2]{},losses[2]{};
    int64_t start=-1,last=0;
    const char *reason=nullptr;
    char title[19]{};
    unsigned seen=0;
    bool load(const Display &d,bool plan,int index) {
        if(state==running) return false;
        *this={};
        if(index<0 || index>=(plan?plans:actions) || !Engine::valid_time(d.now) ||
            validate_control(d.config)!=Error::ok) return false;
        Plan r{};
        if(plan) r=d.config.rules[index];
        else if(d.config.commands[index].target) r.mask=uint8_t(1u<<index);
        if(!r.mask) return false;
        Schedule order(d.config,r);
        if(!order.count || order.count>channels || !order.total) return false;
        for(int j=0;j<order.count;++j) {
            const int id=order.id[j];
            const auto &cmd=d.config.commands[id];
            steps[j]={cmd,d.config.bindings[cmd.target-1],order.offset[j],id};
        }
        source=index;group=plan;serial=r.sequence!=0;
        for(unsigned i=0;i<sizeof title;i++) title[i]=r.name[i];
        count=order.count;total=order.total;
        revision=d.config_revision;last=d.now;
        for(int i=0;i<2;i++) {changes[i]=d.changes[i];losses[i]=d.input_losses[i];}
        state=review;
        return true;
    }
    void viewed(int step) {
        if(state==review && step>=0 && step<count) seen|=1u<<step;
    }
    bool reviewed() const {return count && seen==((1u<<count)-1);}
    const char *blocked(const Display &d,int &port) const {
        port=-1;
        if(!count || !Engine::valid_time(d.now) || d.now<last || revision!=d.config_revision)
            return "时间或配置已改变";
        if(auto why=ManualPulse::global_block(d,true)) return why;
        for(int j=0;j<count;++j) {
            const auto &s=steps[j];
            // Reuse manual trial admission for every participant, including
            // later steps and already finished branches of a parallel plan.
            ManualPulse gate;
            gate.channel=s.cmd.target-1;gate.duty=s.cmd.duty;
            gate.reviewed=s.binding;gate.revision=revision;gate.last=last;
            gate.state=ManualPulse::review;
            int di=guarded_tank(s.binding.guard);
            if(di>=0) {gate.changes=changes[di];gate.losses=losses[di];}
            if(auto why=gate.block(d)) {port=gate.channel;return why;}
        }
        return nullptr;
    }
    bool begin(const Display &d) {
        if(state!=review || !reviewed()) return false;
        if(auto why=blocked(d,failed_port)) {state=cut;reason=why;return false;}
        reason=nullptr;start=last=d.now;state=running;return true;
    }
    void tick(const Display &d,bool stop=false) {
        if(state!=running && state!=review) return;
        reason=blocked(d,failed_port);
        if(state==review) {
            if(reason) state=cut;
            else last=d.now;
            return;
        }
        if(d.now>=last && Engine::valid_time(d.now)) last=d.now;
        bool over=last-start>=1000LL*total;
        ambiguous=over && reason;
        if(reason) state=cut;
        else if(over) state=elapsed;
        else if(stop) state=stopped;
    }
    unsigned duration_ms() const {
        if(start<0 || last<start) return 0;
        return last-start>=1000LL*total?total*1000u:unsigned(last-start);
    }
    // Active step at the observation, never guess a step from the port
    // during a wait, on a stale clock, or for a fault on a different port.
    int interrupted_step() const {
        if(ambiguous || start<0 || (state==cut && failed_port<0) || (state!=cut && state!=stopped) || (!serial && failed_port<0)) return -1;
        unsigned ms=duration_ms();
        for(int i=0;i<count;i++) {
            const auto &s=steps[i];
            if(ms>=s.offset*1000u && ms<s.end()*1000u &&
                (failed_port<0 || s.cmd.target==failed_port+1)) return i;
        }
        return -1;
    }
    Frame frame() const {
        Frame f{};
        if(start<0 || ambiguous) return f;
        unsigned ms=duration_ms();
        for(int i=0;i<count;++i) {
            const auto &s=steps[i];
            if(ms>=1000u*s.end()) {f.done|=1u<<i;continue;}
            if(state!=running || ms<1000u*s.offset) continue;
            auto value=command_duty(s.cmd,ms-1000u*s.offset);
            if(value) {
                f.duty[s.cmd.target-1]=value;
                f.working|=1u<<i;
            } else f.resting|=1u<<i;
        }
        return f;
    }
};
static_assert(sizeof(SavedTrial)<=512);
}
