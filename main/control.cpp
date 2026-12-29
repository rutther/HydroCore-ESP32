#include "control.hpp"
#include "identity.hpp"
#include "supervision.hpp"
#include <math.h>
#include <string.h>
namespace hc {
static unsigned first_cycle_ms(const Config &cfg,const Plan &r,unsigned inhibit_ms) {
    if(!r.mask || !Order::valid(r)) return 0;
    const auto total=Schedule(cfg,r).total*1000u;
    if(r.trigger==Trigger::interval) return total+r.interval_s*1000u;
    if((r.trigger!=Trigger::all && r.trigger!=Trigger::any) || !r.count ||
       r.count>criteria || !r.reduction.valid()) return 0;
    unsigned filled=0,period[criteria]{};
    const auto samples=r.reduction.count();
    for(int j=0;j<r.count;j++) {
        const int k=source(cfg,r.when[j]);
        if(k<0 || !cfg.sensors[k].period_s) return 0;
        period[j]=cfg.sensors[k].period_s;
        auto end=(samples-1)*period[j];
        if(end>filled) filled=end;
    }
    // Recovery needs all sources, even for ANY. A trip needs at least one more sample
    // of its own source, then complete poll intervals through the sustain time.
    unsigned trigger=r.trigger==Trigger::all?0:UINT32_MAX;
    for(int j=0;j<r.count;j++) {
        const auto p=period[j];
        unsigned trip=samples*p;
        if(trip<filled) trip=filled;
        // A fresh trip can only follow rearming. Samples can accumulate
        // before that point but sustained evidence cannot.
        trip*=1000;
        if(trip<inhibit_ms) trip=inhibit_ms;
        unsigned time=trip+((r.sustain_s+p-1)/p)*p*1000u;
        if(r.trigger==Trigger::all?time>trigger:time<trigger) trigger=time;
    }
    return trigger+total;
}
unsigned first_cycle_seconds(const Config &cfg,const Plan &r) {
    return first_cycle_ms(cfg,r,0)/1000u;
}
References references(const Config &cfg,int port,int command) {
    References out{};
    for(int i=0;i<actions;i++) {
        auto target=cfg.commands[i].target;
        if(target && (command>=0 ? i==command : target==port+1)) out.commands|=1u<<i;
    }
    for(int i=0;i<plans;i++) if(cfg.rules[i].mask&out.commands)
        (cfg.rules[i].enabled?out.enabled:out.disabled)|=1u<<i;
    return out;
}
// A shared bus edit affects every active meter condition, even if the
// operator is currently editing a different address. Disarm separately.
unsigned source_locks(const Config &before,const Config &after) {
    unsigned mask=0;
    auto changed=[&](const Plan &r) {
        if(!r.enabled || !r.count) return false;
        if(before.baud!=after.baud || r.count>criteria) return true;
        for(int j=0;j<r.count;j++) {
            const auto &c=r.when[j];
            int prior=source(before,c);
            // A period change alters the lifetime of a valid reading and
            // the span of a count-based window. Storage cadence does not.
            if(prior<0 || source(after,c)!=prior ||
               before.sensors[prior].period_s!=after.sensors[prior].period_s) return true;
        }
        return false;
    };
    // Choosing an already commissioned source stays a normal plan edit.
    // Do not transfer a live plan to a newly added meter in the same write.
    for(int i=0;i<plans;i++)
        if(changed(before.rules[i]) || changed(after.rules[i]))
            mask|=1u<<i;
    return mask;
}
bool protected_edit(const Config &before,const Config &after) {
    if(source_locks(before,after)) return true;
    // Legacy configurations with a locked group must still permit disarming.
    for(int i=0;i<plans;i++) {
        auto &r=after.rules[i];
        if(!r.enabled || (before.rules[i].enabled && r.mask==before.rules[i].mask)) continue;
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
            auto target=after.commands[j].target;
            if(target && target<=channels && after.bindings[target-1].contact==Contact::nc) return true;
        }
    }
    // Require a committed disarm before reassigning a running plan's outputs.
    for(int i=0;i<actions;i++) {
        if(!references(before,-1,i).enabled) continue;
        auto &a=before.commands[i],&b=after.commands[i];
        if(a.target!=b.target || a.duty!=b.duty || a.seconds!=b.seconds || a.on_s!=b.on_s || a.off_s!=b.off_s) return true;
        auto &x=before.bindings[a.target-1],&y=after.bindings[a.target-1];
        if(x.guard!=y.guard || x.contact!=y.contact || x.load!=y.load || memcmp(x.name,y.name,sizeof(x.name))) return true;
    }
    return false;
}
int source(const Config &cfg,const Condition &c) {
    if(c.metric>=width || !lookup(c.protocol)) return -1;
    for(int i=0;i<slots;i++) {
        auto &s=cfg.sensors[i];
        if(s.protocol==c.protocol && s.address==c.address && (s.selected&(1<<c.metric))) return i;
    }
    return -1;
}
bool same_point(const Condition &a,const Condition &b) {
    return a.protocol==b.protocol && a.address==b.address && a.metric==b.metric;
}
ConditionConflict condition_conflict(const Plan &r) {
    if(r.count>criteria || (r.trigger!=Trigger::all && r.trigger!=Trigger::any)) return {};
    for(int i=0;i<r.count;++i) for(int j=i+1;j<r.count;++j) {
        auto &a=r.when[i],&b=r.when[j];
        if(!same_point(a,b) || a.op().low()==b.op().low()) continue;
        auto &low=a.op().low()?a:b;
        auto &high=a.op().low()?b:a;
        if(r.trigger==Trigger::all && (low.trip<high.trip ||
           (low.trip==high.trip && (low.op().strict() || high.op().strict())))) return {i+1,j+1,false};
        if(low.recover>high.recover) return {i+1,j+1,true};
    }
    return {};
}
float recovery_value(const Plan &r,int row) {
    auto &c=r.when[row];
    float v=c.recover;
    for(int j=0;j<r.count;j++) {
        auto &other=r.when[j];
        if(!same_point(c,other)) continue;
        if(other.op().low()?v<other.recover:v>other.recover) v=other.recover;
    }
    return v;
}
Error validate_control(const Config &cfg) {
    for(auto low:cfg.tank) if(low>LowLevel::closed) return Error::tank;
    for(int i=0;i<channels;i++) {
        auto &b=cfg.bindings[i];
        if(!valid_field(b.name,sizeof(b.name),6,false)) return Error::binding;
        const size_t bytes=strlen(b.name);
        for(size_t j=bytes+1;j<sizeof b.name;j++) if(b.name[j]) return Error::binding;
        if(bytes) {
            if(b.load==Load::unused || terminal_label(b.name) || b.name[0]==' ' || b.name[bytes-1]==' ') return Error::binding;
            for(int k=0;k<i;k++) if(same_label(cfg.bindings[k].name,b.name)) return Error::binding;
        }
        if(b.load==Load::unused) {
            if(b.guard!=Guard::unknown || b.contact!=Contact::unknown) return Error::binding;
            continue;
        }
        int di=guarded_tank(b.guard);
        if(di>=0 && cfg.tank[di]!=LowLevel::unused && stops_open(b.guard)!=(cfg.tank[di]==LowLevel::open)) return Error::tank;
        if(b.load>Load::other || b.guard==Guard::unknown || b.guard>Guard::d2_closed ||
           (i<4 ? b.contact!=Contact::no && b.contact!=Contact::nc : b.contact!=Contact::pwm))
            return Error::binding;
    }
    for(auto &a:cfg.commands) {
        if(!a.target && !a.seconds && !a.duty && !a.patterned()) continue;
        if(!a.target || a.target>channels || !a.seconds || a.seconds>(a.patterned()?43200:3600) ||
           !a.duty || a.duty>100 || (a.target<=4 && a.duty!=100)) return Error::command;
        if(cfg.bindings[a.target-1].load==Load::unused) return Error::reference;
        if(a.patterned() && (a.target>4 || cfg.bindings[a.target-1].contact!=Contact::no ||
            !a.on_s || !a.off_s || a.cycle()>3600 || a.seconds<=a.cycle())) return Error::command;
    }
    for(int k=0;k<plans;++k) {
        const auto &r=cfg.rules[k];
        if(!valid_field(r.name,sizeof r.name,6,false)) return Error::plan;
        const size_t bytes=strlen(r.name);
        for(size_t j=bytes+1;j<sizeof r.name;j++) if(r.name[j]) return Error::plan;
        if(bytes) {
            if(!r.mask || r.name[0]==' ' || r.name[bytes-1]==' ' || reserved_plan_label(r.name)) return Error::plan;
            for(int j=0;j<k;++j) if(same_label(cfg.rules[j].name,r.name)) return Error::plan;
        }
        if(!r.reduction.valid() || (r.reduction.code && r.trigger!=Trigger::all && r.trigger!=Trigger::any)) return Error::plan;
        if(!r.hours.valid() || (r.hours.days && (r.trigger==Trigger::daily || r.trigger==Trigger::unused))) return Error::plan;
        if(r.hours.days && r.interval_s>=r.hours.span*60u) return Error::plan;
        if(r.hourly>max_hourly || (r.hourly && (r.trigger==Trigger::daily || r.trigger==Trigger::unused))) return Error::plan;
        if(!Order::valid(r)) return Error::plan;
        if((r.trigger==Trigger::interval)!=(r.interval_s!=0) || r.interval_s>604800) return Error::plan;
        if(r.once_day && (r.trigger!=Trigger::daily || r.weekdays || !CalendarGuard::valid(r.appointment()))) return Error::plan;
        if(r.weekdays>=127 || (r.weekdays && r.trigger!=Trigger::daily)) return Error::plan;
        if(r.sustain_s>3600 || (r.sustain_s && r.trigger!=Trigger::all && r.trigger!=Trigger::any)) return Error::plan;
        if(r.trigger==Trigger::unused) {
            if(r.enabled || r.mask || r.count) return Error::plan;
            continue;
        }
        if(!r.mask || r.enabled>1 || r.trigger>Trigger::interval || r.minute>=1440 ||
           r.count>criteria || ((r.trigger==Trigger::daily || r.trigger==Trigger::interval)!=(r.count==0))) return Error::plan;
        unsigned used=0;
        for(int i=0;i<actions;i++) if(r.mask&(1u<<i)) {
            int target=cfg.commands[i].target;
            if(!target) return Error::reference;
            if((used&(1u<<target)) && !r.visits) return Error::conflict;
            used|=1u<<target;
        }
        if(r.visits) {
            const Order order(r);
            if(order.count<=__builtin_popcount(used)) return Error::plan;
            for(int n=1;n<order.count;n++) if(!r.before(n) &&
               cfg.commands[order.id[n-1]].target==cfg.commands[order.id[n]].target)
                return Error::conflict; // otherwise adjacent ON intervals would merge
        }
        if(r.hours.days && r.interval_s+r.sustain_s+Schedule(cfg,r).total>=unsigned(r.hours.span)*60) return Error::plan;
        for(int j=0;j<r.count;j++) {
            auto &c=r.when[j];
            if(source(cfg,c)<0) return Error::reference;
            if(!c.op().valid() || !isfinite(c.trip) || !isfinite(c.recover) ||
                (c.op().low()?c.recover<=c.trip:c.recover>=c.trip)) return Error::threshold;
        }
    }
    return Error::ok;
}
const char *describe(Decision d) {
    static const char *names[]={"已停用","等待读数恢复","待触发","模拟执行中","已完成","联锁阻止","读数无效",
        "通道冲突","冷却中","等待校时","已停止","配置错误","定时记录故障","定时已跳过","单次已到期","已达每小时上限","时段外","剩余时段不足","条件冲突","收集读数"};
    return unsigned(d)<sizeof(names)/sizeof(names[0])?names[unsigned(d)]:"未知";
}
unsigned required_contact(const Config &cfg,const Plan &r,int di) {
    unsigned bits=0;
    for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
        int target=cfg.commands[j].target;
        if(target<1 || target>channels) continue;
        auto g=cfg.bindings[target-1].guard;
        if(g<=Guard::none || int(g>=Guard::d2_open)!=di) continue;
        bits|=(g==Guard::d1_open || g==Guard::d2_open)?1u:2u;
    }
    return bits;
}
const char *conflicting_contact(const Config &cfg) {
    for(auto &r:cfg.rules) if(r.enabled) {
        if(required_contact(cfg,r,0)==3) return "同一计划要求 DI1 同时闭合与断开";
        if(required_contact(cfg,r,1)==3) return "同一计划要求 DI2 同时闭合与断开";
    }
    return nullptr;
}
Interlock check_guard(const Binding &b,const int8_t (&v)[2]) {
    if(b.load==Load::unused) return Interlock::unbound;
    if(b.contact==Contact::nc) return Interlock::nc;
    if(b.contact==Contact::unknown || b.guard==Guard::unknown || b.guard>Guard::d2_closed) return Interlock::not_set;
    if(b.guard==Guard::none) return Interlock::bypassed;
    int di=b.guard>=Guard::d2_open?1:0;
    int blocked=b.guard==Guard::d1_open || b.guard==Guard::d2_open ? 1:0;
    if(v[di]!=1 && v[di]!=0) return Interlock::unknown;
    return v[di]==blocked?Interlock::blocked:Interlock::pass;
}
static bool permitted(const Binding &b,const int8_t (&v)[2]) {
    auto value=check_guard(b,v);
    return value==Interlock::pass || value==Interlock::bypassed;
}
void Engine::reset() {
    // Reset in place. An Engine temporary can exhaust the P4 boot task stack.
    for(auto &h:history) h={};
    for(auto &p:progress) p={};
    for(auto &row:means_) for(auto &calc:row) calc.invalidate();
    result_={};previous=0;
    for(auto &t:last_window) t=0;
    for(auto &t:release) t=0;
    for(auto &slot:released_by) slot=0;
    for(auto &t:startup) t=0;
}
void Engine::on_boot(const Config &cfg,int64_t now) {
    reset();
    if(!valid_time(now)) {
        for(auto &t:startup) t=INT64_MAX;
        stop();return;
    }
    previous=now;
    for(int i=0;i<plans;i++) if(cfg.rules[i].mask) history[i].unknown_until=now+3600000;
    // Without a trusted shutdown time, assume the last action just ended.
    for(int k=0;k<channels;k++) if(auto wait=boot_guard(cfg,k)) startup[k]=now+1000LL*wait;
}
template<class T> static void clear_edges(T &p) {
    p.active=p.armed=false;p.interval_due=0;
    for(auto &e:p.evidence) e.tracking=false;
}
void Engine::retire(const Config &cfg,int index,int64_t now) {
    auto &r=cfg.rules[index];auto &p=progress[index];
    // A cut cannot hand a reserved port to another plan early. Credit only
    // the time already spent in the trailing wait, then start cooldown.
    int64_t hold=0;
    if(r.tail_s) {
        const auto deadline=p.started+1000LL*Schedule(cfg,r).total;
        if(deadline>now) hold=deadline-now;
        if(hold>1000LL*r.tail_s) hold=1000LL*r.tail_s;
    }
    p.tail_until=now+hold;
    p.allow_after=p.tail_until+1000LL*r.cooldown_s;
    if(r.trigger==Trigger::interval) p.interval_due=p.tail_until+1000LL*r.interval_s;
    for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
        int k=cfg.commands[j].target-1;
        if(k>=0 && k<channels && release[k]<p.allow_after) {
            release[k]=p.allow_after;
            released_by[k]=index+1;
        }
    }
    p.active=false;
}
void Engine::quiesce(const Config &old,int64_t now,bool stopped,const Config *next) {
    if(!valid_time(now)) {
        for(auto &t:startup) t=INT64_MAX;
        stop();return;
    }
    if(now<previous) now=previous;
    for(int i=0;i<plans;i++) {
        auto &p=progress[i];
        if(p.active) retire(old,i,now);
        if(next) {
            auto &a=old.rules[i],&b=next->rules[i];
            // Slot reuse must not transfer a previous port's cooldown.
            // Physical release[k] still covers every former target.
            auto ports=[](const Config &c,const Plan &r) {
                unsigned mask=0;
                for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
                    auto k=c.commands[j].target;
                    if(k && k<=channels) mask|=1u<<(k-1);
                }
                return mask;
            };
            if(!(ports(old,a)&ports(*next,b))) p.allow_after=p.tail_until=0;
            if(a.trigger!=b.trigger || a.minute!=b.minute || a.mask!=b.mask || a.once_day!=b.once_day ||
               a.weekdays!=b.weekdays || a.enabled!=b.enabled) {
                p.observed_minute=-1;p.skipped=p.finished=false;
            }
        }
        p.window_from=0;
        clear_edges(p);
    }
    // Slot identities may be reused by a new configuration. Timers stay intact.
    if(next) for(auto &slot:released_by) slot=0;
    result_={};
    result_.stopped=stopped;
    for(int i=0;i<plans;i++) if(progress[i].finished) result_.finished|=1u<<i;
    if(stopped) for(auto &d:result_.state) d=Decision::stopped;
}
ResumeTimer Engine::preview(const Config &cfg,int i,int64_t now,int64_t minute,unsigned within_ms) const {
    if(i<0 || i>=plans || !valid_time(now) || !result_.stopped) return {};
    const auto &r=cfg.rules[i];
    if(!r.enabled || r.hourly>max_hourly) return {};
    auto cap=history[i].limit_until(r.hourly);
    if(past_on_clock(r,i))
        return {0,ResumeTimer::closed_date};
    unsigned limit_s=cap>now?unsigned((cap-now+999)/1000):0;
    ResumeTimer t{limit_s,ResumeTimer::open};
    const bool interval=r.trigger==Trigger::interval;
    if(!interval && !r.hours.days) return t;
    int64_t from=cap>now?cap:now,release_at=progress[i].allow_after;
    for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
        int k=cfg.commands[j].target-1;
        if(k<0 || k>=channels) return {};
        if(startup[k]>from) from=startup[k];
        if(release[k]>release_at) release_at=release[k];
    }
    if(!valid_time(from)) return {0,ResumeTimer::clock};
    // Startup and rate limits precede the first interval. A cooldown
    // overlaps it. Another plan can retain the channel even longer.
    unsigned inhibit_ms=0;
    if(interval) {
        if(!r.interval_s || r.interval_s>604800) return {};
        from=interval_start(progress[i],from,r.interval_s);
        // If a different plan holds this port, the scheduler consumes
        // the first due edge and retries only at a later interval. A late
        // confirmation can change that phase, so do not promise a time.
        if(from<release_at) t.window=ResumeTimer::first_blocked;
    } else {
        if(from<progress[i].allow_after) from=progress[i].allow_after;
        inhibit_ms=uint32_t(from-now);
        from+=1000LL*r.sustain_s;
    }
    if(from<release_at) from=release_at;
    if(from-now>INT64_C(700000000)) return {0,ResumeTimer::clock};
    auto delay=uint32_t(from-now);
    if(interval) t.seconds=(delay+999)/1000;
    if(r.hours.days) {
        // Fit at millisecond precision. Ceil only the countdown for display.
        // A forward jump re-baselines on the first tick. A rollback stays inhibited.
        if(!CalendarGuard::valid(minute) || within_ms>=60000 || minute<last_window[i])
            t.window=ResumeTimer::clock;
        else if(!r.hours.contains(minute)) t.window=ResumeTimer::outside;
        else if(!r.hours.fits(minute,within_ms,Schedule(cfg,r).total,delay)) t.window=ResumeTimer::too_short;
        else if(!interval && !r.hours.fits(minute,within_ms,0,first_cycle_ms(cfg,r,inhibit_ms))) t.window=ResumeTimer::cadence;
    }
    return t;
}
void Engine::stop() {
    result_={};result_.stopped=true;
    for(auto &d:result_.state) d=Decision::stopped;
    for(auto &p:progress) p={};
}
const Result &Engine::evaluate(const Config &cfg,const Sample (&samples)[slots],const int8_t (&levels)[2],
                               int64_t now,int64_t minute,uint8_t verify,CalendarStep calendar,unsigned within_ms,const PollHistory *polls) {
    if(now<previous || !valid_time(now) || validate(cfg)!=Error::ok) {
        if(valid_time(now) && validate(cfg)==Error::ok) quiesce(cfg,previous,true);
        else {
            for(auto &t:startup) t=INT64_MAX;
            stop();
        }
        for(auto &d:result_.state) d=Decision::configuration;
    }
    if(result_.stopped) return result_;
    previous=now;
    result_={};
    result_.verify=verify;
    bool candidates[plans]{};
    uint8_t appointments=0;
    uint8_t matched[plans]{};
    unsigned used=0;
    for(int i=0;i<plans;i++) {
        auto &r=cfg.rules[i];
        auto &p=progress[i];
        auto &d=result_.state[i];
        if(!r.enabled) {clear_edges(p);p.observed_minute=-1;p.skipped=p.finished=false;continue;}
        if(condition_conflict(r).first) {
            if(p.active) retire(cfg,i,now);
            clear_edges(p);d=Decision::contradiction;continue;
        }
        if(r.hours.days) {
            // Never resume the tail of yesterday's group or accrue evidence while out of hours.
            auto &last=last_window[i];
            const bool trusted=CalendarGuard::valid(minute) && minute>=last && within_ms<60000;
            const bool jumped=trusted && last && minute>last+1;
            // Adjacent 24-hour shifts have no outside tick between them.
            const bool next_shift=trusted && p.window_from && minute>last && minute%1440==r.hours.start;
            if(trusted) last=minute;
            if(!trusted || jumped || !r.hours.contains(minute)) {
                if(p.active) retire(cfg,i,now);
                clear_edges(p);
                p.window_from=0;
                d=!trusted || jumped?Decision::clock:Decision::outside;
                continue;
            }
            if(next_shift) {
                const bool cut=p.active;
                if(cut) retire(cfg,i,now);
                clear_edges(p);
                p.window_from=now+1;
                if(cut) {
                    d=now-p.started>=1000LL*Schedule(cfg,r).total?Decision::complete:Decision::outside;
                    continue;
                }
            }
            if(!p.window_from) p.window_from=now+1;
        } else p.window_from=0;
        bool safe=true;
        int64_t wait=0;
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
            int k=cfg.commands[j].target-1;
            safe &= permitted(cfg.bindings[k],levels) && !held_for_tank(cfg.bindings[k].guard,verify);
            if(startup[k]-now>wait) wait=startup[k]-now;
        }
        if(r.trigger==Trigger::daily && minute>=0 && calendar!=CalendarStep::fault) {
            // Inhibit still observes the clock. A lost or backward clock must
            // neither erase a known outcome nor duplicate it on recovery.
            const bool due=minute%1440==r.minute && scheduled_day(r,minute);
            if(minute>p.observed_minute) {
                if(due && (p.observed_minute>=0 || r.once_day)) appointments|=1u<<i;
                p.skipped=p.finished=false;
                p.observed_minute=minute;
            }
            if(minute==p.observed_minute) {
                if(!due) p.skipped=false;
                if(p.skipped) result_.missed|=1u<<i;
                if(p.finished) result_.finished|=1u<<i;
            }
        }
        if(wait) {
            clear_edges(p);
            result_.boot_wait[i]=uint32_t((wait+999)/1000);
            d=safe?Decision::cooldown:Decision::interlock;
            continue;
        }
        // An active group was already charged. Never truncate it for using its last slot.
        auto limited=p.active?0:history[i].remaining(now,r.hourly);
        bool edge=false, valid=true, collecting=false;
        if(r.trigger==Trigger::interval) {
            if(safe && !p.active) {
                const auto gap=1000LL*r.interval_s;
                if(!p.interval_due) p.interval_due=interval_start(p,now,r.interval_s);
                if(p.interval_due<p.allow_after) p.interval_due=p.allow_after;
                if(now>=p.interval_due) {
                    edge=now-p.interval_due<=Contacts::limit_ms;
                    // An expired window or losing arbitration must never cause an immediate retry.
                    p.interval_due=now+gap;
                }
                if(!edge) result_.interval_left[i]=uint32_t((p.interval_due-now+999)/1000);
            }
        } else if(r.trigger==Trigger::daily) {
            // Startup inhibit observes time before it arms an edge.
            valid=minute>=0 && minute>=p.observed_minute && (!p.initialized || minute>=p.last_minute);
            if(valid && p.initialized && minute>p.last_minute) {
                bool due=minute%1440==r.minute && scheduled_day(r,minute);
                edge=due && minute==p.last_minute+1 && p.armed && calendar==CalendarStep::allow;
            }
            if(calendar==CalendarStep::fault) valid=false;
            if(valid && !edge && (appointments&(1u<<i))) p.skipped=true;
            if(valid && (!p.initialized || minute>p.last_minute)) p.last_minute=minute;
            if(!valid && p.initialized) p.armed=false;
            p.armed=valid;
            if(valid) p.initialized=true;
        } else {
            bool all=true,any=false,clear=true;
            result_.gathered[i]=uint8_t(r.reduction.count());
            int64_t begin=0,end=INT64_MAX,longest=0;
            for(int j=0;j<r.count;j++) {
                auto &c=r.when[j];
                int k=source(cfg,c);
                float v=samples[k].values[c.metric];
                if(freshness(samples[k],cfg.sensors[k],now)!=Status::valid || !isfinite(v)) {
                    valid=false;break;
                }
                auto &calc=means_[i][j];
                // After resuming or editing, the displayed latest sample may
                // precede the new decision epoch. Require a poll for it too.
                if(polls || r.reduction.code) {
                    int n=polls?polls->read(k,cfg.sensors[k],samples[k],c.metric,r.reduction,p.window_from?p.window_from-1:0,v,&calc,&c):-1;
                    if(n<0) {valid=false;break;}
                    if(n<result_.gathered[i]) result_.gathered[i]=uint8_t(n);
                    if(unsigned(n)<r.reduction.count()) {collecting=true;continue;}
                }
                // The latest valid value remains useful for display. It
                // cannot bridge a missed cycle for a fresh trigger or
                // keep a running group alive. A reduction already needs
                // its entire ring replenished after the interruption.
                if(!r.reduction.code && samples[k].skipped) {
                    result_.gathered[i]=0;collecting=true;continue;
                }
                result_.compared[i][j]=v;
                auto side=[&](float limit) {return int8_t((v>limit)-(v<limit));};
                int trip=result_.trip_side[i][j]=r.reduction.displayed()?calc.trip_side:side(c.trip);
                int recovery=result_.recovery_side[i][j]=r.reduction.displayed()?calc.recovery_side:side(c.recover);
                bool restored=c.op().low()?recovery>=0:recovery<=0;
                bool met=c.op().accepts(trip);
                bool qualified=met;
                if(r.sustain_s) {
                    auto &e=p.evidence[j];
                    e.observe(met && safe && p.armed,samples[k].ms,2000LL*cfg.sensors[k].period_s);
                    met=e.tracking;
                    qualified=met && e.last-e.first>=1000LL*r.sustain_s;
                    if(e.tracking) {
                        if(e.first>begin) begin=e.first;
                        if(e.last<end) end=e.last;
                        if(e.last-e.first>longest) longest=e.last-e.first;
                    }
                }
                clear &= restored && (!p.window_from || samples[k].ms>=p.window_from-1);
                if(qualified) matched[i]|=1u<<j;
                any |= met;
                all &= met;
            }
            if(!valid) result_.gathered[i]=0;
            if(!valid || collecting) {
                p.armed=false;
            } else {
                if(clear && safe && !p.active && now>=p.allow_after) p.armed=true;
                bool condition=r.trigger==Trigger::all?all:any;
                if(condition && r.sustain_s) {
                    // ALL needs the common interval. ANY needs one uninterrupted source.
                    // Repeated engine ticks cannot turn one old sample into sustained evidence.
                    int64_t observed=r.trigger==Trigger::all?(end>=begin?end-begin:0):longest;
                    int64_t need=1000LL*r.sustain_s-observed;
                    if(need>0) {
                        result_.qualifying[i]=uint16_t((need+999)/1000);
                        condition=false;
                    }
                }
                edge=condition && p.armed;
                if(condition) p.armed=false;
            }
        }
        if(!p.active && valid && r.once_day && minute>r.appointment()) {
            clear_edges(p);
            d=Decision::expired;
            continue;
        }
        if(!safe || !valid || collecting) {
            if(p.active) retire(cfg,i,now);
            clear_edges(p);
            // A still-valid pre-edit display value must not mask an outstanding cooldown.
            if(safe && valid && collecting && !r.reduction.code && now<p.allow_after) {
                d=Decision::cooldown;continue;
            }
            d=!safe?Decision::interlock:valid && collecting?Decision::collecting:r.trigger!=Trigger::daily?Decision::invalid:
                calendar==CalendarStep::fault?Decision::calendar:Decision::clock;
            continue;
        }
        if(p.active) {
            const Schedule steps(cfg,r);
            const bool running=now-p.started<1000LL*steps.total;
            const int64_t elapsed_ms=now-p.started;
            if(elapsed_ms<1000LL*r.lead_s) result_.before_left[i]=uint16_t(r.lead_s-elapsed_ms/1000);
            if(running && elapsed_ms>=1000LL*(steps.total-r.tail_s))
                result_.after_left[i]=uint16_t(steps.total-elapsed_ms/1000);
            for(int n=0;n<steps.count;++n) {
                int j=steps.id[n];
                auto &a=cfg.commands[j];
                const int64_t elapsed=now-p.started-1000LL*steps.offset[n];
                if(r.sequence && elapsed>=0 && elapsed<1000LL*a.seconds) result_.step[i]=uint8_t(n+1);
                auto duty=command_duty(a,elapsed);
                if(!duty) {
                    if(a.patterned() && elapsed>=0 && elapsed<1000LL*a.seconds)
                        result_.resting|=1u<<(a.target-1);
                    continue;
                }
                // The complete group retains ownership until its last deadline.
                result_.duty[a.target-1]=duty;
            }
            if(!running) {
                // An overnight group can finish during the next, missed occurrence.
                if(r.trigger==Trigger::daily && !p.skipped && minute%1440==r.minute &&
                   scheduled_day(r,minute) && !(appointments&(1u<<i))) {
                    p.finished=true;
                    result_.finished|=1u<<i;
                }
                retire(cfg,i,now);
                if(r.trigger==Trigger::interval)
                    result_.interval_left[i]=r.interval_s>r.cooldown_s?r.interval_s:r.cooldown_s;
            }
            else for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) used|=1u<<(cfg.commands[j].target-1);
            if(running) result_.started_ms[i]=p.started;
            d=running?Decision::running:Decision::complete;
            continue;
        }
        if(limited) {
            clear_edges(p);
            result_.limit_wait[i]=limited;
            result_.qualifying[i]=0;result_.interval_left[i]=0;
            d=Decision::limited;continue;
        }
        if(r.trigger==Trigger::daily && p.skipped && minute==p.observed_minute) {d=Decision::skipped;continue;}
        if(now<p.allow_after) {d=Decision::cooldown;continue;}
        // On the triggering tick interval_due already points to the next cycle.
        uint32_t wait_ms=r.interval_s && !edge && p.interval_due>now?uint32_t(p.interval_due-now):0;
        if(r.hours.days && !r.hours.fits(minute,within_ms,Schedule(cfg,r).total,wait_ms)) {
            clear_edges(p);result_.interval_left[i]=result_.qualifying[i]=0;
            d=Decision::too_late;continue;
        }
        candidates[i]=edge;
        d=p.armed?Decision::ready:Decision::waiting;
    }
    // Existing owners win, then the lowest numbered rule. No partial acquisition or delayed retry.
    for(int i=0;i<plans;i++) if(candidates[i]) {
        const auto &r=cfg.rules[i];
        unsigned mask=0;
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j))
            mask|=1u<<(cfg.commands[j].target-1);
        if(used&mask) {result_.state[i]=Decision::occupied;continue;}
        bool cooling=false;
        for(int j=0;j<channels;j++) if((mask&(1u<<j)) && release[j]>now) cooling=true;
        if(cooling) {result_.state[i]=Decision::cooldown;continue;}
        used|=mask;
        result_.qualified[i]=matched[i];
        appointments&=~(1u<<i); // Only a fresh start consumes this occurrence.
        history[i].charge(now);
        progress[i].started=now;progress[i].active=true;
        result_.state[i]=Decision::running;
        result_.started_ms[i]=now;
        const Order list(r);
        if(r.lead_s) {result_.before_left[i]=r.lead_s;continue;}
        if(r.sequence) result_.step[i]=1;
        for(int n=0;n<(r.sequence?1:list.count);++n) {
            const auto &a=cfg.commands[list.id[n]];
            result_.duty[a.target-1]=command_duty(a,0);
        }
    }
    // Record a lost appointment only after interlocks and channel arbitration.
    // Keep the immediate cause on screen. Once it clears the same minute, do
    // not show "ready" for an edge that cannot be replayed.
    for(int i=0;i<plans;i++) if(appointments&(1u<<i)) {
        progress[i].skipped=true;
        result_.missed|=1u<<i;
        result_.missed_now|=1u<<i;
    }
    return result_;
}
}
