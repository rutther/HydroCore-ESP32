#pragma once
#include "app.hpp"
#include "catalog.hpp"
#include <stdio.h>
#include <math.h>

namespace hc {
template<class Emit> bool live_points_json(const Config &cfg,const Sample (&samples)[slots],int64_t now,char (&buf)[430],Emit emit) {
    bool first=true;
    for(int i=0;i<slots;i++) {
        auto &s=cfg.sensors[i];auto m=lookup(s.protocol);
        if(!m) continue;
        auto state=freshness(samples[i],s,now);
        for(int j=0;j<m->count;j++) if(s.selected&(1<<j)) {
            auto &f=m->field[j];
            char value[32]="null",reading[32]="null";
            if(state==Status::valid && isfinite(samples[i].values[j])) {
                snprintf(value,sizeof(value),"%.9g",double(samples[i].values[j]));
                snprintf(reading,sizeof reading,"%.9g",displayed::Term::from(samples[i].values[j]).number());
            }
            int len=snprintf(buf,sizeof(buf),"%s{\"address\":%u,\"protocol\":%u,\"metric\":\"%s\",\"title\":\"%s\",\"unit\":\"%s\",\"value\":%s,\"reading\":%s,\"state\":\"%s\",\"age_ms\":%lld}",
                first?"":",",s.address,unsigned(s.protocol),f.key,f.title,f.unit,value,reading,describe(state),
                state==Status::waiting || state==Status::suspended?-1LL:(long long)(now-samples[i].ms));
            if(len<0 || size_t(len)>=sizeof(buf) || !emit(buf)) return false;
            first=false;
        }
    }
    return true;
}
inline double plan_decimal(Reduction method,float v) {
    return method.displayed()?displayed::Term::from(v).number():double(v);
}
inline constexpr const char *decision_keys[]={"disabled","waiting","ready","running","complete","interlock","invalid","occupied","cooldown","clock","stopped","configuration","calendar_fault","time_skipped","expired","hourly_limit","outside_hours","window_short","condition_conflict","collecting"};
inline const char *contact_key(int level) {return level==0?"closed":level==1?"open":"unknown";}
inline const char *pause_key(Pause p) {
    switch(p) {
        case Pause::active:return "none";
        case Pause::manual:return "manual";
        case Pause::gap:return "gap";
        case Pause::pins:return "pins";
        case Pause::command:return "command";
        case Pause::configuration:return "config_review";
        default:return "unreadable";
    }
}
struct Recent {
    DecisionLog log;
    bool past;
    AuditState storage;
    unsigned damaged,unresolved;
    uint64_t lost;
    static bool scope(const char *query,bool &prior) {
        prior=!strcmp(query,"scope=past");
        return prior || !*query || !strcmp(query,"scope=current");
    }
    void capture(const Display &d,bool prior) {
        past=prior;
        log=prior?d.past.history:d.log;
        storage=isolated() || (!d.storage && d.medium!=Media::starting)?AuditState::unavailable:d.past.state;
        damaged=prior?d.past.damaged:0;
        unresolved=prior?d.past.unresolved:0;
        lost=prior?0:d.past.lost;
    }
    template<class Send> HC7_COMPACT bool json(Send send) const {
        if(log.used<0 || log.used>log.capacity || log.head<0 || log.head>=log.capacity) return false;
        char buf[360];
        auto emit=[&](const char *format,auto... args) {
            int n=snprintf(buf,sizeof(buf),format,args...);
            return n>0 && size_t(n)<sizeof(buf) && send(buf);
        };
        const char *status=storage==AuditState::ready?"ready":storage==AuditState::loading?"loading":
            storage==AuditState::unavailable?"offline":"failed";
        if(!emit(R"({"scope":"%s","storage":"%s","damaged":%u,"unresolved":%u,"lost":%llu,"simulated":true,"events":[)",
            past?"past":"current",status,damaged,unresolved,(unsigned long long)lost)) return false;
        constexpr const char *loads[]={"unused","pump","valve","motor","lamp","other"};
        for(int i=0;i<log.used;i++) {
            auto v=log.at(i);
            if(!v.mapping_valid() || v.result>Decision::collecting || v.load>Load::other || !v.plan || v.plan>plans ||
               !v.mask || v.mask>=(1u<<channels) || v.blockers>15 || v.utc<0 || v.utc>=4102444800000LL || v.ms<0) return false;
            if(!emit(R"(%s{"plan":%u,"state":"%s","uptime_ms":%lld,"utc_ms":%lld,"boot":%lu,"channels":%u,"load":"%s","di":["%s","%s"],"blocked":%u,"by_port":[%u,%u,%u,%u,%u,%u],"verify":%u,"changed":%s,"pause":"%s")",
                i?",":"",unsigned(v.plan),decision_keys[unsigned(v.result)],(long long)v.ms,(long long)v.utc,
                (unsigned long)v.batch,unsigned(v.mask),loads[unsigned(v.load)],contact_key(v.levels[0]),
                contact_key(v.levels[1]),unsigned(v.blockers),v.cause(0),v.cause(1),v.cause(2),v.cause(3),v.cause(4),v.cause(5),unsigned(v.verify),
                v.reconfigured?"true":"false",pause_key(v.pause))) return false;
            auto &proof=v.proof;
            if(proof.count) {
                if(!emit(R"(,"trigger":{"mode":"%s","sustain_s":%u,"aggregation":"%s","count":%u,"readings":[)",
                    proof.kind==Trigger::all?"all":"any",unsigned(proof.sustain),proof.reduction.key(),proof.reduction.count())) return false;
                for(int j=0;j<proof.count;++j) {
                    auto &a=proof.row[j];
                    auto &f=lookup(a.protocol)->field[a.metric];
                    if(!emit(R"(%s{"address":%u,"metric":"%s","name":"%s","unit":"%s","below":%s,"operator":"%s","trip":%.9g,"value":%.9g,"last":%.9g,"age_ms":%lu,"qualified":%s)",
                        j?",":"",unsigned(a.address),f.key,f.title,f.unit,a.op().low()?"true":"false",a.op().ascii(),
                        plan_decimal(proof.reduction,a.trip),plan_decimal(proof.reduction,a.value),plan_decimal(proof.reduction,proof.reduction.code?proof.last(j):a.value),(unsigned long)a.age_ms,proof.met&(1u<<j)?"true":"false")) return false;
                    if(proof.reduction.displayed() && !emit(R"(,"trip_side":%d,"mean_approx":%.12g)",proof.side(j),proof.precise_mean(j))) return false;
                    if(proof.reduction.code) {
                        if(!send(",\"samples\":[")) return false;
                        for(unsigned n=0;n<proof.reduction.count();n++)
                            if(!emit("%s%.9g",n?",":"",plan_decimal(proof.reduction,proof.inputs[j][n]))) return false;
                        if(!send("]")) return false;
                    }
                    if(!send("}")) return false;
                }
                if(!send("]}")) return false;
            }
            if(!send("}")) return false;
        }
        return send("]}");
    }
};
struct Inspection {
    int8_t di[2];
    Result result;
    Hold hold;
    bool fault;
    Health health;
    uint8_t pins;
    TankState tank[2]{};
    uint32_t skipped[slots]{};
    Media medium=Media::starting;
    Register07 alarms[slots]{};
    int readback=-1;
    uint8_t review=0;
    static Inspection capture(const Display &d, Health h,int64_t now=-1) {
        if(now<0) now=d.now;
        Inspection view{{d.levels[0],d.levels[1]},d.decision,d.hold,d.config_fault,h,d.pin_fault,{d.tanks[0].state(d.now),d.tanks[1].state(d.now)}};
        view.review=d.review_object;
        view.readback=d.pin_sample.current(now);
        if(view.readback<0) {
            view.di[0]=view.di[1]=-1;
            for(auto &t:view.tank) if(t!=TankState::unused) t=TankState::unstable;
            if(!view.result.stopped) view.result={};
        }
        view.medium=isolated()?Media::isolated:d.medium;
        if(view.medium==Media::isolated) view.health.disk_total=view.health.disk_used=0;
        for(int i=0;i<slots;i++) {
            view.skipped[i]=d.quality[i].skipped;
            view.alarms[i]=d.quality[i].alarm(d.samples[i],d.config.sensors[i],now);
        }
        return view;
    }
};
// Reuse the per-request formatter after the last point was copied to the stream.
template<class Send,size_t N>
HC7_COMPACT bool inspection_json(const Config &c,const Inspection &v,Send send,char (&buf)[N]) {
    static_assert(N>=360);
    auto emit=[&](const char *format,auto... args) {
        int n=snprintf(buf,sizeof(buf),format,args...);
        return n>0 && size_t(n)<sizeof(buf) && send(buf);
    };
    auto reason=v.hold.reason;
    auto pause=v.pins?"pins":v.fault?"configuration":reason==Pause::active && v.result.stopped?"manual":pause_key(reason);
    auto &h=v.health;
    auto percent=[&](int n){return h.stamp && n>=0 && n<=100?n:-1;};
    constexpr const char *tank_names[]={"unused","unstable","alarm","settling","verify","normal"};
    if(v.tank[0]>TankState::normal || v.tank[1]>TankState::normal) return false;
    if(!emit(R"({"output":"%s","pin_fault":%u,"pin_previous":%u,"pin_current":%d,"pause":"%s","save_failed":%s,"di":["%s","%s"],"cpu":%d,"heap":%d,"psram":%d,"used":%llu,"total":%llu,"boot":"%s","tanks":["%s","%s"],)",
        v.pins?"mismatch":"locked",unsigned(v.pins),unsigned(v.hold.previous_pins),v.readback,pause,v.hold.write==PauseWrite::failed?"true":"false",contact_key(v.di[0]),contact_key(v.di[1]),
        percent(h.cpu),percent(h.heap),percent(h.psram),(unsigned long long)h.disk_used,(unsigned long long)h.disk_total,
        h.reset==PowerReset::brownout?"brownout":h.reset==PowerReset::glitch?"glitch":"other",tank_names[int(v.tank[0])],tank_names[int(v.tank[1])])) return false;
    if(v.review && !emit(R"("configuration_review":%u,)",unsigned(v.review))) return false;
    for(auto &name:c.input_name) if(!valid_field(name,sizeof name,6,false)) return false;
    if(!emit(R"("input_names":["%s","%s"],"bindings":[)",c.input_name[0],c.input_name[1])) return false;
    constexpr const char *loads[]={"unused","pump","valve","motor","lamp","other"};
    constexpr const char *contacts[]={"unknown","no","nc","pwm"};
    constexpr const char *triggers[]={"unused","all","any","daily","interval"};
    constexpr const char *guards[]={"unknown","none","di1_open","di1_closed","di2_open","di2_closed"};
    constexpr const char *reasons[]={"unbound","not_set","nc","unknown","blocked","pass","bypassed"};
    bool comma=false;
    for(int k=0;k<channels;k++) {
        auto &b=c.bindings[k];
        if(b.load==Load::unused) continue;
        if(b.load>Load::other || b.guard>Guard::d2_closed || b.contact>Contact::pwm) return false;
        int di=guarded_tank(b.guard);
        bool check=di>=0 && (v.tank[di]==TankState::verify || v.tank[di]==TankState::settling) && b.contact!=Contact::nc;
        if(!valid_field(b.name,sizeof b.name,6,false)) return false;
        if(!emit(R"(%s{"channel":%d,"load":"%s","name":"%s","block_on":"%s","guard":"%s","contact":"%s"})",comma?",":"",k+1,
            loads[unsigned(b.load)],b.name,guards[unsigned(b.guard)],check?"verify":reasons[unsigned(check_guard(b,v.di))],contacts[unsigned(b.contact)])) return false;
        comma=true;
    }
    auto cap=headroom(c,v.medium,h.disk_total,h.disk_used);
    if(!emit(R"(],"recording_days":%d,"local_copy_low":%s,"plans":[)",cap.days,cap.copy_low?"true":"false")) return false;

    comma=false;
    for(int i=0;i<plans;i++) {
        auto &r=c.rules[i];
        if(r.trigger==Trigger::unused) continue;
        if(!valid_field(r.name,sizeof r.name,6,false) || r.trigger>Trigger::interval || r.count>criteria || r.weekdays>=127 || r.minute>=1440) return false;
        unsigned state=r.enabled?unsigned(v.result.state[i]):0;
        if(state>=sizeof(decision_keys)/sizeof(*decision_keys)) return false;
        if(!emit(R"(%s{"id":%d,"state":"%s","enabled":%s,"sustain_s":%u,"remaining_s":%u,"max_runs_per_hour":%u,"hourly_wait_s":%u,"name":"%s","aggregation":"%s","count":%u,"gathered":%u,"channels":[)",comma?",":"",i+1,r.enabled && v.readback<0 && !v.result.stopped?"unknown":decision_keys[state],r.enabled?"true":"false",
            unsigned(r.sustain_s),unsigned(v.result.qualifying[i]),unsigned(r.hourly),unsigned(v.result.limit_wait[i]),r.name,r.reduction.key(),r.reduction.count(),unsigned(v.result.gathered[i]))) return false;
        bool prev=false;
        if(!Order::valid(r)) return false;
        const Schedule sequence(c,r);
        unsigned current=0;
        for(int n=0;n<sequence.count;n++) {
            auto t=c.commands[sequence.id[n]].target;
            if(!t || t>channels || !emit("%s%d",prev?",":"",int(t))) return false;
            if(r.sequence && state==unsigned(Decision::running) && (!r.visits || v.result.step[i]==n+1) && (v.result.duty[t-1] || (v.result.resting&(1u<<(t-1))))) current=n+1;
            prev=true;
        }
        if(!emit(R"(],"trigger":"%s","utc_minute":%u,"utc_weekdays":%u,"once_utc_day":%lu,"cooldown_s":%u,"interval_s":%lu,"interval_left_s":%lu,"conditions":[)",
                 r.once_day?"once":triggers[unsigned(r.trigger)],unsigned(r.minute),unsigned(r.weekdays),(unsigned long)r.once_day,unsigned(r.cooldown_s),
                 (unsigned long)r.interval_s,(unsigned long)v.result.interval_left[i])) return false;
        for(int j=0;j<r.count;j++) {
            auto &test=r.when[j]; auto map=lookup(test.protocol);
            if(!map || test.metric>=map->count || !isfinite(test.trip) || !isfinite(test.recover)) return false;
            auto &f=map->field[test.metric];
            char compared[32]="null";
            if(r.reduction.code && r.enabled && v.result.gathered[i]==r.reduction.count() && isfinite(v.result.compared[i][j]))
                snprintf(compared,sizeof compared,"%.9g",plan_decimal(r.reduction,v.result.compared[i][j]));
            char relation[56]="";
            if(r.reduction.displayed() && compared[0]!='n') snprintf(relation,sizeof relation,
                R"(,"trip_side":%d,"recover_side":%d)",int(v.result.trip_side[i][j]),int(v.result.recovery_side[i][j]));
            if(!emit(R"(%s{"address":%u,"metric":"%s","below":%s,"operator":"%s","trip":%.9g,"recover":%.9g,"compared":%s%s})",
                     j?",":"",unsigned(test.address),f.key,test.op().low()?"true":"false",test.op().ascii(),
                     plan_decimal(r.reduction,test.trip),plan_decimal(r.reduction,test.recover),compared,relation)) return false;
        }
        if(!emit(R"(],"start_utc":%u,"span_minutes":%u,"start_days_utc":%u)",unsigned(r.hours.start),unsigned(r.hours.span),unsigned(r.hours.days))) return false;
        if(r.bordered() && !emit(R"(,"lead_s":%u,"tail_s":%u,"before_left_s":%u,"after_left_s":%u)",
            unsigned(r.lead_s),unsigned(r.tail_s),unsigned(v.result.before_left[i]),unsigned(v.result.after_left[i]))) return false;
        if(r.varied()) {
            if(!emit(R"(,"serial":true,"pause_s":null,"duration_s":%u,"step":%u,"actions":[)",sequence.total,current)) return false;
        } else if(!emit(R"(,"serial":%s,"pause_s":%u,"duration_s":%u,"step":%u,"actions":[)",r.sequence?"true":"false",unsigned(r.pause_s),sequence.total,current)) return false;
        prev=false;
        for(int n=0;n<sequence.count;n++) {
            int j=sequence.id[n];
            auto &a=c.commands[j];
            int k=a.target-1;
            bool running=state==unsigned(Decision::running) && (!r.visits || v.result.step[i]==n+1);
            const char *phase=!running?"idle":v.result.duty[k]?"on":(v.result.resting&(1u<<k))?"rest":"idle";
            if(!emit(R"(%s{"id":%d,"channel":%u,"duty":%u,"seconds":%u,"on_s":%u,"off_s":%u,"start_s":%u,"wait_before_s":%u,"phase":"%s"})",prev?",":"",j+1,
                     unsigned(a.target),unsigned(a.duty),unsigned(a.seconds),unsigned(a.on_s),unsigned(a.off_s),sequence.offset[n],r.before(n),phase)) return false;
            prev=true;
        }
        if(!send("]}")) return false;
        comma=true;
    }
    if(!send(R"(],"polls":[)")) return false;
    comma=false;
    for(int i=0;i<slots;i++) {
        const auto &s=c.sensors[i];
        if(!lookup(s.protocol)) continue;
        if(!emit(R"(%s{"address":%u,"period_s":%u,"persist_s":%u,"skipped":%lu)",comma?",":"",
                 unsigned(s.address),unsigned(s.period_s),unsigned(s.persist_s),(unsigned long)v.skipped[i])) return false;
        if(!emit(R"(,"protocol":%u,"vendor":"%s","model":"%s","function":%u)",unsigned(s.protocol),
                 vendor_of(s.protocol),model_of(s.protocol),function_code(s.protocol))) return false;
        if(s.protocol==Protocol::ph) {
            const auto &a=v.alarms[i];
            if(!send(",\"alarm_raw\":")) return false;
            if(a.known?!emit("%u",unsigned(a.code)):!send("null")) return false;
            if(a.last && !emit(R"(,"last_nonzero":%u,"last_nonzero_age_ms":%lld)",unsigned(a.last),(long long)a.last_age_ms)) return false;
        }
        if(!send("}")) return false;
        comma=true;
    }
    return send("]}");
}
template<class Send>
bool inspection_json(const Config &c,const Inspection &v,Send send) {
    char buf[360];
    return inspection_json(c,v,send,buf);
}
}
