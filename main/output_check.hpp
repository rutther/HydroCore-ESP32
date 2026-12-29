#pragma once
#include "control.hpp"
#include "supervision.hpp"
#include <math.h>

namespace hc {
// No peripheral driver. This verifier must never write a pin or accept a request from the UI.
struct LogicalFrame {
    uint8_t relay_n[4]={1,1,1,1};
    uint8_t pwm[2]{};
    bool empty() const {
        return relay_n[0] && relay_n[1] && relay_n[2] && relay_n[3] && !pwm[0] && !pwm[1];
    }
};
class OutputCheck {
    struct Branch {
        int64_t start,until,valid_through;
        uint8_t owner,action,duty;
        Binding bound;
        uint16_t on_s,off_s;
        // A projected frame may expire independently, but it cannot start a new pulse.
        bool on(int64_t checked,int64_t now) const {
            if(!owner || checked<start || now>=until || now>valid_through) return false;
            if(!on_s) return true;
            const int64_t period=1000LL*(on_s+off_s);
            return (now-start)/period==(checked-start)/period && (now-start)%period<1000LL*on_s;
        }
    };
    MeanCalculation means_[plans][criteria]{};
    Branch accepted[channels]{};
    // A running plan reserves every step, including future visits to a
    // previously used terminal. Compare actual fields rather than a hash.
    struct Visit {
        uint16_t seconds,on,off,wait;
        uint8_t command,target,duty;
        bool same(const Visit &b) const {
            return seconds==b.seconds && on==b.on && off==b.off && wait==b.wait &&
                   command==b.command && target==b.target && duty==b.duty;
        }
    };
    struct Program {
        int64_t start;
        Visit visit[channels];
        uint8_t count;
        bool ordered;
        uint16_t lead,tail,cooldown;
        int64_t finish;
    };
    Program reserved[plans]{};
    // Preserve a retired owner's channel deadline even across idle frames.
    int64_t blocked[channels]{};
    void release(int k,int64_t now) {
        const auto &program=reserved[accepted[k].owner-1];
        int64_t at=program.finish;
        if(at<now) at=now;
        if(at-now>1000LL*program.tail) at=now+1000LL*program.tail;
        blocked[k]=at+1000LL*program.cooldown;
    }
    int64_t observed=-1,previous_minute=-1;
    uint8_t running=0;
    bool refused=false;
    bool reject() {refused=true;return false;}
public:
    void clear(int64_t now=-1) {
        for(int k=0;k<channels;k++) {
            if(now<0) blocked[k]=0;
            else if(accepted[k].owner) release(k,now);
        }
        // Avoid a full temporary on the independent interlock task stack.
        for(auto &row:means_) for(auto &calc:row) calc.invalidate();
        for(auto &a:accepted) a={};
        observed=previous_minute=-1;running=0;refused=false;
    }
    LogicalFrame at(int64_t now) const {
        LogicalFrame out;
        if(refused || observed<0 || now<observed || now-observed>Contacts::limit_ms) return out;
        for(int k=0;k<channels;k++) {
            auto &a=accepted[k];
            if(!a.on(observed,now)) continue;
            if(k<4) out.relay_n[k]=0;
            else out.pwm[k-4]=a.duty;
        }
        return out;
    }
    bool observe(const Config &c,const Result &r,const Sample (&values)[slots],
                 const int8_t (&di)[2],int64_t now,int64_t utc_minute,bool realtime=true,
                 uint8_t verify=0,CalendarStep ticket=CalendarStep::closed,unsigned within_ms=0,const PollHistory *polls=nullptr) {
        if(verify!=r.verify || refused || now<0 || now<observed || now>INT64_MAX-604800000) return reject();
        Branch next[channels]{};
        uint8_t groups=0;
        for(int i=0;i<plans;i++) {
            if(r.state[i]!=Decision::running) {
                if(r.started_ms[i]) return reject();
                continue;
            }
            auto &rule=c.rules[i];
            if(r.stopped || !rule.enabled || !rule.mask || r.boot_wait[i]) return reject();
            if(!groups && validate(c)!=Error::ok) return reject();
            if(condition_conflict(rule).first) return reject();
            bool continuing=running&(1u<<i);
            int64_t start=r.started_ms[i];
            if(start<0 || start>now || (!continuing && start!=now)) return reject();
            if(realtime && continuing && now-observed>Contacts::limit_ms) return reject();
            int64_t through=INT64_MAX;
            if(rule.hours.days) {
                if(!CalendarGuard::valid(utc_minute) || !rule.hours.contains(utc_minute) || within_ms>=60000)
                    return reject();
                if(continuing && (!CalendarGuard::valid(previous_minute) || previous_minute>utc_minute ||
                   (previous_minute-rule.hours.start)/1440!=(utc_minute-rule.hours.start)/1440))
                    return reject();
            }
            if(rule.trigger==Trigger::daily) {
                if(!CalendarGuard::valid(utc_minute)) return reject();
                if(!continuing && (ticket!=CalendarStep::allow || utc_minute%1440!=rule.minute ||
                                  !scheduled_day(rule,utc_minute))) return reject();
            }
            auto evidence=r.qualified[i];
            if(!continuing && rule.count && (!evidence || (evidence>>rule.count) ||
               (rule.trigger==Trigger::all && evidence!=(1u<<rule.count)-1))) return reject();
            for(int j=0;j<rule.count;j++) {
                auto &condition=rule.when[j];
                int s=source(c,condition);
                if(s<0 || values[s].skipped || freshness(values[s],c.sensors[s],now)!=Status::valid ||
                    !isfinite(values[s].values[condition.metric])) return reject();
                float value=values[s].values[condition.metric];
                auto &calc=means_[i][j];
                if(!continuing) calc.invalidate();
                if((polls || rule.reduction.code) && (!polls ||
                   polls->read(s,c.sensors[s],values[s],condition.metric,rule.reduction,0,value,&calc,&condition)!=int(rule.reduction.count()) ||
                   value!=r.compared[i][j])) return reject();
                if(!continuing && (evidence&(1u<<j))) {
                    if(rule.reduction.displayed()) {
                        int side=calc.trip_side;
                        if(side!=r.trip_side[i][j] || !condition.op().accepts(side)) return reject();
                    } else if(!condition.op().matches(value,condition.trip)) return reject();
                }
                int64_t life=2000LL*c.sensors[s].period_s;
                if(values[s].ms<0 || values[s].ms>INT64_MAX-life) return reject();
                int64_t last=values[s].ms+life;
                if(last<through) through=last;
            }
            const Schedule steps(c,rule);
            if(!continuing && !rule.hours.fits(utc_minute,within_ms,steps.total)) return reject();
            auto &program=reserved[i];
            if(continuing && (program.start!=start || program.count!=steps.count ||
                              program.lead!=rule.lead_s || program.tail!=rule.tail_s || program.cooldown!=rule.cooldown_s ||
                              program.ordered!=bool(rule.sequence))) return reject();
            program.start=start;program.count=uint8_t(steps.count);program.ordered=bool(rule.sequence);
            program.lead=rule.lead_s;program.tail=rule.tail_s;program.cooldown=rule.cooldown_s;
            const int64_t first=start+1000LL*rule.lead_s;
            int64_t cursor=first,end=first;
            int occurrence=0;
            for(int n=0;n<steps.count;n++) {
                int j=steps.id[n];
                auto &a=c.commands[j];
                int k=a.target-1;
                if(k<0 || k>=channels || (next[k].owner && next[k].owner!=i+1)) return reject();
                auto &binding=c.bindings[k];
                if(held_for_tank(binding.guard,verify)) return reject();
                auto limit=check_guard(binding,di);
                if(limit!=Interlock::pass && limit!=Interlock::bypassed) return reject();
                auto &branch=next[k];
                Visit v{a.seconds,a.on_s,a.off_s,uint16_t(rule.before(n)),uint8_t(j),a.target,a.duty};
                if(continuing && !program.visit[n].same(v)) return reject();
                program.visit[n]=v;
                const int64_t begin=rule.sequence?cursor+1000LL*v.wait:first;
                cursor=begin+1000LL*a.seconds;
                if(rule.sequence && begin<=now && now<cursor) occurrence=n+1;
                if(!branch.owner || begin<=now)
                    branch={begin,cursor,through,uint8_t(i+1),uint8_t(j+1),a.duty,binding,a.on_s,a.off_s};
                if(cursor>end) end=cursor;
            }
            const int64_t finish=end+1000LL*rule.tail_s;
            if(now>=finish) return reject();
            program.finish=finish;
            if(r.before_left[i]!=(now<first?(first-now+999)/1000:0) ||
               r.after_left[i]!=(now>=end?(finish-now+999)/1000:0)) return reject();
            if(((rule.visits || rule.bordered()) && r.step[i]!=occurrence)) return reject();
            groups|=1u<<i;
        }
        uint8_t resting=0;
        for(int k=0;k<channels;k++) {
            auto &a=accepted[k],&b=next[k];
            if(a.owner && (groups&(1u<<(a.owner-1))) &&
               (a.owner!=b.owner || a.bound.contact!=b.bound.contact ||
                a.bound.load!=b.bound.load || a.bound.guard!=b.bound.guard)) return reject();
            if(a.owner && !(groups&(1u<<(a.owner-1)))) release(k,now);
            if(b.owner && blocked[k]>now) return reject();
            const bool on=b.on(now,now);
            if(r.duty[k]!=(on?b.duty:0)) return reject();
            // A zero output before a scheduled step or after its end is not a pulse rest.
            if(b.owner && b.on_s && now>=b.start && now<b.until && !on) resting|=1u<<k;
        }
        if(r.resting!=resting) return reject();
        for(int k=0;k<channels;k++) accepted[k]=next[k];
        running=groups;observed=now;previous_minute=utc_minute;return true;
    }
};
}
