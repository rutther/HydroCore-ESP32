#pragma once
#include "control.hpp"
#include <string.h>
#include <math.h>

namespace hc {
// Two opposite trip points share one instrument value and one recovery interval.
inline bool alarm_band(const Plan &p) {
    return p.count==2 && p.trigger==Trigger::any && same_point(p.when[0],p.when[1]) &&
           p.when[0].op().low()!=p.when[1].op().low() && !condition_conflict(p).first;
}
// Strict inequalities need a visibly different test reading, not equality.
inline float trial_beyond(const Condition &c) {
    const float step=fabsf(c.trip-c.recover)*0.1f;
    float v=c.trip+(c.op().low()?-step:step);
    return isfinite(v) && v!=c.trip?v:nextafterf(c.trip,c.op().low()?-INFINITY:INFINITY);
}
inline float trial_trip(const Condition &c) {return c.op().strict()?trial_beyond(c):c.trip;}
struct Rehearsal {
    PollHistory history{};
    bool open=false,failed=false;
    int index;
    enum class Appointment : uint8_t { upcoming, running, interrupted, skipped, completed };
    Appointment appointment=Appointment::upcoming;
    bool overlapping=false;
    uint8_t blocked_inputs=0;
    int8_t blocked_levels[2]{};
    int fired=-1;
    float at_trigger=0;
    int trigger_side=0;
    int64_t time,minute;
    Engine engine;
    Config isolated;
    Sample samples[slots];
    int8_t di[2];
    float input[slots][width];
    int64_t due[slots];
    int64_t next_poll() const {
        int64_t soon=INT64_MAX;
        auto &r=isolated.rules[index];
        for(int j=0;j<r.count;j++) {
            auto at=due[source(isolated,r.when[j])];
            if(at<soon) soon=at;
        }
        return soon;
    }
    float &target(const Condition &c) {
        int k=source(isolated,c);
        return isolated.rules[index].reduction.code?input[k][c.metric]:samples[k].values[c.metric];
    }
    void begin(const Config &cfg,int i,bool last_second=false) {
        appointment=Appointment::upcoming;blocked_inputs=0;overlapping=false;
        fired=-1;history.clear();engine.reset();failed=false;time=0;
        for(auto &s:samples) s={};
        for(auto &row:input) for(auto &field:row) field=0;
        for(auto &t:due) t=0;
        open=true;index=i;
        isolated=cfg;
        for(int k=0;k<plans;k++) isolated.rules[k].enabled=k==i;
        auto &r=isolated.rules[i];
        minute=r.once_day?r.appointment()-1:1440+r.minute-1;
        if(r.trigger==Trigger::daily) {
            for(int day=0;day<7 && !scheduled_day(r,minute+1);++day) minute+=1440;
        }
        if(r.hours.days) {
            minute=28401120+1440LL*__builtin_ctz(r.hours.days)+r.hours.start; // Monday 2024-01-01
            if(last_second) {minute+=r.hours.span-1;time=59000;}
        }
        di[0]=di[1]=-1;
        for(int j=0;j<r.count;j++) {
            auto &c=r.when[j];
            due[source(isolated,c)]=time;
            target(c)=alarm_band(r)?r.when[r.when[0].op().low()?0:1].recover:recovery_value(r,j);
        }
        step(0);
    }
    // Fast-forward only while a new edge is impossible. All other periods are evaluated
    // at each instrument deadline. Never jump across an hour-window boundary.
    int64_t skip_until(int64_t until) const {
        if(failed || until-time<=1000) return time;
        const auto &r=isolated.rules[index];
        const auto &out=engine.result();
        int64_t fence=time;
        switch(out.state[index]) {
        case Decision::running:
            fence=out.started_ms[index]+1000LL*Schedule(isolated,r).total;
            break;
        case Decision::limited:
            fence=time+1000LL*(int(out.limit_wait[index])-1);break;
        case Decision::cooldown:
            fence=time+1000LL*(engine.cooldown(index,time)-1);break;
        default: return time;
        }
        // A remaining time in the UI rounds up. Resume normal sampling before it expires.
        if(fence<=time) return time;
        if(fence>=until) fence=until;
        const int64_t boundary=time+60000-time%60000;
        if(r.hours.days && fence>=boundary) return boundary;
        if(fence==until) return until;
        // Do not invent a decision tick in the gap between two polls.
        int64_t at=time;
        for(int j=0;j<r.count;++j) {
            const auto k=source(isolated,r.when[j]);
            const auto p=1000LL*isolated.sensors[k].period_s;
            if(due[k]>fence) continue;
            const auto candidate=due[k]+(fence-due[k])/p*p;
            if(candidate>at) at=candidate;
        }
        return at;
    }
    void step(int64_t delta) {
        if(delta<0 || delta>INT64_MAX-time-604800000LL) return;
        auto &r=isolated.rules[index];
        if(r.reduction.code) {
            // Poll virtual instruments on their own clocks. A press only changes the input.
            auto until=time+delta;
            auto was=engine.result().state[index];
            do {
                auto at=skip_until(until);
                if(at<=time) {
                    at=next_poll();
                    if(at>until) at=until;
                    if(r.hours.days && at-time>60000-time%60000) at=time+60000-time%60000;
                }
                tick(at-time);
                auto state=engine.result().state[index];
                if(state==Decision::outside || (was!=Decision::running && state==Decision::running)) return;
            } while(time<until);
            return;
        }
        if(r.trigger==Trigger::daily) {
            // A jump must retire a group on its real deadline and visit any
            // appointments crossed by a long sequence or its cooldown.
            const auto until=time+delta;
            do {
                auto at=until;
                const auto &v=engine.result();
                if(v.state[index]==Decision::running) {
                    auto end=v.started_ms[index]+1000LL*Schedule(isolated,r).total;
                    if(end>time && end<at) at=end;
                }
                auto due=next_due_minute(r,minute+time/60000);
                if(due>=0 && due<=minute+at/60000) {
                    const auto boundary=(due-minute)*60000;
                    at=time<boundary-60000?boundary-60000:boundary;
                }
                bool was_running=v.state[index]==Decision::running;
                tick(at-time);
                if(!was_running && engine.result().state[index]==Decision::running) return;
            } while(time<until);
            return;
        }
        // Keep UTC continuous on fast forward. Stop on the first closed minute.
        while(r.hours.days && delta>60000-time%60000) {
            int64_t to_boundary=60000-time%60000;
            tick(to_boundary);delta-=to_boundary;
            if(engine.result().state[index]==Decision::outside) return;
        }
        tick(delta);
    }
    void tick(int64_t delta) {
        time+=delta;
        auto &r=isolated.rules[index];
        if(!r.reduction.code) {
            for(auto &s:samples) {s.ms=time;s.status=failed?Status::timeout:Status::valid;}
        } else for(int j=0;j<r.count;j++) {
            int k=source(isolated,r.when[j]);
            if(time<due[k]) continue;
            auto &s=samples[k];
            auto &sensor=isolated.sensors[k];
            const auto period=1000LL*sensor.period_s;
            auto n=(time-due[k])/period+1;
            // Inputs cannot change during a single press. Keep the last ten scheduled
            // samples on this instrument's own phase, even between two tick times.
            if(n>PollHistory::depth) due[k]+=(n-PollHistory::depth)*period;
            s.status=failed?Status::timeout:Status::valid;
            memcpy(s.values,input[k],sizeof s.values);
            do {
                s.ms=due[k];history.record(k,sensor,s);due[k]+=period;
            } while(due[k]<=time);
        }
        bool active=engine.result().state[index]==Decision::running;
        // Instant rehearsal injects a fresh manual observation even at delta=0.
        const auto &res=engine.evaluate(isolated,samples,di,time,r.trigger==Trigger::daily || r.hours.days?minute+time/60000:-1,0,CalendarStep::allow,unsigned(time%60000),r.reduction.code?&history:nullptr);
        if(r.trigger==Trigger::daily) {
            auto state=res.state[index];
            if(res.missed_now&(1u<<index)) overlapping=active;
            if(!active && state==Decision::running) overlapping=false;
            if(active || (res.missed_now&(1u<<index))) {
                blocked_inputs=0;
                if(state==Decision::interlock) for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
                    auto &binding=isolated.bindings[isolated.commands[j].target-1];
                    auto cause=check_guard(binding,di);
                    if(cause!=Interlock::blocked && cause!=Interlock::unknown) continue;
                    int channel=binding.guard>=Guard::d2_open;
                    blocked_inputs|=1u<<channel;
                    blocked_levels[channel]=di[channel];
                }
            }
            if(state==Decision::running) {appointment=Appointment::running;blocked_inputs=0;}
            else if(overlapping) appointment=Appointment::skipped;
            else if(state==Decision::complete) appointment=Appointment::completed;
            else if(active) appointment=Appointment::interrupted;
            else if(res.missed&(1u<<index)) appointment=Appointment::skipped;
        }
        if(!active && res.state[index]==Decision::running) {
            fired=-1;
            for(int j=0;j<r.count;j++) if(res.qualified[index]&(1u<<j)) {
                fired=j;trigger_side=res.trip_side[index][j];at_trigger=res.compared[index][j];break;
            }
        }
    }
};
}
