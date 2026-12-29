enum { edge_open=1972,edge_lead,edge_tail,review_pause };
// Compiled into view.cpp. Routing and drawing share its LVGL primitives.
enum {
    bind_id=200,load_id=210,contact_id=220,guard_id=230,command_id=240,choose_channel=250,
    rule_id=260,choose_trigger=270,only_once=275,choose_date,date_prev,date_next,slot_id=280,selector=290,comparison_id=293,
    seconds_id=300,duty_id,hour_id,minute_id,wait_id,trip_id,recover_id,sustain_id,rest_hour,rest_minute,rest_second,
    enable_id=311,add_condition,drop_condition,change_direction,choose_metric,choose_actions,
    cancel_pick,accept_pick,more_pick,less_pick,remove_config,confirm_delete,stop_all,links_id,follow_links,back_links,edit_linked,review_plan,
    hourly_id=329,number_id=330,decimal_id=340,negative_id,erase_id,
    continuous_id=343,pattern_id,on_id,off_id,
    metric_id=350,reduce_open=390,reduce_method=391,reduce_size=395,reduce_display=398,reduce_original,action_id=400,run_id=420,weekday_id=430,recover_open=437,recover_back,recover_use
};
static bool pattern_mode;
static const char *ports[]={"K1","K2","K3","K4","PWM1","PWM2"};
enum {resume_cancel=1900,resume_accept,resume_verify,resume_conditions,resume_back=resume_conditions+plans,resume_recheck,resume_steps};
static_assert(resume_steps+plans<=1920);
static int resume_plan=-1;
static bool confirm_resume;
static const char *resume_notice;
static HoldIntent resume_intent;
// Retain the first changed contact state until the operator explicitly
// returns to review. A release at the old location cannot accept it.
static uint8_t changed_contact[2];
static void ask_resume() {
    resume_plan=-1;
    changed_contact[0]=changed_contact[1]=0;
    resume_notice=nullptr;
    resume_intent=HoldIntent(*live,Pause::active);
    confirm_resume=true;
}
static unsigned reduce_kind,reduce_length;
static bool reduce_original_available,reduce_original_selected;
static void reduction_picker(lv_obj_t *root) {
    const int extra=reduce_original_available?88:0;
    auto p=modal(root,640,330+extra);
    if(extra) lv_obj_set_y(p,47);
    label(p,24,37,590,"计划取值方式",ink,&hc20);
    const char *kinds[]={"最新值","平均值","最低值","最高值"};
    for(int i=0;i<4;i++) key(p,24+i*150,73,142,kinds[i],reduce_method+i,reduce_kind==unsigned(i));
    if(reduce_kind) {
        label(p,24,166,119,"连续采集",muted);
        const char *sizes[]={"近 3 次","近 5 次","近 10 次"};
        for(int i=0;i<3;i++) key(p,174+i*150,142,142,sizes[i],reduce_size+i,reduce_length==unsigned(i));
        if(reduce_kind==1 && extra) {
            label(p,24,234,140,"均值算法",muted);
            key(p,174,210,216,"按十进制读数",reduce_display,!reduce_original_selected);
            key(p,400,210,216,"沿用旧算法",reduce_original,reduce_original_selected);
            label(p,24,297,592,reduce_original_selected?"保留原判定方式。临界读数可能因舍入而触发。":"均值等于阈值时，≥ 和 ≤ 成立，> 和 < 不成立。",reduce_original_selected?ink:sky,&hc16);
        } else {
            label(p,24,222,593,reduce_kind==1?"每个测点按十进制读数计算，断线或漏采后重新收集。":"各测点独立计算，漏采或断线后重新收集。",muted,&hc16);
        }
    } else {
        label(p,24,165,593,"各测点使用最近一次有效读数。",ink);
        label(p,24,204,593,"读数过期或断线时停止执行。",muted,&hc16);
    }
    key(p,300,260+extra,142,"取消",cancel_pick);
    key(p,454,260+extra,162,"应用到计划",accept_pick,true);
}
static lv_obj_t *activity[plans],*outcomes[plans],*stop_label,*plan_title;
static const char *loads[]={"未绑定","泵","阀门","电机","灯","其他"};
static const char *contacts[]={"待选择","常开 NO","常闭 NC","PWM"};
constexpr int field_name_id=813,plan_name_id=814;
static const char *equipment(const Binding &b) {return b.name[0]?b.name:loads[int(b.load)];}
static const char *guards[]={"待选择","无单独联锁","DI1 断开","DI1 闭合","DI2 断开","DI2 闭合"};
static constexpr auto pause_caption="暂停调度并锁定试动";
// Read-only durations. Keep raw seconds for numeric entry.
struct WaitText {
    // UINT32_MAX seconds needs at most seven hour digits, four for
    // minutes/seconds and nine UTF-8 bytes for the three units.
    char s[24];
    explicit WaitText(unsigned seconds) {
        auto h=seconds/3600,m=seconds/60%60,t=seconds%60;
        if(h && (m || t)) snprintf(s,sizeof s,"%u时%02u分%02u秒",h,m,t);
        else if(h) snprintf(s,sizeof s,"%u 小时",h);
        else if(m && t) snprintf(s,sizeof s,"%u分%02u秒",m,t);
        else if(m) snprintf(s,sizeof s,"%u 分钟",m);
        else snprintf(s,sizeof s,"%u 秒",t);
    }
};
static const char *triggers[]={"未设置","全部满足","任一满足","重复定时","间隔循环"};
struct RestText {
    char s[20];
    explicit RestText(unsigned seconds) {
        snprintf(s,sizeof(s),"%02u:%02u:%02u",seconds/3600,seconds/60%60,seconds%60);
    }
};
static const char *week_labels[]={"周一","周二","周三","周四","周五","周六","周日"};
#include "appointment.inc"
struct WeekText {
    char s[32]{};
    WeekText(const Plan &r,Zone z) {
        if(r.once_day) {
            auto t=site_date(site_day(r,z));
            strftime(s,sizeof(s),"%Y-%m-%d",&t);
            return;
        }
        uint8_t bits=z.local_days(r.weekdays,r.minute);
        if(!bits) strcpy(s,"每天");
        else if(bits==31) strcpy(s,"周一至周五");
        else if(bits==96) strcpy(s,"周六、日");
        else if(__builtin_popcount(bits)==6) snprintf(s,sizeof(s),"除%s外每天",week_labels[__builtin_ctz(127u^bits)]);
        else for(int i=0;i<7;i++) if(bits&(1<<i)) {
            if(!*s) strcpy(s,week_labels[i]);
            else {strcat(s,"/");strcat(s,week_labels[i]+strlen("周"));}
        }
    }
};
static void set_wall_minute(Plan &r,uint16_t wall) {
    auto zone=live->zone;
    auto days=zone.local_days(r.weekdays,r.minute);
    int local_day=r.once_day?site_day(r,zone):0;
    r.minute=zone.universal(wall);
    if(r.once_day) r.once_day=uint32_t(local_day-zone.day_shift(r.minute));
    r.weekdays=zone.utc_days(days,r.minute);
}
static unsigned longest_action(const Config &cfg,const Plan &r) {
    return Schedule(cfg,r).total;
}
static unsigned rest_after(const Plan &r) {
    return r.interval_s>r.cooldown_s?r.interval_s:r.cooldown_s;
}
#include "hours_view.inc"
#include "links.inc"
// Keep enough digits to distinguish adjacent thresholds, without printing
// representation noise such as 0.300000012 for the sensor value 0.3.
static void evidence_text(char *out,size_t room,float v) {
    for(int digits=6;digits<=9;++digits) {
        snprintf(out,room,"%.*g",digits,double(v));
        if(strtof(out,nullptr)==v) return;
    }
}
struct ReadingText {
    char s[24];
    explicit ReadingText(float v) {evidence_text(s,sizeof s,v);}
};
struct MeanText {
    char s[48];
    MeanText(const Plan &r,const Result &res,int index,int first,bool band) {
        float v=res.compared[index][first];
        evidence_text(s,sizeof s,v);
        if(!r.reduction.displayed()) return;
        for(int j=first;j<(band?r.count:first+1);++j) {
            auto &c=r.when[j];
            int side=v==c.trip?res.trip_side[index][j]:v==c.recover?res.recovery_side[index][j]:0;
            if(side) {
                snprintf(s,sizeof s,"略%s %s",side<0?"低于":"高于",ReadingText(v).s);
                return;
            }
        }
    }
};
struct BandText {
    int lo,hi;
    char range[64]{};
    explicit BandText(const Plan &p) {
        lo=p.when[0].op().low()?0:1;hi=1-lo;
        auto a=p.when[lo].recover,b=p.when[hi].recover;
        if(a==b) snprintf(range,sizeof range,"%s",ReadingText(a).s);
        else snprintf(range,sizeof range,"%s 至 %s",ReadingText(a).s,ReadingText(b).s);
    }
};
// Follow the original condition even after deleting a preceding row.
static const Condition *base_condition(const Plan &draft,int j) {
    const auto &old=live->config.rules[st.item];
    if(live->config_fault || j<0 || j>=draft.count || j>=criteria) return nullptr;
    const int i=(st.limits[j]&3)-1;
    if(!old.mask || i<0 || i>=old.count) return nullptr;
    const auto &before=old.when[i],&after=draft.when[j];
    return before.protocol==after.protocol && before.metric==after.metric?&before:nullptr;
}
static unsigned previous_address(const Plan &draft,int j) {
    auto c=base_condition(draft,j);
    return c && c->address!=draft.when[j].address?c->address:0;
}
static bool restarts_plans() {
    if(live->config_fault || live->decision.stopped || !bus_interruption(0)) return false;
    // Only the plan being edited can change here. Its display name does not
    // affect scheduling. This is a presentation hint; App::queue validates
    // and classifies the complete configuration independently on save.
    const Plan &a=live->config.rules[st.item],&b=st.draft.rules[st.item];
    constexpr size_t head=offsetof(Plan,name),tail=head+sizeof a.name;
    return memcmp(&a,&b,head) || memcmp(reinterpret_cast<const char *>(&a)+tail,
        reinterpret_cast<const char *>(&b)+tail,sizeof a-tail);
}
static const char *save_impact(char *out,size_t length,bool remove=false) {
    bool interval=false,daily=false;
    const Config &target=remove || st.tab!=4?live->config:st.draft;
    for(auto &p:target.rules) if(p.enabled && !(remove && st.tab==4 && &p==target.rules+st.item)) {
        interval|=p.trigger==Trigger::interval;
        daily|=p.trigger==Trigger::daily;
    }
    if(interval && daily) return "若有动作将全部中断，间隔重计，定时可能跳过";
    if(interval) return "各计划若有动作将中断，间隔重新计时";
    if(daily) return "各计划若有动作将中断，定时可能跳过";
    unsigned running=0;
    for(int i=0;i<plans;++i) if(live->decision.state[i]==Decision::running) running|=1u<<i;
    if(running) {
        char ids[40];
        snprintf(out,length,"%s将中断全部动作 · 核对时计划 %s 正在运行",
                 remove?(st.tab==1?"解绑":"删除"):"保存",numbers(ids,running));
        if(!fits(out,&hc16,468)) snprintf(out,length,"将中断全部动作 · 运行中 %s",ids);
        return out;
    }
    if(st.tab!=4) return "若有动作将全部中断，计划按新读数判断";
    if(remove) return bus_interruption(1u<<st.item)?"删除将中断全部动作，其他计划仍启用":
                        "删除后，此计划将无法再触发动作";
    return !st.draft.rules[st.item].enabled?"保存将中断全部计划正在执行的动作":"各计划若有动作将中断，条件按新读数判断";
}
static void multi_condition(char *out,size_t size,const Plan &r) {
    unsigned addr=r.when[0].address;
    for(int j=1;j<r.count;j++) if(r.when[j].address!=addr) addr=0;
    if(addr) snprintf(out,size,"%u 项条件 · %s · 地址 %u",r.count,triggers[int(r.trigger)],addr);
    else snprintf(out,size,"%u 项条件 · %s",r.count,triggers[int(r.trigger)]);
}
#include "plan_review.inc"
#include "action_test.inc"
#include "rehearsal.inc"
#include "log_view.inc"
static void summary(char *buf,size_t size,const Config &cfg,const Plan &r) {
    if(Order(r).repeats_one()) {
        const Schedule steps(cfg,r);
        snprintf(buf,size,"动作 %02d   共 %d 步   %u 秒",steps.id[0]+1,steps.count,steps.total);
    } else if(Order(r).count==1) {
        int id=__builtin_ctz(unsigned(r.mask));auto &a=cfg.commands[id];
        snprintf(buf,size,a.patterned()?"动作 %02d · %s %s 间歇 %u 秒":"动作 %02d · %s %s %u 秒",id+1,ports[a.target-1],
            equipment(cfg.bindings[a.target-1]),a.seconds);
    } else {
        const Order order(r);
        snprintf(buf,size,"%s",r.sequence?"顺序":"动作");
        for(int n=0;n<order.count;n++)
            snprintf(buf+strlen(buf),size-strlen(buf),"%s%u",n && r.sequence?"→":" ",order.id[n]+1);
    }
}
static bool past_appointment(const Plan &r) {
    return r.once_day && live->network.synced && !live->network.expired &&
        live->network.utc_ms/60000>r.appointment();
}
static const char *slot_result(int i) {
    return live->decision.finished&(1u<<i)?"本次计划已完成":"本次不补执行";
}
static bool lost_slot(int i) {
    const auto &r=live->config.rules[i];
    if(r.trigger!=Trigger::daily) return false;
    if(r.once_day && (r.appointment()<=live->paused_calendar_through ||
       ((live->decision.stopped || live->decision.state[i]==Decision::clock) &&
          live->resume_timer[i].window==ResumeTimer::closed_date))) return true;
    if(!live->network.synced || live->network.expired) return false;
    const int64_t minute=live->network.utc_ms/60000;
    if(minute%1440==r.minute && scheduled_day(r,minute)) return true;
    const auto next=next_due_minute(r,minute);
    return next>=0 && next<=live->paused_calendar_through;
}
static bool spent_plan(const Plan &r,Decision d) {
    // Crossing the appointment minute does not terminate a running group.
    return r.enabled && r.once_day && d!=Decision::running &&
           (d==Decision::expired || past_appointment(r));
}
struct PlanLocks {
    const char *di[2]{};
    bool nc=false;
    unsigned protected_s=0;
    explicit PlanLocks(const Plan &r) {
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
            int k=live->config.commands[j].target-1;
            if(k<0 || k>=channels) continue;
            auto &b=live->config.bindings[k];
            if(b.contact==Contact::nc) nc=true;
            auto delay=live->protected_until[k]-live->now;
            if(delay>0) {
                auto left=uint64_t((delay-1)/1000)+1;
                if(left>protected_s) protected_s=left>69135?69136:unsigned(left);
            }
            int i=guarded_tank(b.guard);
            if(i<0) continue;
            auto guard=check_guard(b,live->levels);
            if(guard==Interlock::unknown) di[i]=i?"DI2 未稳定":"DI1 未稳定";
            else if(guard==Interlock::blocked) di[i]=guards[int(b.guard)];
            else if(live->tanks[i].pending() || held_for_tank(b.guard,live->decision.verify))
                di[i]=i?"DI2 待复核":"DI1 待复核";
        }
    }
    const char *first() const {return nc?"常闭接线":di[0]?di[0]:di[1];}
};
static lv_obj_t *resume_input[plans],*resume_limit[plans],*resume_contact;
static bool resume_contact_ready;
static lv_obj_t *resume_scope,*resume_window;
static bool calendar_blocked(const Plan &r) {
    return r.trigger==Trigger::daily && live->calendar_fault;
}
static bool eligible_after_resume(int i) {
    const auto &r=live->config.rules[i];
    const auto state=live->decision.state[i];
    return r.enabled && !calendar_blocked(r) && !spent_plan(r,state) && !(r.once_day && lost_slot(i)) && !condition_conflict(r).first;
}
// Keep the dashboard precision, unless rounding would change the
// relationship to any threshold or reset on this same measurement.
static void shown_value(char (&out)[80],const Plan &r,int row,float v) {
    const auto &c=r.when[row];
    const auto *unit=lookup(c.protocol)->field[c.metric].unit;
    reading(out,sizeof out,v,unit,c.protocol==Protocol::corrosion && !c.metric);
    auto shown=strtof(out,nullptr);
    auto side=[](float x,float t){return (x>t)-(x<t);};
    for(int j=0;j<r.count;j++) {
        auto &peer=r.when[j];
        if(!same_point(c,peer)) continue;
        if(side(v,peer.trip)!=side(shown,peer.trip) || side(v,peer.recover)!=side(shown,peer.recover)) {
            snprintf(out,sizeof out,"%s %s",ReadingText(v).s,unit);
            break;
        }
    }
}
static int readable_source(const Condition &c) {
    int k=source(live->config,c);
    return k>=0 && freshness(live->samples[k],live->config.sensors[k],live->now)==Status::valid &&
           isfinite(live->samples[k].values[c.metric])?k:-1;
}
static const char *window_block(int i) {
    switch(live->resume_timer[i].window) {
        case ResumeTimer::clock:return "等待校时";
        case ResumeTimer::outside:return "时段外";
        case ResumeTimer::too_short:return "剩余时段不足";
        case ResumeTimer::first_blocked:return "首轮可能受保护";
        case ResumeTimer::cadence:return "预计时段不足";
        default:return nullptr;
    }
}
static void refresh_resume() {
    if(!confirm_resume || changed_contact[0] || changed_contact[1]) return;
    if(resume_plan>=plans) return;
    if(resume_plan>=0) {
        if(resume_window) {
            auto why=window_block(resume_plan);
            text(resume_window,why?why:"时段内",why?ink:muted);
        }
        const auto &r=live->config.rules[resume_plan];
        for(int j=0;j<r.count;j++) {
            const auto &c=r.when[j];
            int k=readable_source(c);
            if(k<0) {
                text(resume_input[j],"无有效读数",danger);
                continue;
            }
            char now[80];
            shown_value(now,r,j,live->samples[k].values[c.metric]);
            text(resume_input[j],now,ink);
        }
        const PlanLocks lock(r);
        char flags[172]{};
        if(lock.first()) {
            if(lock.di[0] && lock.di[1]) snprintf(flags,sizeof flags,"%s、%s · 禁止启动",lock.di[0],lock.di[1]);
            else snprintf(flags,sizeof flags,"%s · 禁止启动",lock.first());
        }
        if(auto wait=live->decision.limit_wait[resume_plan]) {
            size_t n=strlen(flags);
            snprintf(flags+n,sizeof flags-n,"%s限次还剩 %s",n?"    ":"",RestText(wait).s);
        }
        if(lock.protected_s) {
            size_t n=strlen(flags);
            snprintf(flags+n,sizeof flags-n,"%s通道保护 %s",n?"    ":"",
                     lock.protected_s>69135?"未解除":RestText(lock.protected_s).s);
        }
        text(resume_limit[0],flags,lock.first()?danger:muted);
        return;
    }
    if(resume_contact) {
        auto i=live->review_object-ConfigGate::contact;
        if(i>=0 && i<2) {
            auto state=live->tanks[i].state(live->now);
            if(resume_contact_ready!=(state==TankState::verify)) st.dirty=true;
            char msg[96];
            const auto level=live->levels[i];
            if(level<0 || state==TankState::unstable) strcpy(msg,"接点未稳定");
            else snprintf(msg,sizeof msg,"当前%s · %s",level?"断开":"闭合",
                          state==TankState::normal?"已复核":tank_text(state));
            text(resume_contact,msg,state==TankState::normal || state==TankState::unused?muted:danger);
        }
    }
    unsigned enabled=0,eligible=0,blocked=0,conflicts=0,faults=0,late=0;
    char cause[92]{};
    for(int i=0;i<plans;i++) {
        if(!resume_limit[i]) continue;
        const auto &r=live->config.rules[i];
        const PlanLocks lock(r);
        char info[96]{},limit[96]{};
        bool clock=live->network.synced && !live->network.expired;
        bool expired=spent_plan(r,live->decision.state[i]);
        bool due=!expired && lost_slot(i);
        bool missed=expired || due;
        enabled|=1u<<i;
        if(eligible_after_resume(i)) {
            eligible|=1u<<i;
            if(lock.first()) {
                blocked|=1u<<i;
                if(lock.di[0] && lock.di[1]) snprintf(cause,sizeof cause,"%s、%s",lock.di[0],lock.di[1]);
                else strcpy(cause,lock.first());
            }
        }
        bool danger_here=false;
        unsigned missing=0;
        for(int j=0;j<r.count;j++) if(readable_source(r.when[j])<0) ++missing;
        auto outside=window_block(i);
        auto window=live->resume_timer[i].window;
        if(window==ResumeTimer::too_short) late|=1u<<i;
        const auto clash=condition_conflict(r);
        if(clash.first) {
            conflicts|=1u<<i;
            snprintf(info,sizeof info,"第 %d、%d 项%s条件冲突",clash.first,clash.second,clash.recovery?"恢复":"触发");
            strcpy(limit,"禁止启动 · 请修改计划");
            danger_here=true;
        } else if(calendar_blocked(r)) {
            faults|=1u<<i;
            strcpy(info,"定时记录故障");
            if(lock.di[0] && lock.di[1]) snprintf(limit,sizeof limit,"%s、%s",lock.di[0],lock.di[1]);
            else strcpy(limit,lock.first()?lock.first():"定时计划禁止启动");
            danger_here=true;
        } else if(missed) {
            strcpy(info,due?slot_result(i):"已到期 · 不再触发");
            if(lock.protected_s>69135) strcpy(limit,"保护时间未知");
            else if(lock.protected_s) snprintf(limit,sizeof limit,"通道禁启还剩 %s",RestText(lock.protected_s).s);
        } else if(lock.first()) {
            if(lock.di[0] && lock.di[1]) snprintf(info,sizeof info,"%s、%s",lock.di[0],lock.di[1]);
            else snprintf(info,sizeof info,"%s",lock.first());
            strcpy(limit,Order(r).count>1?"整组禁止启动":"禁止启动");
            if(missing) snprintf(limit+strlen(limit),sizeof limit-strlen(limit)," · %u 项失读",missing);
            if(outside || live->decision.limit_wait[i] || lock.protected_s) {
                if(missing) snprintf(limit,sizeof limit,"%u 项失读",missing);
                else strcpy(limit,"禁止启动");
                size_t n=strlen(limit);
                snprintf(limit+n,sizeof limit-n,"%s%s%s",outside?" · 时段受限":"",
                         live->decision.limit_wait[i]?" · 限次":"",lock.protected_s?" · 保护":"");
                if(!fits(limit,&hc16,227)) strcpy(limit,"多项限制 · 查看条件");
            }
            danger_here=true;
        } else if(outside) {
            strcpy(info,outside);
            if(window==ResumeTimer::cadence) strcpy(limit,"按当前采样周期估算");
            else if(window==ResumeTimer::first_blocked) strcpy(limit,r.hours.days?"下轮可能超出时段":"到时重新判断");
            else if(auto wait=live->decision.limit_wait[i])
                snprintf(limit,sizeof limit,"限次还剩 %s",RestText(wait).s);
            else if(lock.protected_s) snprintf(limit,sizeof limit,"通道保护 %s",RestText(lock.protected_s).s);
            else if(live->resume_timer[i].window==ResumeTimer::too_short) strcpy(limit,"本时段无法完成整组");
            else strcpy(limit,r.trigger==Trigger::interval?"时段内重新计时":"时段内重新采样");
        } else if(r.trigger==Trigger::interval) {
            if(auto wait=live->resume_timer[i].seconds) {
                snprintf(info,sizeof info,"至少等待 %s",RestText(wait).s);
                strcpy(limit,lock.protected_s?"已计入通道保护":"从确认恢复起算");
            } else strcpy(info,"等待时间未知");
        } else if(r.count && live->resume_timer[i].seconds) {
            snprintf(info,sizeof info,"限次还剩 %s",RestText(live->resume_timer[i].seconds).s);
            if(lock.protected_s) snprintf(limit,sizeof limit,"通道保护 %s",RestText(lock.protected_s).s);
            else strcpy(limit,"解除后重新采样");
        } else if(lock.protected_s) {
            if(lock.protected_s>69135) strcpy(info,"通道保护未解除");
            else snprintf(info,sizeof info,"通道保护 %s",RestText(lock.protected_s).s);
            strcpy(limit,live->review_object?"确认恢复且到时才判断":"解除后重新判断");
        } else if(r.trigger==Trigger::daily) {
            strcpy(info,!clock?"等待校时":"错过不补执行");
        } else if(r.count==1 && !r.reduction.code) {
            auto &c=r.when[0];int k=readable_source(c);
            bool valid=k>=0;
            if(valid) {
                char value[80];
                shown_value(value,r,0,live->samples[k].values[c.metric]);
                snprintf(info,sizeof info,"当前 %s",value);
            }
            else {strcpy(info,"当前读数无效");danger_here=true;}
            const bool within=valid && (c.op().low()?live->samples[k].values[c.metric]>=c.recover:
                                                       live->samples[k].values[c.metric]<=c.recover);
            snprintf(limit,sizeof limit,within || !valid?"新采样 %s %s 后待触发":"先回到 %s %s 再触发",
                     c.op().low()?"≥":"≤",ReadingText(c.recover).s);
            if(!fits(limit,&hc16,227)) strcpy(limit,within?"等待新采样确认恢复":"先恢复，再越限触发");
        } else {
            strcpy(info,"重新采样");
            strcpy(limit,r.trigger==Trigger::any?"先全部恢复，再任一触发":"全部恢复后才可触发");
        }
        if(missing && !missed && !clash.first && !lock.first() && !outside && (r.count>1 || r.reduction.code || lock.protected_s || live->resume_timer[i].seconds)) {
            snprintf(limit,sizeof limit,"%u 项无有效读数",missing);
            danger_here=true;
        }
        if(!fits(info,&hc16,227)) strcpy(info,"请在仪表查看读数");
        text(resume_input[i],info,danger_here?danger:ink);
        text(resume_limit[i],limit,danger_here?danger:muted);
    }
    if(!resume_scope) return;
    const bool review=live->review_object || live->hold.reason==Pause::configuration;
    char summary[184],ids[40];
    if(live->stop_read==Display::StopRead::incomplete) {
        strcpy(summary,"停机记录读取不全  ·  恢复前将重新检查，发现新增异常则保持暂停");
    } else if(faults) {
        if(eligible&~blocked)
            snprintf(summary,sizeof summary,"定时记录故障  ·  仅计划 %s 满足条件后可自动模拟执行",numbers(ids,eligible&~blocked));
        else strcpy(summary,"定时记录故障  ·  恢复调度后仍无可执行计划");
    } else if(conflicts) {
        if(eligible&~blocked) {
            char others[40];
            snprintf(summary,sizeof summary,"计划 %s 条件冲突  ·  计划 %s 满足条件后自动模拟执行",
                     numbers(ids,conflicts),numbers(others,eligible&~blocked));
        } else strcpy(summary,"条件冲突  ·  当前无可执行计划");
    } else if(blocked && blocked==eligible && !(blocked&(blocked-1))) {
        snprintf(summary,sizeof summary,"计划 %02d 恢复调度后仍禁止启动  ·  %s",1+__builtin_ctz(blocked),cause);
    } else if(blocked==eligible && blocked) {
        strcpy(summary,"恢复调度后仍禁止启动全部计划  ·  请检查各项联锁");
    } else if(blocked) {
        snprintf(summary,sizeof summary,"计划 %s 仍禁止启动  ·  其余 %d 项满足条件后自动模拟执行",
                 numbers(ids,blocked),__builtin_popcount(eligible&~blocked));
    } else if(!enabled) strcpy(summary,review?"没有已启用的计划。确认将解除手动试动暂停":"当前没有已启用的计划，试动需手动启动");
    else if(!eligible) strcpy(summary,live->decision.finished?"本次无可执行计划  ·  恢复后不会重复启动":"本次无可执行计划  ·  已到期或错过的计划不补执行");
    else if((late&eligible)==eligible) strcpy(summary,"剩余时段不足  ·  恢复调度后需等待下一时段");
    else if(!review) strcpy(summary,"条件满足后计划会自动模拟执行");
    else if(!(eligible&(eligible-1)))
        snprintf(summary,sizeof summary,"仅恢复计划 %02d  ·  满足条件后自动模拟执行",1+__builtin_ctz(eligible));
    else snprintf(summary,sizeof summary,"全机恢复  ·  %d 项计划满足条件后自动模拟执行",__builtin_popcount(eligible));
    const bool uncertain=live->stop_read==Display::StopRead::incomplete;
    text(resume_scope,summary,(blocked || conflicts || faults || uncertain)?danger:review?ink:muted);
}
static void describe_review(char (&out)[180]) {
    const auto &cfg=live->config;
    using G=ConfigGate;
    const unsigned id=live->review_object;
    const unsigned k=id%16;
    if(id==G::serial) snprintf(out,sizeof out,"RS485    %lu bps",static_cast<unsigned long>(cfg.baud));
    else if(id/16==G::plan/16 && k<plans) {
        const auto &r=cfg.rules[k];
        snprintf(out,sizeof out,"计划 %02u    %s",k+1,!r.mask?"未创建":!r.enabled?"已停用":
                 condition_conflict(r).first?"条件冲突 · 禁止启动":"已启用 · 等待恢复");
        if(r.count==1) {
            const auto &c=r.when[0];
            const auto *meter=lookup(c.protocol);
            if(!meter || c.metric>=meter->count) return;
            snprintf(out+strlen(out),sizeof out-strlen(out),"    %s %s %s %s    地址 %u",
                meter->field[c.metric].title,c.op().symbol(),ReadingText(c.trip).s,
                meter->field[c.metric].unit,c.address);
        }
    } else if(id/16==G::command/16 && k<actions) {
        const auto &a=cfg.commands[k];
        if(a.target && a.target<=channels) {
            snprintf(out,sizeof out,"动作 %02u    %s · %s    %s %u 秒    %u%%",k+1,ports[a.target-1],
                equipment(cfg.bindings[a.target-1]),a.patterned()?"间歇共":"运行",a.seconds,a.duty);
            if(a.patterned()) snprintf(out+strlen(out),sizeof out-strlen(out),"    开 %u 秒 / 停 %u 秒",a.on_s,a.off_s);
        } else snprintf(out,sizeof out,"动作 %02u    未创建",k+1);
    } else if(id/16==G::binding/16 && k<channels) {
        const auto &b=cfg.bindings[k];
        if(b.load==Load::unused) snprintf(out,sizeof out,"%s    未绑定",ports[k]);
        else snprintf(out,sizeof out,"%s    %s    %s    %s%s",ports[k],equipment(b),contacts[unsigned(b.contact)],
            guards[unsigned(b.guard)],guarded_tank(b.guard)>=0?"时阻止":"");
    } else if(id/16==G::contact/16 && k<2) {
        bool linked=false;
        for(auto &b:cfg.bindings) if(b.load!=Load::unused && guarded_tank(b.guard)==int(k)) linked=true;
        snprintf(out,sizeof out,"DI%u %s  %s   %s",k+1,cfg.input_name[k],cfg.tank[k]==LowLevel::unused?"报警未启用":
                 cfg.tank[k]==LowLevel::open?"报警条件 · 断开":"报警条件 · 闭合",linked?"已关联输出":"未关联输出");
    } else if(id/16==G::sensor/16 && k<slots) {
        auto &a=cfg.sensors[k];
        if(lookup(a.protocol))
            snprintf(out,sizeof out,"地址 %u    采样 %u 秒    入库 %u 秒",a.address,a.period_s,a.persist_s);
        else snprintf(out,sizeof out,"仪表 %u    未接入",k+1);
    } else strcpy(out,"请核对设备接入、动作配置和启用的计划");
}
static void resume_thresholds(lv_obj_t *root,const Plan &r) {
    const bool interval=r.trigger==Trigger::interval;
    const bool daily=r.trigger==Trigger::daily;
    const int h=232+(interval || daily?2:r.count)*60;
    auto p=modal(root,940,h);
    char b[180];
    const auto clash=condition_conflict(r);
    snprintf(b,sizeof b,"计划 %02d    %s",resume_plan+1,daily?"定时计划":interval?"间隔计划":r.count==1?"触发与恢复":triggers[int(r.trigger)]);
    if(r.sustain_s) snprintf(b+strlen(b),sizeof b-strlen(b),"    持续 %u 秒",r.sustain_s);
    if(r.cooldown_s) snprintf(b+strlen(b),sizeof b-strlen(b),"    冷却 %s",RestText(r.cooldown_s).s);
    if(r.hours.days) strcat(b,"    限时段");
    if(r.hourly) snprintf(b+strlen(b),sizeof b-strlen(b),"    每小时最多 %u 次",r.hourly);
    label(p,24,37,708,b,ink,fits(b,&hc20,708)?&hc20:&hc16);
    label(p,740,37,174,"调度仍暂停",muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    if(r.hours.days) {
        snprintf(b,sizeof b,"%s    %s",HoursText(r.hours,live->zone).s,zone_name());
        label(p,24,64,690,b,muted,&hc16);
        resume_window=label(p,724,64,190,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    if(daily) {
        snprintf(b,sizeof b,"%s    %02u:%02u %s",WeekText(r,live->zone).s,local_minute(r.minute)/60,local_minute(r.minute)%60,zone_name());
        label(p,24,99,886,b,ink,&hc20);
        box(p,24,134,892,1,rule);
        label(p,24,176,890,calendar_blocked(r)?"定时记录故障 · 禁止启动":
              spent_plan(r,live->decision.state[resume_plan])?"已到期 · 不再触发":
              lost_slot(resume_plan)?slot_result(resume_plan):!live->network.synced || live->network.expired?"等待校时":"错过不补执行",
              calendar_blocked(r)?danger:ink,&hc18);
        resume_limit[0]=label(p,24,232,890,"",muted,&hc16);
        key(p,718,h-76,196,"返回核对",resume_back,true);
        return;
    }
    if(interval) {
        box(p,24,92,892,1,rule);
        label(p,24,132,280,"首次等待",muted,&hc18);
        label(p,310,132,296,RestText(r.interval_s).s,ink,&hc20);
        label(p,24,184,280,"组结束后等待",muted,&hc18);
        label(p,310,184,296,RestText(rest_after(r)).s,ink,&hc20);
        resume_limit[0]=label(p,24,239,890,"",muted,&hc16);
        label(p,24,h-54,674,r.hours.days?"时段外不计时，进入时段后重新等待":"联锁或限次解除后重新等待",muted,&hc18);
        key(p,718,h-76,196,"返回核对",resume_back,true);
        return;
    }
    label(p,50,92,182,"测点",muted,&hc16);
    label(p,245,92,196,r.reduction.code?"最近单次读数":"当前读数",muted,&hc16);
    label(p,458,92,210,"触发条件",clash.first && !clash.recovery?danger:muted,&hc16);
    label(p,694,92,220,"恢复条件",clash.recovery?danger:muted,&hc16);
    for(int j=0;j<r.count;j++) {
        const int y=138+j*60;
        const auto &c=r.when[j];
        const auto &f=lookup(c.protocol)->field[c.metric];
        box(p,24,y-29,892,1,rule);
        snprintf(b,sizeof b,"%d",j+1);
        label(p,24,y,22,b,muted,&hc16);
        snprintf(b,sizeof b,"%s  ·  地址 %u",f.title,c.address);
        label(p,50,y,189,b,ink,fits(b,&hc18,189)?&hc18:&hc16);
        resume_input[j]=label(p,245,y,206,"",ink,&hc18);
        for(int q=0;q<2;q++) {
            const auto *op=q?(c.op().low()?"≥":"≤"):c.op().symbol();
            snprintf(b,sizeof b,"%s %s %s",op,ReadingText(q?c.recover:c.trip).s,f.unit);
            const bool alert=(clash.first==j+1 || clash.second==j+1) && clash.recovery==bool(q);
            label(p,q?694:458,y,220,b,alert?danger:ink,fits(b,&hc18,220)?&hc18:&hc16);
        }
    }
    if(clash.first) snprintf(b,sizeof b,"第 %d、%d 项%s条件冲突  ·  禁止启动，请修改计划",
                            clash.first,clash.second,clash.recovery?"恢复":"触发");
    else snprintf(b,sizeof b,"%s%s%s%s",r.reduction.code?"恢复后重采 · ":"",
                  r.reduction.code?r.reduction.title():"",
                  r.reduction.legacy_mean()?"算法  ·  ":r.reduction.code?"  ·  ":"",
                  r.count>1?"先全部恢复，再判断触发":"先恢复，再判断触发");
    resume_limit[0]=label(p,24,h-76,687,"",muted,&hc16);
    label(p,24,h-39,687,b,clash.first?danger:muted,&hc18);
    key(p,718,h-76,196,"返回核对",resume_back,true);
}
// Read-only projection of the very same visits as Engine::evaluate.
// Durations include the off part of an intermittent command. The waiting
// column is only the additional space between two visits.
static void resume_actions(lv_obj_t *root,int i) {
    const auto &cfg=live->config;
    const auto &r=cfg.rules[i];
    const Schedule steps(cfg,r);
    const int pitch=steps.count==6?46:55;
    const int h=226+steps.count*pitch;
    auto p=modal(root,940,h);
    char b[130];
    snprintf(b,sizeof b,"计划 %02d   ·   %s",i+1,steps.count==1?"动作详情":r.sequence?"顺序执行":"同时启动");
    label(p,24,37,550,b,ink,&hc20);
    label(p,710,37,204,"调度仍暂停",muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    snprintf(b,sizeof b,"整组共 %s",WaitText(steps.total).s);
    label(p,24,79,236,b,ink,&hc18);
    snprintf(b,sizeof b,"启动前等待 %u 秒      结束后等待 %u 秒",r.lead_s,r.tail_s);
    label(p,261,79,650,b,muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    label(p,24,126,72,"动作编号",muted,&hc16);
    label(p,107,126,235,"端子与设备",muted,&hc16);
    label(p,349,126,115,"本步前等待",muted,&hc16);
    label(p,477,126,118,"动作时长",muted,&hc16);
    label(p,617,126,204,"运行方式",muted,&hc16);
    label(p,818,126,88,"占空比",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    for(int j=0;j<steps.count;j++) {
        int k=steps.id[j],y=170+j*pitch;
        const auto &a=cfg.commands[k];
        box(p,24,y-27,892,1,rule);
        snprintf(b,sizeof b,"%02d",k+1);
        label(p,24,y,70,b,ink,&hc18);
        snprintf(b,sizeof b,"%s   %s",ports[a.target-1],equipment(cfg.bindings[a.target-1]));
        label(p,107,y,235,b,ink,fits(b,&hc18,235)?&hc18:&hc16);
        snprintf(b,sizeof b,"%s",WaitText(r.before(j)).s);
        label(p,349,y,115,r.sequence && j?b:"—",muted,&hc18);
        auto length=WaitText(a.seconds);
        label(p,477,y,118,length.s,ink,fits(length.s,&hc18,118)?&hc18:&hc16);
        if(a.patterned()) {
            snprintf(b,sizeof b,"开 %s / 停 %s",WaitText(a.on_s).s,WaitText(a.off_s).s);
            if(!fits(b,&hc16,204)) snprintf(b,sizeof b,"开 %s / 停 %s",RestText(a.on_s).s,RestText(a.off_s).s);
        } else strcpy(b,"连续");
        label(p,617,y,204,b,ink,fits(b,&hc18,204)?&hc18:&hc16);
        snprintf(b,sizeof b,"%u%%",a.duty);
        label(p,818,y,88,a.target>4?b:"—",ink,&hc18,LV_TEXT_ALIGN_RIGHT);
    }
    key(p,718,h-71,196,"返回核对",resume_back,true);
}
static void resume_dialog(lv_obj_t *root) {
    if(changed_contact[0] || changed_contact[1]) {
        auto panel=modal(root,650,258);
        label(panel,26,36,595,"联锁接点已变化  ·  仍在暂停",danger,&hc20);
        label(panel,26,74,595,"原确认已失效，请重新核对",ink,&hc18);
        int row=0;
        for(int i=0;i<2;++i) if(changed_contact[i]) {
            auto level=[](uint8_t s){return (s&3)==3?"断开":(s&3)==2?"闭合":"未稳定";};
            char info[118];
            auto from=changed_contact[i],to=HoldIntent::status(*live,i);
            snprintf(info,sizeof info,"DI%d     %s    %s    %s%s",i+1,level(from),
                     (from&3)==(to&3)?"波动后仍为":"→",level(to),to>4?"    待复核":"");
            label(panel,26,111+34*row++,595,info,ink,&hc18);
        }
        key(panel,212,186,186,"重新核对",resume_recheck,false,sky);
        key(panel,414,186,210,"继续暂停",resume_cancel,true);
        return;
    }
    auto &cfg=live->config;
    if(resume_plan>=plans) {resume_actions(root,resume_plan-plans);return;}
    if(resume_plan>=0) {resume_thresholds(root,cfg.rules[resume_plan]);return;}
    int n=0;
    unsigned active=0;
    for(int i=0;i<plans;i++) {
        auto &r=cfg.rules[i];
        if(r.enabled) ++n;
        if(eligible_after_resume(i)) active|=1u<<i;
    }
    const bool review=live->review_object || live->hold.reason==Pause::configuration;
    const bool retry=live->hold.write==PauseWrite::failed && live->hold.requested==Pause::active;
    const int extra=review?(n==6?78:86):0;
    const int h=200+52*n+extra;
    auto p=modal(root,940,h);
    const auto reason=live->hold.reason;
    const char *head=reason==Pause::pins?"核对当前配置  ·  上次引脚异常":
                     reason==Pause::manual?"核对当前配置  ·  手动暂停":
                     reason==Pause::command?"核对当前配置  ·  动作核验异常":
                     reason==Pause::gap?"核对当前配置  ·  调度中断":
                     reason==Pause::unreadable?"核对当前配置  ·  停止记录异常":"核对当前配置";
    char pins[154];
    if(reason==Pause::pins) {
        snprintf(pins,sizeof pins,"%s%s",review?head:"恢复调度  ·  上次引脚异常",live->hold.previous_pins?"":" · 端子未知");
        static constexpr const char *names[]={" EN"," K1"," K2"," K3"," K4"," PWM1"," PWM2"};
        for(unsigned j=0;j<7;++j) if(live->hold.previous_pins&(1u<<j)) strcat(pins,names[j]);
        head=pins;
        label(p,retry?483:718,36,retry?187:196,live->pin_sample.current(live->now)==0?"当前输出电平正常":"请检查引脚",
              muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    const int heading_width=reason==Pause::pins?(retry?448:682):retry?650:890;
    label(p,24,36,heading_width,review || reason==Pause::pins?head:"恢复计划调度并解除试动暂停？",ink,
          fits(head,&hc20,heading_width)?&hc20:&hc16);
    if(retry) label(p,682,36,234,"上次恢复未确认 · 仍暂停",danger,&hc18,LV_TEXT_ALIGN_RIGHT);
    if(review) {
        char value[180];describe_review(value);
        const unsigned id=live->review_object,k=id%16;
        const bool cmd=id>=ConfigGate::command && id<ConfigGate::command+actions;
        const bool port=id>=ConfigGate::binding && id<ConfigGate::binding+channels;
        const bool contact=id==ConfigGate::contact || id==ConfigGate::contact+1;
        char relation[108]{},ids[40];
        if(cmd || port) {
            const int channel=port?int(k):int(cfg.commands[k].target)-1;
            const auto own=references(cfg,channel,cmd?int(k):-1).enabled&active;
            const auto linked=channel>=0?references(cfg,channel).enabled&active:0;
            if(n && !own) {
                if(cmd) snprintf(relation,sizeof relation,"动作 %02u 未被可执行计划引用",k+1);
                else snprintf(relation,sizeof relation,"%s 未被可执行计划引用",ports[k]);
            }
            if(channel>=0 && linked) {
                auto size=strlen(relation);
                snprintf(relation+size,sizeof relation-size,"%s%s 关联计划 %s",size?"  ·  ":"",ports[channel],numbers(ids,linked));
            }
        }
        label(p,24,79,108,"待核对项",muted,&hc16);
        int width=contact?410:*relation?392:790;
        if(!fits(value,&hc16,width) && cmd) {
            const auto &a=cfg.commands[k];
            if(a.target && a.target<=channels && a.patterned())
                snprintf(value,sizeof value,"动作 %02u    %s    %u%%    共 %u 秒    开 %u / 停 %u 秒",
                         k+1,ports[a.target-1],a.duty,a.seconds,a.on_s,a.off_s);
        }
        label(p,126,79,width,value,ink,fits(value,&hc18,width)?&hc18:&hc16);
        if(contact) {
            resume_contact_ready=live->tanks[k].state(live->now)==TankState::verify;
            resume_contact=label(p,540,79,resume_contact_ready?204:374,"",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
            if(resume_contact_ready) key(p,760,55,154,k?"复核 DI2":"复核 DI1",resume_verify,false,sky);
        }
        if(*relation) {
            if(!fits(relation,&hc16,388) && cmd && cfg.commands[k].target) {
                const int channel=int(cfg.commands[k].target)-1;
                const auto linked=references(cfg,channel).enabled&active;
                snprintf(relation,sizeof relation,"动作 %02u 未用 · %s 关联 %s",k+1,ports[channel],numbers(ids,linked));
            }
            label(p,526,79,388,relation,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
    }
    char impact[182];
    bool shared=false;
    for(int k=0;k<channels;k++) if(__builtin_popcount(active&references(cfg,k).enabled)>1) shared=true;
    if(review) {
        const bool contact=resume_contact!=nullptr;
        resume_scope=label(p,24,extra+33,890,"",ink,&hc18);
        snprintf(impact,sizeof impact,"%s%s%s",
                 shared?"同一端子同时触发仅执行编号小的计划    ":"",
                 contact && resume_contact_ready?"可先恢复，接点仍待复核    ":"",
                 n?"手动试动前需停用关联计划":"试动需手动启动");
        label(p,24,extra+61,890,impact,muted,&hc16);
    } else resume_scope=label(p,24,77,890,"",muted,&hc18);
    int row=0;
    for(int i=0;i<plans;i++) {
        auto &r=cfg.rules[i];
        if(!r.enabled) continue;
        int cy=122+extra+row++*52;
        char b[96];
        box(p,24,cy-25,892,1,rule);
        snprintf(b,sizeof b,"计划 %02d",i+1);
        label(p,24,*r.name?cy-10:cy,106,b,ink,&hc16);
        if(*r.name) label(p,24,cy+11,106,r.name,muted,&hc16);
        if(r.trigger==Trigger::daily)
            snprintf(b,sizeof b,"%s  %02u:%02u %s",WeekText(r,live->zone).s,local_minute(r.minute)/60,local_minute(r.minute)%60,zone_name());
        else if(r.trigger==Trigger::interval)
            snprintf(b,sizeof b,"首次等待 %s",RestText(r.interval_s).s);
        else if(r.count==1) {
            auto &c=r.when[0];
            auto &field=lookup(c.protocol)->field[c.metric];
            snprintf(b,sizeof b,"%s %s %s %s  ·  地址 %u",field.title,c.op().symbol(),ReadingText(c.trip).s,field.unit,c.address);
        } else multi_condition(b,sizeof b,r);
        const bool timer_detail=r.trigger==Trigger::interval;
        {
            if(r.count==1 && !fits(b,&hc16,255)) {
                const auto &c=r.when[0];
                snprintf(b,sizeof b,"%s  ·  地址 %u",lookup(c.protocol)->field[c.metric].title,c.address);
            }
            auto detail=box(p,140,cy-24,275,48,button,9,resume_conditions+i);
            label(detail,10,13,255,b,ink,&hc16);
            if(r.reduction.code) snprintf(b,sizeof b,"查看条件 · %s%s",r.reduction.title(),r.reduction.legacy_mean()?"算法":"");
            if(timer_detail) snprintf(b,sizeof b,"组后等 %s   查看限制",RestText(rest_after(r)).s);
            label(detail,10,34,254,timer_detail || r.reduction.code?b:r.trigger==Trigger::daily?"查看定时与限制":"查看触发和恢复条件",sky,&hc16);
        }
        resume_input[i]=label(p,680,cy-10,227,"",ink,&hc16);
        resume_limit[i]=label(p,680,cy+11,227,"",muted,&hc16);
        const Order path(r);
        const auto &first=cfg.commands[path.id[0]];
        const bool expand=path.count>1 || first.patterned() || r.bordered() || first.target>4;
        auto cell=expand?box(p,423,cy-24,246,48,button,9,resume_steps+i):p;
        const int x=expand?8:431,y=expand?24:cy;
        if(path.count==1) {
            const auto &a=first;
            snprintf(b,sizeof b,"动作 %02u · %s  %s",1u+__builtin_ctz(unsigned(r.mask)),ports[a.target-1],equipment(cfg.bindings[a.target-1]));
            if(!fits(b,&hc16,230)) snprintf(b,sizeof b,"动作%02u %s %s",1u+__builtin_ctz(unsigned(r.mask)),ports[a.target-1],equipment(cfg.bindings[a.target-1]));
            label(cell,x,y-10,230,b,expand?sky:ink,&hc16);
            if(a.patterned()) {
                snprintf(b,sizeof b,"共 %u 秒 · 开 %u / 停 %u 秒",a.seconds,a.on_s,a.off_s);
                if(!fits(b,&hc16,230)) snprintf(b,sizeof b,"%us · 开%us 停%us",a.seconds,a.on_s,a.off_s);
            } else snprintf(b,sizeof b,"运行 %u 秒",a.seconds);
        } else {
            b[0]=0;
            for(int k=0;k<path.count;k++)
                snprintf(b+strlen(b),sizeof b-strlen(b),"%s%s",k?(r.sequence?"→":" "):"",ports[cfg.commands[path.id[k]].target-1]);
            if(path.ambiguous(cfg) || !fits(b,&hc16,230)) {
                if(path.same_port(cfg)) snprintf(b,sizeof b,"%s · 动作 ",ports[cfg.commands[path.id[0]].target-1]);
                else strcpy(b,"动作 ");
                for(int k=0;k<path.count;k++)
                    snprintf(b+strlen(b),sizeof b-strlen(b),path.count<6?"%s%02d":"%s%d",k?"→":"",1+path.id[k]);
                if(!fits(b,&hc16,230)) {
                    strcpy(b,"动作 ");
                    for(int k=0;k<path.count;k++)
                        snprintf(b+strlen(b),sizeof b-strlen(b),"%s%d",k?"→":"",1+path.id[k]);
                }
            }
            const bool hint=fits(b,&hc16,152);
            label(cell,x,y-10,hint?152:230,b,hint?ink:sky,&hc16);
            if(hint) label(cell,x+158,y-10,72,"查看步骤",sky,&hc16,LV_TEXT_ALIGN_RIGHT);
            snprintf(b,sizeof b,r.sequence?"顺序共 %s":"同时启动 · 最长 %s",WaitText(longest_action(cfg,r)).s);
        }
        if(r.bordered() || r.pause_s || r.varied()) {
            unsigned idle=unsigned(r.lead_s)+r.tail_s;
            for(int j=1;j<path.count;++j) idle+=r.before(j);
            unsigned total=longest_action(cfg,r);
            snprintf(b,sizeof b,"共 %u 秒 · 含等待 %u 秒",total,idle);
            if(total>=60) {
                snprintf(b,sizeof b,"共 %s · 含等待 %s",WaitText(total).s,WaitText(idle).s);
                if(!fits(b,&hc16,230)) snprintf(b,sizeof b,"共 %s · 含等待 %s",RestText(total).s,RestText(idle).s);
            }
        }
        label(cell,x,y+11,230,b,expand?ink:muted,&hc16);
    }
    key(p,700,h-78,216,"继续暂停",resume_cancel,true);
    if(resume_notice) label(p,263,h-54,428,resume_notice,danger,&hc18,LV_TEXT_ALIGN_CENTER);
    else if(!review && n) {
        if(shared) label(p,263,h-66,428,"同一端子同时触发仅执行编号小的计划",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        label(p,263,shared?h-41:h-54,428,"手动试动前需停用关联计划",muted,&hc16,LV_TEXT_ALIGN_CENTER);
    }
    key(p,24,h-78,230,n?(retry?"重试恢复调度和试动":"恢复调度并解锁试动"):"解除试动暂停",resume_accept,false,ink);
}
static bool is_control() {return (st.tab==1 && st.section==3) || st.tab==3 || st.tab==4;}
#include "console_controls.inc"
static void list_header(lv_obj_t *root,const char *title,int x) {
    panel_io::caption_at(root,x,83,430,title,st.tab==1?plate::attach:plate::action,&hc20);
    label(root,615,83,378,"仅模拟 · 不下发动作",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
}
static void recovery_dialog(lv_obj_t *root) {
    auto p=modal(root,780,460);
    label(p,26,40,680,"配置记录不一致或不完整",danger,&hc20);
    label(p,26,82,725,"已暂停采集和自动计划。当前副本可能早于上次修改。",ink);
    const auto &c=live->config;
    char b[140];
    snprintf(b,sizeof(b),"串口    %lu bps",(unsigned long)c.baud);
    label(p,26,145,254,b,muted);
    strcpy(b,"");
    for(auto &s:c.sensors) if(s.protocol!=Protocol::none)
        snprintf(b+strlen(b),sizeof(b)-strlen(b),"%s%u",*b?"、":"",unsigned(s.address));
    label(p,292,145,108,"仪表地址",muted);
    const bool has_meter=*b;
    label(p,405,145,348,has_meter?b:"未接入",ink);
    int cmds=0,count=0;
    for(auto &a:c.commands) if(a.target) ++cmds;
    for(auto &r:c.rules) if(r.mask) ++count;
    snprintf(b,sizeof(b),"动作    %d 项",cmds);
    label(p,26,195,232,b,muted);
    *b=0;
    for(int j=0;j<channels;j++) if(c.bindings[j].load!=Load::unused)
        snprintf(b+strlen(b),sizeof(b)-strlen(b),"%s%s",*b?"、":"",ports[j]);
    label(p,292,195,108,"绑定端子",muted);
    label(p,405,195,348,*b?b:"未绑定",ink);
    box(p,26,245,728,1,rule);
    const char *result=has_meter?"采用后恢复采集":"副本中未接入仪表";
    if(count) snprintf(b,sizeof(b),"%s，%d 项计划保留并停用。",result,count);
    else snprintf(b,sizeof(b),"%s。副本中没有自动计划。",result);
    label(p,26,284,722,b,ink);
    const char *msg=live->pin_fault?"输出引脚异常，禁止写入":st.message?st.message:"可先查看接线与仪表，再从「自动计划」核对副本。";
    label(p,26,332,722,msg,live->pin_fault||st.message?danger:muted,&hc16);
    key(p,26,386,194,st.tab==4?"返回计划列表":"先查看配置",recover_back,true);
    if(live->recoverable && !live->pin_fault)
        key(p,496,386,258,st.submitting?"保存中":count?"采用副本并停用计划":has_meter?"采用副本并恢复采集":"采用副本",recover_use);
}
static bool saved_rule() {
    return st.tab==4 && st.message && !strcmp(st.message,"已保存") &&
           unsigned(st.item)<plans && live->config.rules[st.item].mask;
}
static void control_list(lv_obj_t *root) {
    char b[160];
    auto linked=origin_links();
    char who[30]{},other[48]{};
    if(st.origin) {
        if(st.origin<=channels) strcpy(who,ports[st.origin-1]);
        else snprintf(who,sizeof who,"动作 %02d",st.origin-channels);
        snprintf(other,sizeof other,"与 %s 无关",who);
    }
    const bool saved_plan=saved_rule();
    if(st.tab==1) {
        list_header(root,"B22 执行器",240);
        box(root,228,112,765,40,header_face);
        const int columns[]={240,322,453,549,698,864};
        const char *names[]={"端子","负载","接线","本路阻止条件","关联动作"};
        for(int i=0;i<5;i++) label(root,columns[i],132,columns[i+1]-columns[i],names[i],header_text,&hc16);
        for(int i=0;i<channels;i++) {
            int y=182+i*55;
            auto &a=live->config.bindings[i];
            panel_io::terminal(root,i,y,a.load);
            label(root,322,a.load!=Load::unused?y-11:y,129,equipment(a),a.load==Load::unused?muted:ink,a.name[0]?&hc20:&hc18);
            if(a.load!=Load::unused) label(root,322,y+11,129,a.name[0]?loads[int(a.load)]:"未命名",muted,&hc16);
            label(root,453,y,94,a.load==Load::unused?"—":contacts[int(a.contact)]);
            snprintf(b,sizeof b,"%s%s",guards[int(a.guard)],guarded_tank(a.guard)>=0?"或未知":"");
            label(root,549,y,144,a.load==Load::unused?"—":b,ink,&hc16);
            auto refs=references(live->config,i);
            char ids[40];
            int used=__builtin_popcount(refs.commands);
            if(!used && a.load!=Load::unused && !live->config_fault)
                label(root,698,y,166,"未建 → 动作配置",muted,&hc16);
            else if(used<=5) label(root,698,y,166,numbers(ids,refs.commands),refs.commands?ink:muted,&hc16);
            else {
                unsigned first=0;
                for(int j=0;j<actions && __builtin_popcount(first)<4;j++) first|=refs.commands&(1u<<j);
                label(root,698,y-11,166,numbers(ids,first),ink,&hc16);
                label(root,698,y+11,166,numbers(ids,refs.commands^first),ink,&hc16);
            }
            static const char *const bind_port[]={"绑定 K1","绑定 K2","绑定 K3","绑定 K4","绑定 PWM1","绑定 PWM2"};
            static_assert(sizeof(bind_port)/sizeof(*bind_port)==channels);
            if(!live->config_fault) key(root,868,y-24,125,a.load==Load::unused?bind_port[i]:refs.enabled?"查看关联":refs.commands?"关联与编辑":"编辑",bind_id+i,false,sky);
        }
    } else if(st.tab==3) {
        list_header(root,"单项动作",24);
        int bound=0;
        for(auto &a:live->config.bindings) if(a.load!=Load::unused) ++bound;
        if(!bound) {
            label(root,180,220,664,"请先绑定执行器",ink,&hc20,LV_TEXT_ALIGN_CENTER);
            key(root,410,276,204,"执行器接入",side+3,true);
            return;
        }
        for(int i=0;i<actions;i++) {
            auto &a=live->config.commands[i];
            int x=22+(i/4)*499,y=122+(i%4)*90;
            auto card=box(root,x,y,479,78,panel,0);
            const unsigned mark=a.target?unsigned(live->config.bindings[a.target-1].load):0;
            lv_obj_add_event_cb(card,panel_io::id_panel,LV_EVENT_DRAW_MAIN_END,panel_io::arg(mark));
            snprintf(b,sizeof(b),"%02d",i+1);
            const bool related=in_scope(linked,3,i);
            label(card,0,24,48,b,a.target?bg:ink,&lv_font_montserrat_28,LV_TEXT_ALIGN_CENTER);
            if(a.target) {
                auto &binding=live->config.bindings[a.target-1];
                int ch=a.target-1;
                if(ch<4) snprintf(b,sizeof(b),"%s  %s   /   %s",ports[ch],loads[int(binding.load)],
                    binding.contact==Contact::nc?"常闭锁定":a.patterned()?"间歇运行":"连续运行");
                else snprintf(b,sizeof(b),"%s  %s   /   %u%%",ports[ch],loads[int(binding.load)],a.duty);
                bool detailed=a.patterned() || binding.name[0];
                if(binding.name[0]) snprintf(b,sizeof b,"%s  %s",ports[ch],binding.name);
                label(card,56,detailed?15:23,199,b,binding.contact==Contact::nc?danger:ink,binding.name[0]?&hc16:&hc18);
                if(binding.name[0] && !a.patterned()) {
                    snprintf(b,sizeof b,"%s   /   %s",loads[int(binding.load)],binding.contact==Contact::nc?"常闭锁定":"连续运行");
                    if(ch>=4) snprintf(b,sizeof b,"%s   /   PWM %u%%",loads[int(binding.load)],a.duty);
                    label(card,56,39,190,b,binding.contact==Contact::nc?danger:muted,&hc16);
                }
                auto g=binding.guard;
                char condition[36]="无单独联锁";
                if(g>Guard::none) snprintf(condition,sizeof(condition),"%s阻止",guards[int(g)]);
                if(binding.contact==Contact::nc) snprintf(b,sizeof(b),"%u 秒   仅登记",a.seconds);
                else if(a.patterned()) {
                    snprintf(b,sizeof b,"开 %u 秒 / 停 %u 秒",a.on_s,a.off_s);
                    label(card,56,39,193,b,ink,&hc16);
                    snprintf(b,sizeof b,"总 %u 秒  %s",a.seconds,condition);
                }
                else snprintf(b,sizeof(b),"%u 秒   %s",a.seconds,condition);
                label(card,56,detailed?63:56,204,b,muted,&hc16);
                if(!related) label(card,300,39,162,other,muted,&hc16,LV_TEXT_ALIGN_CENTER);
                else if(!st.origin) key(card,262,15,82,binding.contact==Contact::nc?"查看":"试验",try_action+i);
            } else label(card,65,39,230,"空闲",muted,&hc16);
            if(related && !live->config_fault) {
                const bool locked=references(live->config,-1,i).enabled;
                if(st.origin) {
                    snprintf(b,sizeof b,"编辑动作 %02d",i+1);
                    key(card,298,15,164,locked?"查看关联":b,command_id+i,false,sky);
                } else key(card,352,15,110,!a.target?"新建":locked?"查看关联":"编辑",command_id+i,false,sky);
            }
        }
    } else {
        plan_title=panel_io::caption_at(root,23,82,400,"",plate::calendar,&hc20);
        plate::with_icon(key(root,446,57,160,"判断记录",log_open,false,ink),plate::table);
        for(int i=0;i<plans;i++) if(live->config.rules[i].mask && in_scope(linked,4,i)) {
            plate::with_icon(key(root,621,57,146,"推演计划",lab_open,false,ink),plate::scope);break;
        }
        bool enabled=false;
        for(auto &r:live->config.rules) enabled|=r.enabled!=0;
        const bool prior_stop=live->hold.reason==Pause::pins && !live->config_fault;
        if(live->pin_fault || prior_stop) pin_link(root);
        else if(live->recoverable) key(root,815,57,179,"核对副本",recover_open,true);
        if(!live->config_fault && !live->pin_fault && !prior_stop && (enabled || live->decision.stopped || live->firmware.signed_update)) {
            const bool writing=live->hold.write==PauseWrite::pending;
            auto stop=box(root,797,57,197,48,writing?bg:live->decision.stopped && live->hold.write!=PauseWrite::failed?ink:button,11,writing?0:stop_all);
            stop_label=label(stop,0,24,197,"",danger,&hc18,LV_TEXT_ALIGN_CENTER);
        }
        for(const auto &r:live->config.rules) if(r.hours.days) {
            snprintf(b,sizeof(b),"工作时段  ·  %s",zone_name());
            label(root,143,116,350,b,muted,&hc16);
            break;
        }
        int used=0;
        for(auto &a:live->config.commands) if(a.target) ++used;
        if(!used) {
            label(root,178,225,668,"还没有可用动作",ink,&hc20,LV_TEXT_ALIGN_CENTER);
            key(root,410,280,204,"配置动作",nav+3,true);
            return;
        }
        for(int i=0;i<plans;i++) {
            auto &r=live->config.rules[i];
            int y=162+i*57;
            auto lane=box(root,13,y-25,844,51,panel);
            lv_obj_add_event_cb(lane,panel_io::trigger,LV_EVENT_DRAW_MAIN_END,panel_io::arg(unsigned(r.trigger)));
            snprintf(b,sizeof(b),"计划 %02d",i+1);
            label(root,40,r.mask?y-11:y,99,*r.name?r.name:b,ink,*r.name?&hc16:&hc18);
            if(r.mask) activity[i]=label(root,40,y+12,99,r.enabled?"已启用":"已停用",
                             r.enabled && !live->decision.stopped?sky:muted,&hc16);
            if(r.trigger==Trigger::daily) snprintf(b,sizeof(b),"%s  %02u:%02u %s",WeekText(r,live->zone).s,local_minute(r.minute)/60,local_minute(r.minute)%60,zone_name());
            else if(r.trigger==Trigger::interval) {
                if(r.cooldown_s>r.interval_s)
                    snprintf(b,sizeof b,"首次等 %s · 结束后等 %s",RestText(r.interval_s).s,RestText(rest_after(r)).s);
                else snprintf(b,sizeof b,"每次等待  %s",RestText(r.interval_s).s);
            }
            else if(r.count==1) {
                auto &c=r.when[0];
                auto &f=lookup(c.protocol)->field[c.metric];
                snprintf(b,sizeof(b),"%s %s %s %s  ·  地址 %u",f.title,c.op().symbol(),ReadingText(c.trip).s,f.unit,c.address);
            } else if(r.count) multi_condition(b,sizeof b,r);
            else if(live->config_fault && st.uncertain_plan==i+1) strcpy(b,"保存未确认");
            else snprintf(b,sizeof(b),"未创建");
            if(r.reduction.code && r.hours.days) snprintf(b,sizeof b,"%u 项 · %s · %s",r.count,triggers[int(r.trigger)],r.reduction.title());
            const bool affected=live->config_fault && st.uncertain_plan==i+1;
            label(root,143,(r.hours.days || r.reduction.code)?y-11:y,287,b,affected?danger:r.mask?ink:muted,&hc16);
            if(affected && !r.mask) label(root,440,y,407,live->stable_stop()?"重启后核对 · 调度暂停":"需重启核对 · 可能自动运行",danger,&hc16);
            if(r.reduction.code && !r.hours.days) {
                snprintf(b,sizeof b,"%s%s",r.reduction.title(),r.reduction.legacy_mean()?"算法":"");
                label(root,143,y+12,287,b,muted,&hc16);
            }
            if(r.hours.days) {
                label(root,143,y+12,287,HoursText(r.hours,live->zone).s,muted,&hc16);
            }
            if(r.mask) {
                if(Order(r).count==1 && r.bordered()) {
                    const auto j=__builtin_ctz(unsigned(r.mask));
                    const auto &a=live->config.commands[j];
                    const auto &binding=live->config.bindings[a.target-1];
                    snprintf(b,sizeof b,"动作 %02d · %s  %s",j+1,ports[a.target-1],equipment(binding));
                    if(!fits(b,&hc16,216)) snprintf(b,sizeof b,"%02d · %s  %s",j+1,ports[a.target-1],equipment(binding));
                    label(root,434,y-11,216,b,ink,&hc16);
                    snprintf(b,sizeof b,"整组 %u 秒 · 含等待 %u 秒",longest_action(live->config,r),r.lead_s+r.tail_s);
                    if(a.patterned() || !fits(b,&hc16,216))
                        snprintf(b,sizeof b,"%s %u 秒 · 等待 %u 秒",a.patterned()?"间歇":"运行",a.seconds,r.lead_s+r.tail_s);
                    label(root,434,y+12,216,b,muted,&hc16);
                } else if(Order(r).count==1 && live->config.bindings[live->config.commands[__builtin_ctz(unsigned(r.mask))].target-1].name[0]) {
                    auto &a=live->config.commands[__builtin_ctz(unsigned(r.mask))];
                    snprintf(b,sizeof b,"%s  %s",ports[a.target-1],live->config.bindings[a.target-1].name);
                    label(root,434,y-11,216,b,ink,&hc16);
                    snprintf(b,sizeof b,"动作 %02d · %s%u 秒",__builtin_ctz(unsigned(r.mask))+1,a.patterned()?"间歇 ":"",a.seconds);
                    label(root,434,y+12,216,b,muted,&hc16);
                } else if(Order(r).repeats_one()) {
                    const Schedule steps(live->config,r);
                    const auto &a=live->config.commands[steps.id[0]];
                    const auto &binding=live->config.bindings[a.target-1];
                    snprintf(b,sizeof b,"%s  %s",ports[a.target-1],equipment(binding));
                    label(root,434,y-11,216,b,ink,&hc16);
                    snprintf(b,sizeof b,"动作%02d × %d · 共 %u 秒",steps.id[0]+1,steps.count,steps.total);
                    label(root,434,y+12,216,b,muted,&hc16);
                } else if(r.visits && Order(r).same_port(live->config)) {
                    const Schedule steps(live->config,r);
                    auto port=ports[live->config.commands[steps.id[0]].target-1];
                    snprintf(b,sizeof b,"%s   %d 步 · 共 %u 秒",port,steps.count,steps.total);
                    label(root,434,y-11,216,b,ink,&hc16);
                    strcpy(b,"动作 ");
                    for(int k=0;k<steps.count;k++)
                        snprintf(b+strlen(b),sizeof b-strlen(b),steps.count<6?"%s%02d":"%s%d",k?(steps.count<=3?" → ":"→"):"",steps.id[k]+1);
                    label(root,434,y+12,216,b,muted,&hc16);
                } else if(r.visits && Order(r).ambiguous(live->config)) {
                    const Order steps(r);
                    b[0]=0;
                    for(int n=0;n<steps.count;++n)
                        snprintf(b+strlen(b),sizeof b-strlen(b),"%s%s",n?"→":"",ports[live->config.commands[steps.id[n]].target-1]);
                    if(!fits(b,&hc16,214)) snprintf(b,sizeof b,"%d 步 · 共 %u 秒",steps.count,Schedule(live->config,r).total);
                    label(root,434,y-11,216,b,ink,&hc16);
                    strcpy(b,"动作 ");
                    for(int n=0;n<steps.count;n++)
                        snprintf(b+strlen(b),sizeof b-strlen(b),steps.count<6?"%s%02d":"%s%d",n?"→":"",steps.id[n]+1);
                    label(root,434,y+12,216,b,muted,&hc16);
                } else if(r.sequence || Order(r).count>1) {
                    const Order path(r);
                    for(int n=0;n<path.count;++n) {
                        if(n%3==0) b[0]=0;
                        int channel=live->config.commands[path.id[n]].target-1;
                        snprintf(b+strlen(b),sizeof(b)-strlen(b),"%s%s",r.sequence?(n?"→":""):(n%3?"、":n?"":"同时  "),ports[channel]);
                        if(n==2 || n==path.count-1) {
                            lv_point_t pad{};
                            if(!r.sequence && n>=3) lv_text_get_size(&pad,"同时  ",&hc16,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
                            label(root,434+pad.x,y+(path.count<=3?0:n==2?-11:11),216-pad.x,b,muted,&hc16);
                        }
                    }
                } else {
                    summary(b,sizeof(b),live->config,r);
                    if(fits(b,&hc16,216)) label(root,434,y,216,b,muted,&hc16);
                    else {
                        auto j=__builtin_ctz(unsigned(r.mask));
                        auto &a=live->config.commands[j];
                        snprintf(b,sizeof b,"动作 %02d · %s  %s",j+1,ports[a.target-1],equipment(live->config.bindings[a.target-1]));
                        label(root,434,y-11,216,b,ink,&hc16);
                        snprintf(b,sizeof b,"%s %u 秒",a.patterned()?"间歇":"运行",a.seconds);
                        label(root,434,y+12,216,b,muted,&hc16);
                    }
                }
                bool saved_here=saved_plan && i==st.item;
                if(saved_here) {
                    if(st.prior_address && st.intended_address) snprintf(b,sizeof b,"已保存 · 原表 %u 仍接入",st.prior_address);
                    else strcpy(b,live->release_failed?"已保存 · 暂停未解除":"已保存");
                    label(root,655,r.enabled?y+12:y,205,b,muted,&hc16);
                }
                outcomes[i]=label(root,655,saved_here?y-11:y,205,"",muted,&hc16);
            }
            if(!in_scope(linked,4,i)) {
                if(r.mask) label(root,865,y,129,other,muted,&hc16,LV_TEXT_ALIGN_CENTER);
            } else if(can_edit_link(linked,4,i) && (r.mask || !live->config_fault || st.uncertain_plan==i+1)) {
                const bool pending=!live->config_fault && (linked.enabled&(1u<<i));
                snprintf(b,sizeof b,"编辑计划 %02d",i+1);
                bool revisit=!st.origin && !r.enabled && (st.paused_by_period&(1u<<i));
                key(root,865,y-24,129,live->config_fault?"查看":pending?b:revisit?"核对并编辑":r.mask?"编辑":"新建",rule_id+i,
                    pending && !(linked.enabled&((1u<<i)-1)),sky);
            }
        }
    }
    if((saved_plan || (st.origin && st.message && (st.message==st.saved_text || !strcmp(st.message,"已保存")))) &&
       live->interrupted) {
        char ids[40],receipt[108];
        snprintf(receipt,sizeof receipt,"已中断计划 %s 的本轮动作",numbers(ids,live->interrupted));
        label(root,24,st.origin?477:505,710,receipt,ink,&hc16);
    }
    if(st.origin) {
        char ids[40];
        const char *message=!saved_plan && st.message?st.message:"";
        if(st.tab==3)
            snprintf(b,sizeof b,"%s  %s  ·  关联动作  %s",message,who,numbers(ids,linked.commands));
        else if(linked.enabled)
            snprintf(b,sizeof b,"%s  %s %s 前，还需停用计划  %s",message,st.origin<=channels?"改绑":"修改",who,numbers(ids,linked.enabled));
        else snprintf(b,sizeof b,"%s  %s 当前没有启用的关联计划",message,who);
        label(root,24,505,745,b,ink,&hc18);
        snprintf(b,sizeof(b),"返回 %s",who);
        key(root,794,481,200,b,back_links,st.tab==4 && !linked.enabled,sky);
    } else if(!saved_plan && st.message) label(root,st.tab==1?240:24,506,710,st.message,ink,&hc16);
}
static int64_t resumed_until;
static lv_obj_t *binding_input;
static void refresh_control() {
    if(st.tab==1 && st.section==3 && st.mode==1 && binding_input) {
        const auto guard=st.draft.bindings[st.item].guard;
        const int di=guarded_tank(guard);
        if(di<0) return;
        const int level=live->levels[di];
        const bool stale=live->pin_sample.current(live->now)<0;
        const bool pending=live->tanks[di].pending() || held_for_tank(guard,live->decision.verify);
        const char *state=stale?"读回未知":level<0?"未稳定":level?"断开":"闭合";
        const bool blocked=stale || level<0 || pending || level==(stops_open(guard)?1:0);
        char line[80];
        snprintf(line,sizeof line,"当前 DI%d %s%s",di+1,state,pending?" · 待复核":"");
        text(binding_input,line,blocked?danger:ink);
        return;
    }
    if(st.tab!=4 || st.mode) return;
    auto &v=live->decision;
    int running=0,enabled=0,expired_count=0;
    for(int i=0;i<plans;i++) {
        auto &r=live->config.rules[i];
        if(spent_plan(r,v.state[i])) ++expired_count;
        else if(r.enabled) ++enabled;
    }
    for(auto d:v.state) if(d==Decision::running) ++running;
    char title[80];
    if(live->now<resumed_until) snprintf(title,sizeof title,"模拟已恢复 · 当前执行 %d 项",running);
    else if(!enabled) strcpy(title,expired_count?"自动计划   /   启用项均已到期":"自动计划   /   暂无启用的计划");
    else snprintf(title,sizeof title,"自动计划   /   启用 %d 项 · 执行 %d 项",enabled,running);
    auto &h=live->hold;
    const char *pause=live->stop_read==Display::StopRead::additional?
        (h.reason==Pause::pins?"未恢复 · 检出上次引脚异常":"未恢复 · 请核对新增停机项"):
        live->review_object && h.reason==Pause::manual?"配置待核对 · 手动暂停":
        h.reason==Pause::configuration?"配置待核对 · 调度暂停":h.reason==Pause::command?"动作核验异常 · 模拟已停止":
        h.reason==Pause::gap?"调度中断 · 全部模拟已停止":
        h.reason==Pause::pins?"上次引脚异常 · 模拟已停止":
        h.reason==Pause::unreadable?"停止状态未知 · 模拟已停止":"调度已暂停 · 手动试动已锁定";
    bool saving=h.write==PauseWrite::pending,failed=h.write==PauseWrite::failed;
    text(plan_title,live->pin_fault && failed?"引脚异常 · 停止记录未确认":live->pin_fault?(live->pin_sample.current(live->now)>0?"输出引脚异常 · 模拟已停止":"引脚故障锁定 · 模拟已停止"):live->recoverable?"旧配置 · 计划已停用":live->config_fault?"配置未确认 · 模拟锁定":
         failed?(h.requested==Pause::active?"恢复未确认 · 模拟仍停止":"本次已停止 · 重启后状态未确认"):
         v.stopped?pause:title,failed || live->pin_fault || live->config_fault || (h.reason==Pause::gap || h.reason==Pause::pins || h.reason==Pause::command || h.reason==Pause::configuration)?danger:ink);
    bool maintenance=live->firmware.signed_update && !enabled && !expired_count;
    text(stop_label,saving?(h.requested==Pause::active?"正在恢复":"正在保存停止状态"):
         failed?(h.requested==Pause::active?"重试恢复":"重试保存停止状态"):
         (live->review_object || h.reason==Pause::configuration)?"查看核对项":maintenance?(v.stopped?"恢复调度":"暂停调度"):v.stopped?"核对与恢复":pause_caption,
         saving?muted:failed?sky:v.stopped?bg:danger);
    for(int i=0;i<plans;i++) {
        auto d=v.state[i];
        char cause[88]{};auto &r=live->config.rules[i];
        bool expired=spent_plan(r,d);
        if(activity[i]) {
            auto state=expired?"已到期":!r.enabled?"已停用":v.stopped && !live->pin_fault?"已暂停":"已启用";
            char named[36];snprintf(named,sizeof named,"%02d · %s",i+1,state);
            text(activity[i],*r.name?named:state,!expired && r.enabled && !v.stopped?ink:muted);
        }
        if(expired) {
            const PlanLocks lock(r);
            if(lock.protected_s && lock.protected_s<=69135)
                snprintf(cause,sizeof cause,"通道保护 %s",RestText(lock.protected_s).s);
            text(outcomes[i],cause[0]?cause:"不会再次触发",muted);continue;
        }
        if(!r.enabled) {
            const bool affected=!st.origin && !live->config_fault && (st.paused_by_period&(1u<<i));
            text(outcomes[i],affected?"调整采样时停用":"",affected?ink:muted);continue;
        }
        if(v.stopped) {
            text(outcomes[i],live->pin_fault?"故障锁定 · 禁止执行":"调度暂停 · 不执行",
                r.enabled && live->pin_fault?danger:muted);
            continue;
        }
        if(live->pin_sample.current(live->now)<0) {
            text(outcomes[i],"状态未知 · 读回超时",danger);
            continue;
        }
        if((d==Decision::ready || (d==Decision::clock && r.once_day)) && lost_slot(i)) {
            text(outcomes[i],slot_result(i),muted);continue;
        }
        if(d==Decision::running && (r.sequence || v.resting)) {
            const Order steps(r);
            unsigned on=0,rest=0;
            if(r.sequence) strcpy(cause,"步间等待");
            for(int n=0;n<steps.count;n++) {
                int k=live->config.commands[steps.id[n]].target-1;
                bool gap=v.resting&(1u<<k);
                on+=v.duty[k]!=0;rest+=gap;
                if(r.sequence && (!r.visits || v.step[i]==n+1) && (v.duty[k] || gap)) snprintf(cause,sizeof(cause),"第 %d 步 · %s %s",n+1,ports[k],gap?"间歇停顿":"模拟中");
            }
            if(!r.sequence && rest) {
                if(on) snprintf(cause,sizeof cause,"%u 路模拟中 · %u 路停顿",on,rest);
                else strcpy(cause,"间歇停顿 · 无输出");
            }
        }
        if(v.before_left[i]) snprintf(cause,sizeof cause,"开始前等待 %u 秒",v.before_left[i]);
        if(v.after_left[i]) snprintf(cause,sizeof cause,"结束后等待 %u 秒",v.after_left[i]);
        if(d==Decision::waiting && alarm_band(r)) {
            const BandText band(r);
            snprintf(cause,sizeof cause,"等待回到 %s",band.range);
            if(!fits(cause,&hc16,203)) cause[0]=0;
        }
        if(d==Decision::collecting) {
            if(!r.reduction.code) strcpy(cause,"等待下一次采样");
            else snprintf(cause,sizeof cause,"收集读数  %u / %u",v.gathered[i],r.reduction.count());
        }
        if(v.interval_left[i]) snprintf(cause,sizeof(cause),r.lead_s?"下组剩余 %s":"剩余 %s",RestText(v.interval_left[i]).s);
        if(d==Decision::limited) snprintf(cause,sizeof(cause),"限次 · 还需等 %s",RestText(v.limit_wait[i]).s);
        if((d==Decision::outside || d==Decision::clock) && v.limit_wait[i])
            snprintf(cause,sizeof cause,"%s · 限次 %s",describe(d),RestText(v.limit_wait[i]).s);
        if(d==Decision::ready && v.qualifying[i])
            snprintf(cause,sizeof(cause),"持续达标 %u / %u 秒",unsigned(r.sustain_s-v.qualifying[i]),unsigned(r.sustain_s));
        if((d==Decision::cooldown || ((d==Decision::ready || d==Decision::waiting) && !cause[0])) && !v.interval_left[i]) {
            int channel=-1;
            int64_t until=live->now;
            for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
                int k=live->config.commands[j].target-1;
                if(k>=0 && k<channels && live->protected_until[k]>until) {
                    channel=k;
                    until=live->protected_until[k];
                }
            }
            if(channel>=0 && live->now>=0 && until-live->now<=69135000) {
                const unsigned left=unsigned((until-live->now+999)/1000);
                const int from=live->cooling_from[channel];
                const char *kind=r.tail_s?"保护":"冷却";
                if(from && from!=i+1)
                    snprintf(cause,sizeof cause,"计划 %02d 后 %s %s %u 秒",from,ports[channel],kind,left);
                if(!cause[0] || !fits(cause,&hc16,203))
                    snprintf(cause,sizeof cause,"%s %s %u 秒",ports[channel],kind,left);
            } else if(d==Decision::cooldown && r.tail_s) strcpy(cause,"通道保护中");
        }
        if(v.boot_wait[i] && d==Decision::cooldown)
            snprintf(cause,sizeof(cause),r.tail_s?"重启保护 %s":"重启冷却 %s",WaitText(v.boot_wait[i]).s);
        if(d==Decision::interlock) {
            const PlanLocks lock(r);
            if(lock.di[0] && lock.di[1]) strcpy(cause,"DI1、DI2 · 整组禁启");
            else if(auto why=lock.first()) {
                const Order path(r);
                if(path.count>1) snprintf(cause,sizeof cause,"%s · 整组禁止启动",why);
                else snprintf(cause,sizeof cause,"%s · 禁止 %s",why,ports[live->config.commands[path.id[0]].target-1]);
            }
        }
        text(outcomes[i],cause[0]?cause:describe(d),d==Decision::running?ink:
             d==Decision::invalid || d==Decision::contradiction || d==Decision::occupied || d==Decision::interlock || d==Decision::calendar || d==Decision::skipped?danger:muted);
    }
}
static void binding_editor(lv_obj_t *root) {
    auto &a=st.draft.bindings[st.item];
    char b[100];snprintf(b,sizeof(b),"绑定 %s    /    GPIO %d",ports[st.item],
        st.item<4?board::relay_n[st.item]:board::pwm[st.item-4]);
    list_header(root,b,240);
    label(root,240,150,135,"设备类型",ink,&hc20);
    for(int i=1;i<=5;i++) panel_io::device(key(root,377+(i-1)*124,126,116,loads[i],load_id+i,int(a.load)==i),i);
    if(st.item<4) {
        label(root,240,225,135,"继电器触点",ink);
        for(int i=1;i<=2;i++) key(root,377+(i-1)*155,201,146,contacts[i],contact_id+i,int(a.contact)==i);
        if(a.contact==Contact::nc) label(root,703,225,291,"常闭接法仅登记，禁止启动",danger,&hc16);
    } else panel_io::caption_at(root,240,225,660,"PWM 逻辑输出",plate::pwm);
    label(root,240,361,130,"执行器名称",ink);
    key(root,377,337,228,a.name[0]?a.name:"添加名称",field_name_id,false,sky,&hc20);
    label(root,240,302,130,"本路阻止条件",ink);
    for(int i=1;i<=5;i++) key(root,377+(i-1)*124,278,116,guards[i],guard_id+i,int(a.guard)==i);
    if(a.guard>=Guard::d1_open) {
        snprintf(b,sizeof(b),"%s或电平未稳定时，阻止本通道动作",guards[int(a.guard)]);
        label(root,622,348,375,b,muted,&hc16);
        binding_input=label(root,622,376,375,"",ink,&hc18);
    }
}
static const char *pattern_problem(const Command &a) {
    if(!a.on_s || !a.off_s) return "请输入每次开启和停顿的秒数";
    if(a.cycle()>3600) return "每次开启和停顿合计不能超过 3600 秒";
    if(!a.seconds) return "请输入总时长";
    if(a.seconds<=a.cycle()) return "总时长须大于一个周期，只开一次可选连续运行";
    return nullptr;
}
static void command_editor(lv_obj_t *root) {
    auto &a=st.draft.commands[st.item];
    char b[160];snprintf(b,sizeof(b),"动作 %02d",st.item+1);
    list_header(root,b,24);
    panel_io::caption_at(root,24,146,157,"执行器",plate::attach);
    int n=0;
    for(int i=0;i<channels;i++) {
        auto &c=st.draft.bindings[i];
        if(c.load==Load::unused) continue;
        snprintf(b,sizeof(b),"%s  %s",ports[i],equipment(c));
        auto target=key(root,188+(n%4)*201,122+(n/4)*59,191,b,choose_channel+i,a.target==i+1,ink,c.name[0]?&hc16:&hc18);
        panel_io::device(target,unsigned(c.load));
        ++n;
    }
    if(!a.target) return;
    auto &c=st.draft.bindings[a.target-1];
    panel_io::caption_at(root,24,287,158,pattern_mode?"总时长":"持续时间",plate::clock);
    if(a.seconds) snprintf(b,sizeof(b),"%u 秒",a.seconds);else strcpy(b,"输入秒数");
    key(root,188,263,191,b,seconds_id,false,sky);
    if(a.target>4) {
        panel_io::caption_at(root,460,287,140,"占空比",plate::pwm);
        if(a.duty) snprintf(b,sizeof(b),"%u %%",a.duty);else strcpy(b,"输入百分比");
        key(root,602,263,189,b,duty_id,false,sky);
    }
    if(a.target<=4 && c.contact==Contact::no) {
        label(root,420,287,89,"方式",muted);
        panel_io::device(key(root,505,263,161,"连续运行",continuous_id,!pattern_mode),panel_io::steady);
        plate::with_icon(key(root,678,263,161,"间歇运行",pattern_id,pattern_mode),plate::pwm);
        if(pattern_mode) {
            label(root,24,355,158,"每次开启",muted);
            snprintf(b,sizeof b,"%u 秒",a.on_s);
            key(root,188,331,191,a.on_s?b:"输入秒数",on_id,false,sky);
            label(root,420,355,88,"停顿",muted);
            snprintf(b,sizeof b,"%u 秒",a.off_s);
            key(root,505,331,161,a.off_s?b:"输入秒数",off_id,false,sky);
            snprintf(b,sizeof b,"常开 NO   /   %s%s",guards[int(c.guard)],c.guard>Guard::none?"时阻止":"");
            label(root,684,355,309,b,muted,&hc16);
            const char *why=pattern_problem(a);
            if(!why) {
                snprintf(b,sizeof b,"每 %u 秒一次    /    开启 %u 次    /    最后一次 %u 秒    /    累计开启 %u 秒",
                         a.cycle(),a.starts(),a.last_on(),a.active_seconds());
            }
            label(root,24,398,965,why?why:b,why?muted:sky,&hc16);
            return;
        }
    }
    snprintf(b,sizeof(b),"接线    %s       阻止条件    %s",contacts[int(c.contact)],guards[int(c.guard)]);
    if(c.contact==Contact::nc) strcpy(b,"常闭 NC    /    仅登记，禁止启动");
    label(root,188,359,804,b,c.contact==Contact::nc?danger:muted);
}
static void plan_editor(lv_obj_t *root) {
    auto &r=st.draft.rules[st.item];
    char b[150];
    auto edit_name=box(root,24,58,205,48,ink,0,plan_name_id);
    snprintf(b,sizeof b,*r.name?"%02d   %s":"计划 %02d   命名",st.item+1,r.name);
    const bool renamed=strcmp(live->config.rules[st.item].name,r.name)!=0;
    label(edit_name,12,renamed?14:24,159,b,bg,*r.name?&hc16:&hc18);
    if(renamed) label(edit_name,12,35,159,"名称未保存",st.night?0x8d210b:0xffb79e,&hc16);
    label(edit_name,170,24,31,LV_SYMBOL_EDIT,bg,&lv_font_montserrat_16);
    const bool threshold=r.trigger==Trigger::all || r.trigger==Trigger::any;
    if(threshold) {
        auto pick=box(root,239,58,130,48,button,11,reduce_open);
        label(pick,8,13,114,"取值方式",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        label(pick,6,34,118,r.reduction.title(),sky,&hc16,LV_TEXT_ALIGN_CENTER);
    }
    if(r.trigger!=Trigger::daily) {
        snprintf(b,sizeof(b),"%s   %s",HoursText(r.hours,live->zone).s,r.hours.days?zone_name():"");
        key(root,threshold?379:239,58,threshold?371:511,b,hours_open,false,sky,threshold && r.hours.days?&hc16:&hc18);
    }
    auto sw=box(root,760,58,232,48,button,12,enable_id);
    if(!r.enabled && live->config.rules[st.item].enabled) {
        label(sw,12,13,139,"当前仍启用",danger,&hc16);
        label(sw,12,35,139,"保存后停用",ink,&hc16);
        label(sw,165,24,60,"撤销",sky,&hc16);
    } else if(r.enabled && !live->config.rules[st.item].enabled) {
        label(sw,12,13,139,"当前未启用",muted,&hc16);
        label(sw,12,35,139,"保存后启用",ink,&hc16);
        label(sw,165,24,60,"撤销",sky,&hc16);
    } else label(sw,12,24,155,"保存后启用",r.enabled?ink:muted);
    if(r.enabled==live->config.rules[st.item].enabled) {
        auto track=box(sw,157,10,58,28,r.enabled?sky:0x696969,14);
        box(track,r.enabled?33:3,3,22,22,bg,11);
    }
    const auto source_mark=r.trigger==Trigger::daily?plate::calendar:r.trigger==Trigger::interval?plate::clock:plate::scope;
    panel_io::caption_at(root,24,146,150,"触发方式",source_mark);
    for(int i=1;i<=4;i++) key(root,184+(i-1)*116,122,108,triggers[i],choose_trigger+i,r.trigger==Trigger(i) && !r.once_day);
    key(root,648,122,108,"单次定时",only_once,r.once_day!=0);
    if(r.trigger==Trigger::interval) {
        label(root,24,223,150,"循环间隔",muted);
        const unsigned part[]={r.interval_s/3600,r.interval_s/60%60,r.interval_s%60};
        const char *suffix[]={"时","分","秒"};
        for(int i=0;i<3;i++) {
            snprintf(b,sizeof(b),"%02u %s",part[i],suffix[i]);
            key(root,184+147*i,199,137,b,rest_hour+i,false,sky);
        }
        label(root,24,297,150,"循环顺序",muted);
        snprintf(b,sizeof(b),"等待 %s",RestText(r.interval_s).s);
        label(root,184,297,182,b,ink);
        label(root,371,297,45,LV_SYMBOL_RIGHT,sky,&lv_font_montserrat_16);
        snprintf(b,sizeof(b),r.bordered()?"整组 %s":"执行 %s",RestText(longest_action(st.draft,r)).s);
        label(root,402,297,177,r.mask?b:"等待选择动作",ink);
        label(root,585,297,45,LV_SYMBOL_RIGHT,sky,&lv_font_montserrat_16);
        snprintf(b,sizeof(b),"再等 %s",RestText(rest_after(r)).s);
        label(root,637,297,211,b,ink);
        if(!r.interval_s) label(root,647,223,338,"请设置循环间隔",danger);
        else if(r.bordered()) {
            label(root,647,211,337,"首次启用或联锁解除后重新计时",muted,&hc16);
            label(root,647,235,337,"组间等待取冷却与间隔的较长值",muted,&hc16);
        } else if(r.cooldown_s>r.interval_s) label(root,647,223,337,"动作后等待冷却结束",muted);
    } else if(r.trigger==Trigger::daily) {
        label(root,24,226,140,"触发时间",muted);
        auto days=live->zone.local_days(r.weekdays,r.minute);
        label(root,24,296,145,r.once_day?"执行日期":"重复",muted);
        if(r.once_day) {
            key(root,184,272,272,WeekText(r,live->zone).s,choose_date,false,sky);
            if(invalid_time(r) && live->network.synced && !live->network.expired) {
                char next[17];
                iso_time(next,live->network.utc_ms+60000);
                snprintf(b,sizeof(b),"最早可选    %s",next);
                label(root,485,296,456,b,danger,&hc16);
            }
            else label(root,485,296,456,"仅执行一次，错过不补做",muted,&hc16);
        } else for(int j=0;j<7;j++)
            key(root,184+j*116,272,108,week_labels[j],weekday_id+j,!days || (days&(1<<j)));
        snprintf(b,sizeof(b),"%02u 时",local_minute(r.minute)/60);key(root,184,202,130,b,hour_id,false,sky);
        snprintf(b,sizeof(b),"%02u 分",local_minute(r.minute)%60);key(root,326,202,130,b,minute_id,false,sky);
        if(!live->network.synced || live->network.expired) label(root,485,226,485,"请校时，定时计划已暂停",danger,&hc16);
        else if(r.once_day) {
            char now[17];iso_time(now,live->network.utc_ms);
            snprintf(b,sizeof(b),"当前    %s   %s",now,zone_name());
            label(root,485,226,485,b,muted,&hc16);
        } else label(root,485,226,485,zone_name(),muted,&hc16);
    } else {
        if(!r.count) label(root,24,211,144,"条件",muted);
        int y=181;
        for(int j=0;j<r.count;j++) {
            auto &c=r.when[j];
            auto &f=lookup(c.protocol)->field[c.metric];
            if(auto prior=previous_address(r,j)) {
                snprintf(b,sizeof b,"条件 %d · 原址 %u",j+1,prior);
                label(root,24,y+24,150,b,muted,&hc16);
            } else {
                snprintf(b,sizeof b,"条件 %d",j+1);label(root,24,y+24,140,b,muted);
            }
            snprintf(b,sizeof(b),"%s 地址 %u",f.title,c.address);
            key(root,184,y,180,b,slot_id+j,false,sky);
            key(root,374,y,104,c.op().title(),selector+j);
            key(root,488,y,126,st.limits[j]&4?"填写触发值":ReadingText(c.trip).s,run_id+j,false,sky,&hc16);
            label(root,623,y+24,85,f.unit,muted,&hc16);
            snprintf(b,sizeof(b),"恢复 %s %s %s",c.op().low()?"≥":"≤",ReadingText(c.recover).s,f.unit);
            if(!*f.unit || !fits(b,&hc16,158)) snprintf(b,sizeof b,"恢复 %s %s",c.op().low()?"≥":"≤",ReadingText(c.recover).s);
            key(root,709,y,171,st.limits[j]&8?"填写恢复值":b,run_id+3+j,false,sky,&hc16);
            key(root,908,y,83,"移除",run_id+6+j,false,danger);
            y+=55;
        }
        if(r.count<criteria) key(root,24,r.count==2?291:242,133,"添加条件",add_condition,false,sky);
        if(r.sustain_s) snprintf(b,sizeof(b),"持续达标    %u 秒",r.sustain_s);
        else strcpy(b,"持续达标    0 秒");
        key(root,778,122,213,b,sustain_id,false,sky);
    }
    key(root,24,349,147,r.trigger==Trigger::interval || r.trigger==Trigger::daily?"动作前后等待":"动作结束后等待",edge_open,false,ink,&hc16);
    if(Order(r).count>1) {
        if(r.varied()) snprintf(b,sizeof b,"%d 步顺序执行 · 分步等待",Order(r).count);
        else if(r.sequence) snprintf(b,sizeof(b),"%d 步顺序执行 · 步间等 %u 秒",Order(r).count,r.pause_s);
        else snprintf(b,sizeof(b),"已选 %d 项动作 · 同时启动",Order(r).count);
    } else if(r.mask) {
        summary(b,sizeof(b),st.draft,r);
    } else strcpy(b,"选择动作");
    plate::with_icon(key(root,184,349,376,b,choose_actions,false,sky,&hc16),plate::action);
    if(r.trigger!=Trigger::daily) {
        if(r.hourly) snprintf(b,sizeof(b),"60 分钟最多 %u 次",r.hourly);
        else strcpy(b,"启动次数不限");
        key(root,572,349,218,b,hourly_id,false,sky);
        snprintf(b,sizeof(b),"冷却 %u 秒",r.cooldown_s);
    } else {
        label(root,614,373,173,r.once_day?"通道冷却":"冷却时间",muted);
        snprintf(b,sizeof(b),"%u 秒",r.cooldown_s);
    }
    key(root,802,349,189,b,wait_id,false,sky);
}
static void control_page(lv_obj_t *root) {
    binding_input=nullptr;
    memset(activity,0,sizeof(activity));memset(outcomes,0,sizeof(outcomes));stop_label=nullptr;
    if(!st.mode) {control_list(root);return;}
    int x=st.tab==1?240:24;
    auto &cfg=live->config;
    bool exists=st.tab==1?cfg.bindings[st.item].load!=Load::unused:st.tab==3?cfg.commands[st.item].target!=0:cfg.rules[st.item].mask!=0;
    if(st.mode==2) {
        const bool retry=st.message==st.period_error;
        char prompt[128],detail[160],note[132];
        bool impact=!live->decision.stopped && bus_interruption(0);
        if(st.tab==4) {
            const auto &r=cfg.rules[st.item];
            snprintf(prompt,sizeof prompt,"删除计划 %02d%s%s？",st.item+1,*r.name?"  ":"",r.name);
            char source[90];
            if(r.count==1) {
                const auto &c=r.when[0];
                const auto &f=lookup(c.protocol)->field[c.metric];
                snprintf(source,sizeof source,"%s 地址 %u",f.title,c.address);
            } else if(r.count) multi_condition(source,sizeof source,r);
            else strcpy(source,r.trigger==Trigger::interval?"间隔循环":"定时");
            snprintf(detail,sizeof detail,"当前%s   ·   %s   ·   删除后保留动作配置",r.enabled?"启用":"停用",source);
        } else if(st.tab==3) {
            snprintf(prompt,sizeof prompt,"删除动作 %02d？",st.item+1);
            const auto &cmd=cfg.commands[st.item];
            snprintf(detail,sizeof detail,"%s   ·   %s   ·   %u 秒",ports[cmd.target-1],equipment(cfg.bindings[cmd.target-1]),cmd.seconds);
        } else {
            snprintf(prompt,sizeof prompt,"解除 %s 的执行器绑定？",ports[st.item]);
            snprintf(detail,sizeof detail,"%s   ·   %s",equipment(cfg.bindings[st.item]),contacts[int(cfg.bindings[st.item].contact)]);
        }
        label(root,x,159,747,prompt,ink,&hc20);
        label(root,x,203,747,detail,muted);
        if(impact) label(root,x,245,747,save_impact(note,sizeof note,true),danger,&hc16);
        if(st.message) label(root,x,302,747,st.message,danger,&hc18);
        key(root,retry?x+218:x,353,168,retry?(st.tab==4?"重试删除计划":"重试移除"):
            st.tab==4?"确认删除计划":"确认移除",confirm_delete,false,danger);
        key(root,823,353,171,"取消",back,true);
        return;
    }
    if(live->config_fault) {
        st.draft=live->config;
        if(st.tab==4 && live->config.rules[st.item].mask) {
            plan_review(root);
        } else if(st.tab==4 && st.uncertain_plan==st.item+1) {
            auto p=modal(root,654,242);
            char info[104];
            if(st.intended_address) snprintf(info,sizeof info,"计划 %02d   ·   拟使用地址 %u",st.item+1,st.intended_address);
            else snprintf(info,sizeof info,"计划 %02d",st.item+1);
            label(p,24,37,606,info,ink,&hc20);
            label(p,24,89,606,live->stable_stop()?"保存未确认 · 调度已停，重启后仍暂停":"保存未确认，调度已停。重启可能自动运行",danger);
            label(p,24,130,606,"请重启后在「自动计划」核对地址与启用状态",muted,&hc18);
            key(p,458,172,172,"返回计划列表",back,true);
        } else {
            label(root,x,160,740,live->stable_stop()?"配置未确认 · 调度已停，重启后仍暂停":"配置未确认，调度已停。重启可能自动运行",danger,&hc20);
            char msg[128];
            if(st.tab==3) snprintf(msg,sizeof msg,"重启后核对动作 %02d 和关联计划",st.item+1);
            else snprintf(msg,sizeof msg,"重启后核对 %s 的执行器绑定和关联计划",ports[st.item]);
            label(root,x,211,740,msg,muted,&hc18);
            if(live->interrupted) {
                char ids[40];
                snprintf(msg,sizeof msg,"已中断计划 %s 的本轮动作",numbers(ids,live->interrupted));
                label(root,x,259,740,msg,danger,&hc18);
            }
            key(root,814,464,178,st.tab==3?"返回动作列表":"返回输出通道",back);
        }
        return;
    }
    if(st.tab==1) binding_editor(root);
    if(st.tab==3) command_editor(root);
    if(st.tab==4) plan_editor(root);
    bool incomplete=false;
    if(st.tab==4) for(auto bits:st.limits) incomplete|=(bits&12)!=0;
    auto clash=st.tab==4 && !incomplete?condition_conflict(st.draft.rules[st.item]):ConditionConflict{};
    if(incomplete && !st.message) {
        for(int j=0;j<criteria;j++) if(st.limits[j]&12) {
            char missing[104];
            snprintf(missing,sizeof missing,"条件 %d   请填写%s",j+1,(st.limits[j]&12)==12?
                     "触发值和恢复值":st.limits[j]&4?"触发值":"恢复值");
            label(root,24,428,959,missing,danger,&hc16);
            break;
        }
    } else if(clash.first && !st.message) {
        char why[152];
        snprintf(why,sizeof why,clash.recovery?
            "暂不能启用    第 %d、%d 项的恢复范围不相交，请调整恢复值":
            "暂不能启用    第 %d、%d 项无法同时触发，请改为任一满足或调整阈值",
            clash.first,clash.second);
        label(root,24,428,965,why,danger,&hc16);
    } else if(st.tab==4 && !st.message && st.draft.rules[st.item].hours.days &&
              first_cycle_seconds(st.draft,st.draft.rules[st.item])>=60u*st.draft.rules[st.item].hours.span) {
        const auto &r=st.draft.rules[st.item];char msg[164];
        snprintf(msg,sizeof msg,"工作时段 %s，按当前周期估算至少需 %s，建议延长时段",
                 RestText(60u*r.hours.span).s,RestText(first_cycle_seconds(st.draft,r)).s);
        label(root,24,428,965,msg,danger,&hc16);
    } else if(st.tab==4 && !st.message && st.draft.rules[st.item].bordered()) {
        const auto &r=st.draft.rules[st.item];char b[180];
        auto total=Schedule(st.draft,r).total;
        if(r.mask) {
            snprintf(b,sizeof b,"开始前等 %u 秒    +    动作段 %u 秒    +    结束后等 %u 秒    =    整组 %u 秒",r.lead_s,total-r.lead_s-r.tail_s,r.tail_s,total);
            const auto &a=st.draft.commands[__builtin_ctz(unsigned(r.mask))];
            if(Order(r).count==1 && a.patterned())
                snprintf(b+strlen(b),sizeof b-strlen(b),"    ·    累计开启 %u 秒",a.active_seconds());
        }
        else snprintf(b,sizeof b,"开始前等 %u 秒    ·    结束后等 %u 秒    ·    请选择动作",r.lead_s,r.tail_s);
        label(root,24,428,970,b,ink,&hc16);
    } else if(st.tab==4 && !incomplete && !st.message && alarm_band(st.draft.rules[st.item]) && !st.draft.rules[st.item].sequence) {
        const auto &r=st.draft.rules[st.item];char msg[144];
        snprintf(msg,sizeof msg,"共同恢复范围    %s %s",BandText(r).range,lookup(r.when[0].protocol)->field[r.when[0].metric].unit);
        label(root,24,428,875,msg,sky,&hc16);
    } else if(st.tab==4 && !st.message && st.draft.rules[st.item].sequence) {
        auto &r=st.draft.rules[st.item];Order order(r);
        char path[384]{};
        if(order.repeats_one()) {
            const auto &a=st.draft.commands[order.id[0]];
            snprintf(path,sizeof path,"动作 %02d   %s  %s   ·   每步%s %u 秒   ·   共 %u 秒",
                     order.id[0]+1,ports[a.target-1],equipment(st.draft.bindings[a.target-1]),
                     a.patterned()?"间歇运行":"运行",a.seconds,Schedule(st.draft,r).total);
            if(r.varied()) for(int k=1;k<order.count;k++)
                snprintf(path+strlen(path),sizeof(path)-strlen(path),"%s%u",k==1?"   ·   依次等待（秒）  ":" / ",r.before(k));
        } else if(r.visits && order.same_port(st.draft)) {
            const auto &a=st.draft.commands[order.id[0]];
            snprintf(path,sizeof path,"%s  %s   ·   共 %u 秒   ·   动作 ",ports[a.target-1],
                     equipment(st.draft.bindings[a.target-1]),Schedule(st.draft,r).total);
            for(int k=0;k<order.count;k++) {
                const auto &cmd=st.draft.commands[order.id[k]];
                if(order.count<=3) {
                    if(k) snprintf(path+strlen(path),sizeof path-strlen(path)," → 等 %u 秒 → 动作 ",r.before(k));
                    snprintf(path+strlen(path),sizeof path-strlen(path),"%02d %s%u 秒",order.id[k]+1,cmd.patterned()?"间歇运行 ":"运行 ",cmd.seconds);
                } else snprintf(path+strlen(path),sizeof path-strlen(path),"%s%02d",k?"→":"",order.id[k]+1);
            }
            if(order.count>3 && r.varied()) for(int k=1;k<order.count;k++)
                snprintf(path+strlen(path),sizeof path-strlen(path),"%s%u",k==1?"   ·   依次等待（秒）  ":" / ",r.before(k));
        } else if(r.visits && order.ambiguous(st.draft)) {
            for(int compact=0;compact<2;compact++) {
                snprintf(path,sizeof path,"共 %u 秒   ·   ",Schedule(st.draft,r).total);
                for(int k=0;k<order.count;k++) {
                    const auto &cmd=st.draft.commands[order.id[k]];
                    if(k && r.before(k) && !compact)
                        snprintf(path+strlen(path),sizeof path-strlen(path)," → 等 %u 秒",r.before(k));
                    snprintf(path+strlen(path),sizeof path-strlen(path),"%s动作%02d %s",k?" → ":"",order.id[k]+1,ports[cmd.target-1]);
                    if(!compact) snprintf(path+strlen(path),sizeof path-strlen(path)," %u 秒",cmd.seconds);
                }
                if(fits(path,&hc16,966)) break;
            }
        } else for(int compact=0;compact<2;compact++) {
            path[0]=0;
            for(int n=0;n<order.count;n++) {
                auto &a=st.draft.commands[order.id[n]];
                auto &binding=st.draft.bindings[a.target-1];
                if(n && (order.count<=3 || r.varied()) && r.before(n))
                    snprintf(path+strlen(path),sizeof(path)-strlen(path)," → 等 %u 秒",r.before(n));
                snprintf(path+strlen(path),sizeof(path)-strlen(path),"%s%s",n?" → ":"",ports[a.target-1]);
                if(!compact) {
                    if(order.count<=3) snprintf(path+strlen(path),sizeof(path)-strlen(path)," %s",equipment(binding));
                    snprintf(path+strlen(path),sizeof(path)-strlen(path)," %u 秒",a.seconds);
                }
            }
            if(fits(path,&hc16,966)) break;
        }
        label(root,24,428,968,path,muted,&hc16);
    } else if(st.tab==4 && !st.message && st.draft.rules[st.item].hourly)
        label(root,24,428,950,"按最近 60 分钟计算。整组启动计一次，中途停止也计入。",muted,&hc16);
    else if(st.tab==4 && !st.message && st.draft.rules[st.item].trigger==Trigger::interval)
        label(root,24,428,875,"首次启用或解除联锁后重新计时。冷却与间隔同时计时，取较长者。",muted,&hc16);
    else if(st.tab==4 && !st.message && st.draft.rules[st.item].trigger!=Trigger::daily)
        label(root,24,428,875,"冷却结束后，所有读数须先回到恢复范围，才可再次触发。",muted,&hc16);
    if(st.tab==1 && references(cfg,st.item).commands) {
        char b[128],ids[40];auto refs=references(cfg,st.item);
        snprintf(b,sizeof(b),"动作 %s 将沿用新绑定%s",numbers(ids,refs.commands),refs.disabled?"，关联计划保持停用":"");
        if(!st.message) label(root,x,416,744,b,ink,&hc16);
        auto &old=cfg.bindings[st.item];
        snprintf(b,sizeof(b),"原绑定   %s · %s · %s",equipment(old),contacts[int(old.contact)],guards[int(old.guard)]);
        label(root,x,488,412,b,muted,&hc16);
    } else if(st.tab==3 && references(cfg,-1,st.item).disabled) {
        char b[105],ids[40];
        snprintf(b,sizeof(b),"计划 %s 已停用，再次启用后使用修改后的动作 %02d",numbers(ids,references(cfg,-1,st.item).disabled),st.item+1);
        if(!st.message) label(root,x,428,740,b,muted,&hc16);
        key(root,x,464,164,"查看关联",links_id,false,sky);
    } else if(exists) key(root,x,464,164,st.tab==1?"解除绑定":"删除",remove_config,false,danger);
    if(st.message && !st.picker) label(root,x,428,747,st.message,danger,&hc16);
    bool renamed=st.tab==4 && strcmp(st.draft.rules[st.item].name,cfg.rules[st.item].name);
    key(root,664,464,150,renamed?"放弃修改":"取消",back);
    if(st.tab==3 && pattern_mode && pattern_problem(st.draft.commands[st.item])) {
        label(root,830,488,162,"保存动作",0x858585,&hc18,LV_TEXT_ALIGN_CENTER);
        return;
    }
    if(incomplete) {
        key(root,830,464,162,st.draft.rules[st.item].enabled?"下一步":"保存为停用",save,false,muted);
        return;
    }
    if(clash.first && st.draft.rules[st.item].enabled) {
        label(root,830,488,162,"下一步",0x858585,&hc18,LV_TEXT_ALIGN_CENTER);return;
    }
    if(st.tab==4 && st.draft.rules[st.item].enabled && invalid_time(st.draft.rules[st.item])) {
        label(root,830,488,162,"下一步",0x858585,&hc18,LV_TEXT_ALIGN_CENTER);return;
    }
    const bool retry=st.tab==4 && st.message==st.period_error;
    key(root,830,464,162,st.submitting?"保存中":retry?(st.draft.rules[st.item].enabled?"重新核对":"重试保存"):st.tab==1?"保存绑定":st.tab==3?"保存动作":st.draft.rules[st.item].enabled?"下一步":"保存为停用",save,true);
}
#include "order_view.inc"
static void control_picker(lv_obj_t *root) {
    char buf[124];
    if(st.picker==drop_condition) {
        const auto &r=st.draft.rules[st.item];
        const auto &c=r.when[st.criterion];
        const auto &f=lookup(c.protocol)->field[c.metric];
        auto p=modal(root,536,228);
        snprintf(buf,sizeof buf,"移除条件 %u？",unsigned(st.criterion+1));
        label(p,24,36,488,buf,ink,&hc20);
        if(st.limits[st.criterion]&4) snprintf(buf,sizeof buf,"%s  ·  地址 %u    触发值未填",f.title,c.address);
        else snprintf(buf,sizeof buf,"%s  ·  地址 %u    %s %s %s",f.title,c.address,c.op().symbol(),ReadingText(c.trip).s,f.unit);
        label(p,24,82,488,buf,sky,&hc18);
        const char *impact=r.count==1?"需要重新添加条件后才能保存。":
            r.count==2?"触发与恢复只看剩下的一项条件。":
            r.trigger==Trigger::all?"剩下两项都满足时触发。":"剩下任一项满足时触发。";
        label(p,24,120,488,impact,muted,&hc18);
        key(p,24,157,170,"保留条件",cancel_pick);
        key(p,330,157,182,"确认移除",accept_pick,false,danger);
        return;
    }
    if(st.picker==selector) {
        auto &c=st.draft.rules[st.item].when[st.criterion];
        const auto &field=lookup(c.protocol)->field[c.metric];
        auto p=modal(root,544,284);
        snprintf(buf,sizeof buf,"条件 %d   ·   比较方式",int(st.criterion)+1);
        label(p,24,42,265,buf,ink,&hc20);
        key(p,405,18,115,"取消",cancel_pick);
        snprintf(buf,sizeof buf,"%s   ·   地址 %u",field.title,c.address);
        label(p,24,99,258,buf,muted,&hc18);
        if(st.limits[st.criterion]&4) strcpy(buf,"触发值未填");
        else snprintf(buf,sizeof buf,"阈值   %s %s",ReadingText(c.trip).s,field.unit);
        label(p,285,99,235,buf,ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        for(uint8_t code=0;code<4;code++) {
            Comparison op{code};
            snprintf(buf,sizeof buf,"%s     %s",op.symbol(),op.title());
            key(p,24+(op.strict()?256:0),135+(op.low()?66:0),240,buf,comparison_id+code,c.comparison==code);
        }
        return;
    }
    if(st.picker==reduce_open) {reduction_picker(root);return;}
    if(st.picker==hours_open) {hours_picker.draw(root);return;}
    if(st.picker==choose_date) {appointment_picker(root);return;}
    if(st.picker==review_plan) {plan_review(root);return;}
    if(st.picker==review_pause) {
        const int extra=st.tab==4?0:52;
        auto p=modal(root,648,258+extra);
        if(extra) lv_obj_set_y(p,119);
        if(st.tab==4) snprintf(buf,sizeof buf,"计划 %02d   ·   保存为停用",st.item+1);
        else if(st.tab==3) snprintf(buf,sizeof buf,"保存动作 %02d？",st.item+1);
        else snprintf(buf,sizeof buf,"保存 %s 执行器绑定？",ports[st.item]);
        label(p,24,37,600,buf,ink,&hc20);
        if(st.tab==3) {
            const auto &a=st.draft.commands[st.item];
            const auto &binding=st.draft.bindings[a.target-1];
            if(a.patterned())
                snprintf(buf,sizeof buf,"%s · 开 %u 秒 / 停 %u 秒 · 共 %u 秒",ports[a.target-1],a.on_s,a.off_s,a.seconds);
            else if(a.target>4)
                snprintf(buf,sizeof buf,"%s · 占空比 %u%% · %u 秒",ports[a.target-1],a.duty,a.seconds);
            else snprintf(buf,sizeof buf,"%s · %s · 运行 %u 秒",ports[a.target-1],equipment(binding),a.seconds);
            const auto n=strlen(buf);
            snprintf(buf+n,sizeof buf-n," · %s%s",guards[int(binding.guard)],binding.guard>Guard::none?"时阻止":"");
        } else if(st.tab==1) {
            const auto &binding=st.draft.bindings[st.item];
            snprintf(buf,sizeof buf,"%s %s · %s · %s%s",loads[int(binding.load)],binding.name,
                     contacts[int(binding.contact)],guards[int(binding.guard)],binding.guard>Guard::none?"时阻止":"");
        }
        if(extra) label(p,24,86,600,buf,ink,&hc16);
        label(p,24,91+extra,600,save_impact(buf,sizeof buf),danger,&hc18);
        unsigned mask=0;
        for(int i=0;i<plans;++i) if((st.tab!=4 || i!=st.item) && live->config.rules[i].enabled) mask|=1u<<i;
        char ids[40];
        if(mask) snprintf(buf,sizeof buf,"计划 %s 仍启用",numbers(ids,mask));
        else strcpy(buf,"没有其他启用的计划");
        label(p,24,136+extra,600,buf,muted);
        key(p,24,185+extra,199,st.tab==4?"确认保存为停用":st.tab==3?"确认保存动作":"确认保存绑定",accept_pick,false,danger);
        key(p,455,185+extra,169,"继续修改",cancel_pick,true);
        return;
    }
    if(st.picker==links_id) {control_links(root);return;}
    if(st.picker==edge_open) {edge_wait.draw(root);return;}
    if(st.picker==arrange) {editing_steps.draw_steps(root);return;}
    if(st.picker==gap_panel) {group_pick.draw_gaps(root);return;}
    if(st.picker==choose_actions) {group_pick.draw(root);return;}
    if(st.picker==choose_metric) {
        auto b=modal(root,690,472);
        const auto &rule=st.draft.rules[st.item];
        const auto current=st.criterion<rule.count?&rule.when[st.criterion]:nullptr;
        snprintf(buf,sizeof buf,"条件 %d   ·   选择采样参数",st.criterion+1);
        label(b,24,36,421,buf,ink,&hc20);
        int list[slots*width]{};
        int n=ids(list);
        if(!n) label(b,25,145,628,"请先接入仪表并选择采样参数",muted);
        for(int j=0;j<8 && st.first+j<n;j++) {
            int id=list[st.first+j];
            int y=76+(j/2)*69,x=24+(j%2)*326;
            auto &s=live->config.sensors[id/width];
            auto &f=lookup(s.protocol)->field[id%width];
            snprintf(buf,sizeof(buf),"%s  ·  地址 %u    %s",f.title,s.address,f.unit);
            key(b,x,y,314,buf,metric_id+id,current && current->protocol==s.protocol && current->address==s.address && current->metric==id%width);
        }
        if(st.first) key(b,24,398,109,"上一页",less_pick);
        if(st.first+8<n) key(b,146,398,109,"下一页",more_pick);
        key(b,517,398,136,"取消",cancel_pick);
        return;
    }
    auto p=modal(root,416,513);
    const char *titles[]={"持续时间（秒）","占空比（%）","小时","分钟","冷却时间（秒）","触发值","恢复值","持续达标（秒）","间隔 · 时","间隔 · 分","间隔 · 秒"};
    const char *clock_fields[]={"开始 · 时","开始 · 分","截止 · 时","截止 · 分"};
    char between[60]="步间等待（秒）";
    if(st.picker==group_pause && group_pick.picking>=0) {
        auto port=[](int k){return ports[st.draft.commands[group_pick.order.id[k]].target-1];};
        const int k=group_pick.picking;
        if(group_pick.multiple())
            snprintf(between,sizeof between,"第%d步 %s → 第%d步 %s",k+1,port(k),k+2,port(k+1));
        else snprintf(between,sizeof between,"%s 结束 → %s 启动",port(k),port(k+1));
    }
    if(st.picker==group_pause && group_pick.picking<=-3)
        strcpy(between,group_pick.picking==-3?"开始前等待（秒）":"结束后等待（秒）");
    if(st.picker==group_pause && group_pick.picking==-2) strcpy(between,"统一等待（秒）");
    label(p,22,39,268,time_part(st.picker)?clock_fields[st.picker-first_hour]:st.picker==hourly_id?"最近 60 分钟启动上限":st.picker==group_pause?between:
        st.picker==on_id?"每次开启（秒）":st.picker==off_id?"每次停顿（秒）":
        st.picker==seconds_id && pattern_mode?"总时长（秒）":titles[st.picker-seconds_id],ink,&hc20);
    key(p,297,14,96,"取消",cancel_pick);
    if(st.picker==group_pause) {
        int k=group_pick.picking;
        unsigned prior=k>=0?group_pick.edit[k]:group_pick.wait;
        if(k<=-3) snprintf(buf,sizeof buf,"原值 %u 秒",k==-3?edge_wait.before:edge_wait.after);
        else if(k==-2) strcpy(buf,"设置所有间隔");
        else if(prior==GroupPicker::unset) strcpy(buf,group_pick.multiple()?"等待秒数":"尚未设置");
        else snprintf(buf,sizeof buf,group_pick.multiple()?"原等待 %u 秒":"原值 %u 秒",prior);
        label(p,23,102,150,buf,muted,&hc16);
        label(p,180,102,208,st.number_text,sky,&hc20,LV_TEXT_ALIGN_RIGHT);
    } else if(st.picker==hourly_id) {
        auto cap=st.draft.rules[st.item].hourly;
        if(cap) snprintf(buf,sizeof(buf),"当前 %u 次",cap);
        else strcpy(buf,"当前不限次");
        label(p,23,102,145,buf,muted,&hc16);
        label(p,170,102,220,st.number_text,sky,&hc20,LV_TEXT_ALIGN_RIGHT);
    } else label(p,23,102,367,st.number_text,sky,&hc20,LV_TEXT_ALIGN_RIGHT);
    box(p,24,125,369,2,sky);
    for(int i=1;i<=9;i++) {
        snprintf(buf,sizeof(buf),"%d",i);
        key(p,23+126*((i-1)%3),144+58*((i-1)/3),116,buf,number_id+i);
    }
    if(st.picker==trip_id || st.picker==recover_id) {
        key(p,23,318,116,"+/−",negative_id);
        key(p,275,318,116,".",decimal_id);
    }
    key(p,149,318,116,"0",number_id);
    const bool over_limit=st.picker==hourly_id && strtod(st.number_text,nullptr)>max_hourly;
    if(over_limit) label(p,23,396,371,"只能输入 1–12 次，0 取消限制",danger,&hc16);
    else if(st.message) label(p,23,396,371,st.message,danger,&hc16);
    else if(time_part(st.picker)) label(p,23,396,371,st.picker==first_hour || st.picker==last_hour?"0–23 时":"0–59 分",muted,&hc16);
    else if(st.picker>=rest_hour && st.picker<=rest_second)
        label(p,23,396,371,st.picker==rest_hour?"0–168 小时，合计最多 7 天":"0–59，合计最多 7 天",muted,&hc16);
    else if(st.picker==on_id || st.picker==off_id) label(p,23,396,371,"开、停各至少 1 秒，合计不超过 3600 秒",muted,&hc16);
    else if(st.picker==seconds_id) label(p,23,396,371,pattern_mode?"1–43200 秒，包含停顿":"1–3600 秒",muted,&hc16);
    else if(st.picker==group_pause) label(p,23,396,371,"0–3600 秒",muted,&hc16);
    else if(st.picker==hourly_id) label(p,23,396,371,"1–12 次，输入 0 取消限制",muted,&hc16);
    else if(st.picker==trip_id || st.picker==recover_id) {
        auto &c=st.draft.rules[st.item].when[st.criterion];
        auto &f=lookup(c.protocol)->field[c.metric];
        const bool trip=st.picker==trip_id;
        const bool empty=st.limits[st.criterion]&(trip?4:8);
        snprintf(buf,sizeof buf,"条件 %d   %s · 地址 %u    %s %s %s",st.criterion+1,f.title,c.address,
                 trip?c.op().symbol():c.op().low()?"≥":"≤",empty?"未填":ReadingText(trip?c.trip:c.recover).s,f.unit);
        label(p,23,396,371,buf,muted,&hc16);
    }
    else if(st.picker==sustain_id) label(p,23,396,371,"0 秒为立即判断，最多 3600 秒",muted,&hc16);
    key(p,23,439,116,"退格",erase_id);
    if(st.picker==hourly_id && (over_limit || !st.number_text[0])) label(p,149,463,242,"确定",0x858585,&hc18,LV_TEXT_ALIGN_CENTER);
    else key(p,149,439,242,"确定",accept_pick,true);
}
static void control_action(int id) {
    bool confirmed=((st.picker==review_plan && st.tab==4) || st.picker==review_pause) && id==accept_pick && st.mode==1;
    if(confirmed) {st.picker=0;id=save;}
    if(id==back_links && st.origin) {
        bool port=st.origin<=channels;
        st.item=port?st.origin-1:st.origin-channels-1;
        auto refs=origin_links();
        move(port?1:3,port?3:0);
        if(port?refs.commands:refs.enabled) st.picker=links_id;
        else if(!live->config_fault && (port || refs.commands)) {
            st.draft=live->config;st.mode=1;
            if(!port) pattern_mode=st.draft.commands[st.item].patterned();
        }
        return;
    }
    if(st.picker==links_id && id==edit_linked && st.tab==1 && !references(live->config,st.item).enabled) {
        st.picker=0;st.draft=live->config;st.mode=1;return;
    }
    if(st.picker==links_id && id==follow_links && !st.mode) {
        bool port=st.tab==1;
        int from=st.item+1+(port?0:channels);
        auto refs=references(live->config,st.item,port?-1:st.item);
        st.picker=0;move(refs.enabled?4:3,0);st.origin=from;
        return;
    }
    if(st.picker) {
        auto &r=st.draft.rules[st.item<plans?st.item:0];
        if(st.picker==drop_condition) {
            if(id==accept_pick && st.criterion<r.count) {
                for(int k=st.criterion+1;k<r.count;k++) {
                    r.when[k-1]=r.when[k];st.limits[k-1]=st.limits[k];
                }
                r.when[--r.count]={};st.limits[r.count]=0;
            }
            if(id==cancel_pick || id==accept_pick) st.picker=0;
            return;
        }
        if(st.picker==selector) {
            if(id>=comparison_id && id<comparison_id+4 && st.criterion<r.count)
                r.when[st.criterion].comparison=uint8_t(id-comparison_id);
            else if(id!=cancel_pick) return;
            st.picker=0;return;
        }
        if(st.picker==reduce_open) {
            if(id>=reduce_method && id<reduce_method+4) reduce_kind=id-reduce_method;
            if(id>=reduce_size && id<reduce_size+3 && reduce_kind) reduce_length=id-reduce_size;
            if(reduce_kind==1 && reduce_original_available && (id==reduce_original || id==reduce_display))
                reduce_original_selected=id==reduce_original;
            if(id==accept_pick) {
                unsigned group=reduce_kind==1 && !reduce_original_selected?4:reduce_kind;
                r.reduction.code=uint8_t(group?1+3*(group-1)+reduce_length:0);
            }
            if(id==cancel_pick || id==accept_pick) st.picker=0;
            return;
        }
        if(st.picker==hours_open) {hours_picker.event(id,r);return;}
        if(time_part(st.picker) && id==cancel_pick) {st.picker=hours_open;return;}
        if(st.picker==choose_date) {appointment_event(id,r);return;}
        if(st.picker==edge_open) {
            if(id==accept_pick) {r.lead_s=edge_wait.before;r.tail_s=edge_wait.after;st.picker=0;}
            else if(id==cancel_pick) st.picker=0;
            else if((id==edge_lead && edge_wait.timed) || id==edge_tail) {
                group_pick.picking=id==edge_lead?-3:-4;
                st.number_text[0]=0;st.picker=group_pause;
            }
            return;
        }
        if(st.picker==gap_panel) {group_pick.gap_event(id);return;}
        if(st.picker==arrange) {
            if(id==cancel_pick || id==accept_pick) {
                if(id==accept_pick) group_pick=editing_steps;
                st.picker=choose_actions;
            } else editing_steps.arrange_step(id);
            return;
        }
        if(st.picker==choose_actions) {
            if(id==arrange || (id>=action_id && id<action_id+actions && group_pick.uses(id-action_id)>1)) {
                editing_steps=group_pick;st.picker=arrange;
            } else group_pick.event(id,r);
            return;
        }
        if(id==cancel_pick) {st.picker=st.picker==group_pause?(group_pick.picking<=-3?int(edge_open):group_pick.picking==-1?int(choose_actions):int(gap_panel)):0;return;}
        if(id==more_pick) {st.first+=8;return;}
        if(id==less_pick) {st.first-=8;return;}
        if(id>=metric_id && id<metric_id+slots*width) {
            int k=id-metric_id;
            auto &s=st.draft.sensors[k/width];
            auto &c=r.when[st.criterion];
            // Moving an existing condition between matching instruments keeps its
            // comparator and hysteresis. Never carry values across metrics or protocols.
            if(st.criterion<r.count && c.protocol==s.protocol && c.metric==k%width)
                c.address=s.address;
            else {
                auto &flags=st.limits[st.criterion];
                flags|=12;
                c={s.address,s.protocol,uint8_t(k%width),0,0,0};
            }
            if(st.criterion==r.count) ++r.count;
            st.picker=0;return;
        }
        char *value=st.number_text;
        int n=int(strlen(value));
        if(id==erase_id && n) value[n-1]=0;
        if(id==negative_id) {
            if(value[0]=='-') memmove(value,value+1,n);
            else if(n<11) {memmove(value+1,value,n+1);value[0]='-';}
        }
        if(id==decimal_id && !strchr(value,'.') && n<11) {value[n]='.';value[n+1]=0;}
        if(id>=number_id && id<number_id+10 && n<11) {value[n]=char('0'+id-number_id);value[n+1]=0;}
        if(id==accept_pick) {
            char *end=nullptr;double v=strtod(value,&end);
            if(!n || *end || !isfinite(v)) {st.message="请输入有效数值";return;}
            auto &c=st.draft.commands[st.item];
            if(time_part(st.picker)) {
                bool hour=st.picker==first_hour || st.picker==last_hour;
                if(v<0 || v>(hour?23:59) || v!=int(v)) {st.message=hour?"请输入 0–23":"请输入 0–59";return;}
                hours_picker.part(st.picker,int(v));return;
            }
            if(st.picker==group_pause) {
                if(v<0 || v>3600 || v!=int(v)) {st.message="请输入 0–3600 的整数";return;}
                if(group_pick.picking<=-3) {
                    (group_pick.picking==-3?edge_wait.before:edge_wait.after)=uint16_t(v);
                    st.picker=edge_open;return;
                }
                group_pick.number(unsigned(v));return;
            }
            if(st.picker==on_id || st.picker==off_id) {
                if(v<1 || v>3599) {st.message="请输入 1–3599";return;}
                if(st.picker==on_id) c.on_s=uint16_t(v);
                else c.off_s=uint16_t(v);
            } else if(st.picker==seconds_id) {
                if(v<1 || v>(pattern_mode?43200:3600)) {st.message=pattern_mode?"请输入 1–43200":"请输入 1–3600";return;}
                c.seconds=uint16_t(v);
            } else if(st.picker==duty_id) {
                if(v<1 || v>100) {st.message="请输入 1–100";return;}
                c.duty=uint8_t(v);
            } else if(st.picker==hour_id) {
                if(v>23) {st.message="请输入 0–23";return;}
                set_wall_minute(r,uint16_t(v)*60+local_minute(r.minute)%60);
            } else if(st.picker==minute_id) {
                if(v>59) {st.message="请输入 0–59";return;}
                set_wall_minute(r,local_minute(r.minute)/60*60+uint16_t(v));
            } else if(st.picker==hourly_id) {
                if(v<0 || v>max_hourly || v!=int(v)) {st.message="请输入 0–12 的整数";return;}
                r.hourly=uint8_t(v);
            } else if(st.picker==wait_id) {
                if(v>65535) {st.message="请输入 0–65535";return;}
                r.cooldown_s=uint16_t(v);
            } else if(st.picker>=rest_hour && st.picker<=rest_second) {
                bool hours=st.picker==rest_hour;
                if(v<0 || v>(hours?168:59) || v!=int(v)) {st.message=hours?"请输入 0–168":"请输入 0–59";return;}
                unsigned n=hours?3600:st.picker==rest_minute?60:1;
                unsigned old=hours?r.interval_s/3600:r.interval_s/n%60;
                unsigned total=r.interval_s-old*n+unsigned(v)*n;
                if(total>604800) {st.message="总间隔不能超过 7 天";return;}
                r.interval_s=total;
            } else if(st.picker==sustain_id) {
                if(v<0 || v>3600 || v!=int(v)) {st.message="请输入 0–3600 的整数";return;}
                r.sustain_s=uint16_t(v);
            } else if(st.picker==trip_id) {
                r.when[st.criterion].trip=float(v);st.limits[st.criterion]&=~4u;
            } else if(st.picker==recover_id) {
                r.when[st.criterion].recover=float(v);st.limits[st.criterion]&=~8u;
            }
            st.picker=0;
        }
        return;
    }
    if(id==links_id) {st.picker=id;return;}
    if(id==stop_all) {
        const Hold &h=live->hold;
        if(h.reason==Pause::pins || h.write==PauseWrite::pending) return;
        Pause target=h.write==PauseWrite::failed?h.requested:
                     live->decision.stopped?Pause::active:Pause::manual;
        if(target==Pause::active) ask_resume();
        else halt_engine({*live,target});
        return;
    }
    if((id>=bind_id && id<bind_id+channels) || (id>=command_id && id<command_id+actions) ||
       (id>=rule_id && id<rule_id+plans)) {
        const int i=id-(st.tab==1?bind_id:st.tab==3?command_id:rule_id);
        if(!can_edit_link(origin_links(),st.tab,i)) return;
        st.draft=live->config;st.mode=1;st.item=i;
        if(st.tab==4) {
            draft_pairs={};
            for(int j=0;j<criteria;j++) st.limits[j]=j<st.draft.rules[i].count?j+1:0;
        }
        if(st.tab==3) pattern_mode=st.draft.commands[st.item].patterned();
        if((st.tab==1 && references(st.draft,st.item).commands) ||
           (st.tab==3 && references(st.draft,-1,st.item).enabled)) {
            st.mode=0;st.picker=links_id;return;
        }
        if(st.tab==4 && st.draft.rules[st.item].trigger==Trigger::unused) {
            auto &r=st.draft.rules[st.item];r.trigger=Trigger::all;r.cooldown_s=60;
        }
        return;
    }
    if(id==remove_config) {st.mode=2;return;}
    if(id==back) {--st.mode;return;}
    if(id==save || id==confirm_delete) {
        if(id==save && st.tab==4) for(int j=0;j<st.draft.rules[st.item].count;j++) {
            if(st.limits[j]&12) {
                snprintf(st.saved_text,sizeof st.saved_text,"条件 %d   请填写%s",j+1,
                    (st.limits[j]&12)==12?"触发值和恢复值":st.limits[j]&4?"触发值":"恢复值");
                st.message=st.saved_text;return;
            }
        }
        if(id==save && st.tab==3 && pattern_mode && pattern_problem(st.draft.commands[st.item])) return;
        auto cfg=id==save?st.draft:live->config;
        if(id==confirm_delete) {
            if(st.tab==1) cfg.bindings[st.item]={};
            if(st.tab==3) cfg.commands[st.item]={};
            if(st.tab==4) cfg.rules[st.item]={};
        } else if(st.tab==1 && cfg.bindings[st.item].load==Load::unused) {
            st.message="请选择设备类型";return;
        } else if(st.tab==3 && !cfg.commands[st.item].target) {
            st.message="请选择执行器";return;
        } else if(st.tab==3 && !cfg.commands[st.item].seconds) {
            st.message="请输入动作时长（秒）";return;
        }
        if(st.tab==4 && cfg.rules[st.item].hours.days) {
            const auto &rule=cfg.rules[st.item];
            if(rule.interval_s+rule.sustain_s+longest_action(cfg,rule)>=rule.hours.span*60u) {st.message="工作时段须长于等待和整组执行的总时长";return;}
            if(rule.enabled && (!live->network.synced || live->network.expired)) {st.message="请先校时再启用工作时段";return;}
        }
        if(st.tab==4 && cfg.rules[st.item].once_day) {
            auto &r=cfg.rules[st.item];
            if(!CalendarGuard::valid(r.appointment())) {st.message="时间超出设备范围";return;}
            if(r.enabled && (!live->network.synced || live->network.expired)) {st.message="请先校时再启用";return;}
            if(r.enabled && r.appointment()<=live->network.utc_ms/60000) {st.message="请将时间设在当前分钟之后";return;}
        }
        if(st.tab==4 && cfg.rules[st.item].trigger==Trigger::interval && !cfg.rules[st.item].interval_s) {
            st.message="请设置非零间隔";return;
        }
        if(st.tab==3 && id==save) normalize_reassigned(cfg,st.item);
        auto err=validate(cfg);
        st.mode=id==confirm_delete?2:1;
        if(err!=Error::ok) {
            if(err==Error::command && st.tab==1 && cfg.bindings[st.item].contact==Contact::nc) {
                st.message="本通道有间歇动作，不能改为常闭";return;
            }
            st.message=err==Error::reference && st.tab==1?"已有动作使用此通道，请先修改动作":describe(err);
            return;
        }
        if(st.tab==4 && cfg.rules[st.item].enabled && condition_conflict(cfg.rules[st.item]).first) return;
        if(auto reason=conflicting_contact(cfg)) {st.message=reason;return;}
        if(st.tab!=4 && id==save && !confirmed && !live->decision.stopped && bus_interruption(0) &&
           !same_config(live->config,cfg)) {st.picker=review_pause;return;}
        if(st.tab==4 && id==save && !confirmed) {
            if(cfg.rules[st.item].enabled) {st.picker=review_plan;return;}
            if(restarts_plans()) {st.picker=review_pause;return;}
        }
        if(protected_edit(live->config,cfg)) {st.message=st.tab==4?"常闭锁定，整组不能运行":"请先停用关联计划";return;}
        if(st.tab==4) {
            const auto &a=live->config.rules[st.item], &b=cfg.rules[st.item];
            st.prior_address=st.intended_address=0;
            auto common=[](const Plan &p)->uint8_t {
                if(!p.count) return 0;
                for(int j=1;j<p.count;j++) if(p.when[j].address!=p.when[0].address) return 0;
                return p.when[0].address;
            };
            uint8_t from=common(a),to=common(b);
            if(from!=to && to) {
                st.prior_address=from;
                st.intended_address=to;
            }
        }
        st.submitting=submit_config(cfg);
        if(!st.submitting) st.message="保存失败，请检查设备配置";
        return;
    }
    if((id>=seconds_id && id<=rest_second) || id==hourly_id || id==on_id || id==off_id) {
        st.picker=id;st.number_text[0]=0;return;
    }
    if(st.tab==1) {
        auto &b=st.draft.bindings[st.item];
        if(id>load_id && id<=load_id+5) {b.load=Load(id-load_id);if(st.item>=4) b.contact=Contact::pwm;}
        if(id>contact_id && id<=contact_id+2) b.contact=Contact(id-contact_id);
        if(id>guard_id && id<=guard_id+5) b.guard=Guard(id-guard_id);
    } else if(st.tab==3) {
        auto &c=st.draft.commands[st.item];
        if(id>=choose_channel && id<choose_channel+channels && c.target!=id-choose_channel+1) {
            c={uint8_t(id-choose_channel+1),uint8_t(id-choose_channel<4?100:0),0};
            pattern_mode=false;
        }
        if(id==pattern_id && c.target && c.target<=4 && st.draft.bindings[c.target-1].contact==Contact::no)
            pattern_mode=true;
        if(id==continuous_id) {
            pattern_mode=false;c.on_s=c.off_s=0;
            if(c.seconds>3600) c.seconds=0;
        }
    } else if(st.tab==4) {
        auto &r=st.draft.rules[st.item];
        if(id==reduce_open) {
            reduce_kind=r.reduction.kind();
            auto saved=live->config.rules[st.item].reduction;
            reduce_original_selected=reduce_kind==1?r.reduction.legacy_mean():saved.legacy_mean();
            reduce_original_available=saved.kind()==1 || r.reduction.legacy_mean();
            reduce_length=reduce_kind?(r.reduction.code-1)%3:0;
            st.picker=reduce_open;return;
        }
        if(id==edge_open) {edge_wait.open(r);return;}
        if(id==enable_id) r.enabled^=1;
        if(id==hours_open) {hours_picker.begin(r.hours);return;}
        if(id==choose_date && r.once_day) {
            int day=site_day(r,live->zone);
            int today=int((live->network.utc_ms+live->zone.delta())/day_ms);
            if(live->network.synced && !live->network.expired && day<today) day=today;
            open_month=first_of_month(day);st.picker=choose_date;return;
        }
        if(id==only_once && !r.once_day) {
            if(!live->network.synced || live->network.expired) {st.message="请先在设置中校时";return;}
            auto next=live->network.utc_ms/60000+60;
            if(!CalendarGuard::valid(next)) {st.message="时间超出设备范围";return;}
            r.trigger=Trigger::daily;r.hours={};r.once_day=uint32_t(next/1440);r.minute=uint16_t(next%1440);
            r.reduction={};r.hourly=r.sustain_s=r.count=r.weekdays=r.interval_s=0;memset(r.when,0,sizeof(r.when));memset(st.limits,0,sizeof st.limits);return;
        }
        if(id>choose_trigger && id<=choose_trigger+4) {
            auto kind=Trigger(id-choose_trigger);
            if(kind==r.trigger && !r.once_day) return;
            if(r.lead_s && (kind==Trigger::all || kind==Trigger::any)) {
                st.message="请先把开始前等待设为 0 秒，按读数触发请用持续达标";return;
            }
            r.once_day=0;
            r.trigger=kind;
            if(kind==Trigger::daily) {r.hourly=0;r.hours={};}
            if(kind==Trigger::daily || kind==Trigger::interval) {r.reduction={};r.sustain_s=0;r.count=0;memset(r.when,0,sizeof(r.when));memset(st.limits,0,sizeof st.limits);}
            if(kind!=Trigger::daily) r.weekdays=0;
            r.interval_s=kind==Trigger::interval?3600:0;
        }
        if(id>=weekday_id && id<weekday_id+7 && !r.once_day && r.trigger==Trigger::daily) {
            int days=live->zone.local_days(r.weekdays,r.minute);
            int next=(days?days:127)^(1<<(id-weekday_id));
            if(!next) st.message="至少保留一天";
            else r.weekdays=live->zone.utc_days(uint8_t(next==127?0:next),r.minute);
            return;
        }
        if(id==choose_actions) {group_pick.begin(r);st.picker=choose_actions;st.first=0;}
        if(id==add_condition || (id>=slot_id && id<slot_id+criteria)) {
            st.picker=choose_metric;st.first=0;st.criterion=id==add_condition?r.count:id-slot_id;
        }
        if(id>=selector && id<selector+r.count) {st.criterion=id-selector;st.picker=selector;return;}
        if(id>=run_id && id<run_id+9) {
            int j=(id-run_id)%3;
            st.criterion=j;st.number_text[0]=0;
            if(id<run_id+6) st.picker=id<run_id+3?trip_id:recover_id;
            else if(j<r.count) st.picker=drop_condition;
        }
    }
}
