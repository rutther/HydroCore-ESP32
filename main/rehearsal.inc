// A private copy drives the actual decision engine. No Submit, Flush or hardware callbacks.
enum { lab_open=440,lab_exit,lab_reset,lab_second,lab_finish,lab_cool,lab_minute,lab_sustain,lab_next,lab_phase,
       lab_pick=450,lab_di=460,lab_equal=466,lab_value=470,lab_poll=478,lab_boundary=479,lab_fail=480 };
static int64_t next_stage(const Config &cfg,const Schedule &steps,int64_t elapsed) {
    int64_t next=1000LL*steps.total;
    for(int n=0;n<steps.count;n++) {
        int j=steps.id[n];
        auto &a=cfg.commands[j];
        int64_t start=1000LL*steps.offset[n];
        if(elapsed>=start+1000LL*a.seconds) continue;
        auto edge=elapsed<start?start:start+1000LL*a.next_edge(unsigned((elapsed-start)/1000));
        if(edge<next) next=edge;
    }
    return next-elapsed;
}
static void lab_event(int id) {
    auto &lab=panel_history->lab;
    if(id==lab_exit) {lab.open=false;return;}
    const auto linked=origin_links();
    if(id==lab_open) {
        for(int i=0;i<plans;i++) if(live->config.rules[i].mask && in_scope(linked,4,i)) {lab.begin(live->config,i);break;}
        return;
    }
    if(!lab.open) return;
    if(id>=lab_pick && id<lab_pick+plans) {
        const int next=id-lab_pick;
        if(next!=lab.index && live->config.rules[next].mask && in_scope(linked,4,next)) lab.begin(live->config,next);
        return;
    }
    if(!in_scope(linked,4,lab.index) || !live->config.rules[lab.index].mask) {lab.open=false;return;}
    auto &cfg=lab.isolated;
    auto &r=cfg.rules[lab.index];
    if(id==lab_boundary && r.hours.days) {lab.begin(live->config,lab.index,true);return;}
    if(id==lab_reset) {lab.begin(live->config,lab.index);return;}
    if(id>=lab_di && id<lab_di+6) lab.di[(id-lab_di)/3]=int8_t((id-lab_di)%3-1);
    if(id>=lab_value && id<lab_value+2*r.count) {
        auto &c=r.when[(id-lab_value)/2];
        bool expanded=alarm_band(r) && (r.when[0].op().strict() || r.when[1].op().strict());
        lab.target(c)=(id-lab_value)%2?(expanded?trial_beyond(c):trial_trip(c)):recovery_value(r,(id-lab_value)/2);
    }
    if(id>=lab_equal && id<lab_equal+r.count) {
        auto &c=r.when[id-lab_equal];lab.target(c)=c.trip;
    }
    if(id==lab_fail) {
        lab.failed=!lab.failed;
        if(lab.failed && r.reduction.code) for(int j=0;j<r.count;j++) lab.due[source(cfg,r.when[j])]=lab.time;
    }
    int64_t delta=0;
    if(id==lab_sustain) {
        // One new simulated sample per step. Stop precisely on trigger.
        for(int t=0;t<60 && lab.engine.result().qualifying[lab.index];++t) lab.step(1000);
        return;
    }
    if(id==lab_next && r.trigger==Trigger::interval) {
        delta=lab.engine.result().interval_left[lab.index]*1000LL;
        if(!delta) return;
    }
    if(id==lab_poll && r.reduction.code) delta=lab.next_poll()-lab.time;
    if(id==lab_second) delta=1000;
    if(id==lab_minute) delta=60000-lab.time%60000;
    if(id==lab_phase) {
        const auto &result=lab.engine.result();
        if(result.state[lab.index]!=Decision::running) return;
        auto elapsed=lab.time-result.started_ms[lab.index];
        const Schedule steps(cfg,r);
        delta=next_stage(cfg,steps,elapsed);
    }
    if(id==lab_finish) {
        delta=longest_action(cfg,r)*1000LL;
        const auto &result=lab.engine.result();
        if(result.state[lab.index]!=Decision::running) return;
        if(result.state[lab.index]==Decision::running) {
            delta-=lab.time-result.started_ms[lab.index];
            if(delta<=0) return;
        }
    }
    if(id==lab_cool) {
        auto limit=lab.engine.result().limit_wait[lab.index];
        delta=(limit?limit:lab.engine.cooldown(lab.index,lab.time))*1000LL;
    }
    lab.step(delta);
}
static void rehearsal(lv_obj_t *root) {
    auto &lab=panel_history->lab;
    auto p=modal(root,984,564);
    lv_obj_set_style_bg_opa(lv_obj_get_parent(p),LV_OPA_COVER,0);
    char b[120];
    auto &cfg=lab.isolated;
    auto &r=cfg.rules[lab.index];
    auto &res=lab.engine.result();
    label(p,181,st.origin?23:35,215,"单计划推演 · 不驱动设备",sky,&hc18);
    if(st.origin) {
        if(st.origin<=channels) snprintf(b,sizeof b,"关联端子  %s",ports[st.origin-1]);
        else snprintf(b,sizeof b,"关联动作  %02d",st.origin-channels);
        label(p,181,49,215,b,ink,&hc16);
    }
    if(r.hours.days) {
        auto instant=lab.minute+lab.time/60000+live->zone.minutes;
        snprintf(b,sizeof(b),"推演  %s  %02d:%02d:%02d   %s",week_labels[(instant/1440+3)%7],
                int(instant/60%24),int(instant%60),int(lab.time/1000%60),zone_name());
        label(p,397,35,248,b,muted,&hc16);
        key(p,653,12,298,"从截止前 1 秒重试",lab_boundary);
    }
    key(p,22,12,145,"退出推演",lab_exit);
    const auto linked=origin_links();
    int slot=0;
    for(int i=0;i<plans;i++) if(cfg.rules[i].mask && in_scope(linked,4,i)) {
        const int x=22+(st.origin?slot++:i)*132;
        snprintf(b,sizeof(b),"计划 %02d",i+1);
        const auto &name=cfg.rules[i].name;
        if(!*name) key(p,x,71,124,b,lab_pick+i,i==lab.index);
        else {
            auto target=box(p,x,71,124,48,i==lab.index?ink:button,10,lab_pick+i);
            label(target,0,13,124,b,i==lab.index?bg:muted,&hc16,LV_TEXT_ALIGN_CENTER);
            label(target,0,34,124,name,i==lab.index?bg:ink,&hc16,LV_TEXT_ALIGN_CENTER);
        }
    }
    key(p,816,71,145,"重置推演",lab_reset);
    box(p,616,141,1,311,rule);
    const char *level[]={"未稳定","闭合","断开"};
    for(int i=0;i<2;i++) {
        int y=137+57*i;
        auto used=required_contact(cfg,r,i);
        if(used) label(p,73,y+24,135,used==1?"需闭合":used==2?"需断开":"联锁条件冲突",used==3?danger:muted,&hc16);
        label(p,22,y+24,70,i?"DI2":"DI1",muted);
        if(!used) {label(p,210,y+24,363,"本计划未使用",muted,&hc16);continue;}
        for(int j=0;j<3;j++) key(p,210+j*130,y,122,level[j],lab_di+i*3+j,lab.di[i]==j-1);
    }
    auto rest=res.interval_left[lab.index];
    if(r.trigger==Trigger::interval) {
        snprintf(b,sizeof b,"首次或恢复后等 %s      整组结束后再等 %s",RestText(r.interval_s).s,RestText(rest_after(r)).s);
        label(p,22,274,558,b,muted,&hc16);
        snprintf(b,sizeof b,"已推演 %s",RestText(unsigned(lab.time/1000)).s);
        label(p,22,309,558,b);
        if(rest) {
            if(r.lead_s) snprintf(b,sizeof(b),"下一组还有 %s     首步动作还有 %s",RestText(rest).s,RestText(rest+r.lead_s).s);
            else snprintf(b,sizeof(b),"下次启动剩余 %s",RestText(rest).s);
            label(p,22,355,552,b,sky,&hc20);
            if(lab.engine.cooldown(lab.index,lab.time))
                label(p,22,410,552,r.tail_s?"结束等待后，冷却与间隔同时计时":"冷却与间隔同时计时",muted,&hc16);
        } else if(res.state[lab.index]==Decision::interlock)
            label(p,22,355,560,"解除联锁后重新计算启动间隔",danger);
        else if(res.state[lab.index]==Decision::running) {
            auto remaining=longest_action(cfg,r)-unsigned((lab.time-res.started_ms[lab.index])/1000);
            snprintf(b,sizeof(b),"本组剩余 %s",RestText(remaining).s);
            label(p,22,355,552,b,sky,&hc20);
            if(r.cooldown_s>r.interval_s) label(p,22,410,552,"结束后按较长的冷却时间等待",muted,&hc16);
        }
    } else if(r.trigger==Trigger::daily) {
        auto m=local_minute((lab.minute+lab.time/60000)%1440);
        auto instant=lab.minute+lab.time/60000+live->zone.minutes;
        snprintf(b,sizeof(b),"%s %02u:%02u %s     推演时刻 %s %02d:%02d:%02d",WeekText(r,live->zone).s,local_minute(r.minute)/60,local_minute(r.minute)%60,zone_name(),week_labels[(instant/1440+3)%7],
                 int(m/60),int(m%60),int(lab.time/1000%60));
        if(r.once_day) {
            char due[17],now[17];iso_time(due,r.appointment()*60000);
            iso_time(now,lab.minute*60000+lab.time);
            snprintf(b,sizeof b,"计划时间    %s    %s",due,zone_name());
            label(p,22,282,548,b,muted,&hc16);
            snprintf(b,sizeof b,"推演时刻    %s:%02d    %s",now,int(lab.time/1000%60),zone_name());
            label(p,22,322,548,b,sky);
        } else label(p,22,305,566,b);
        key(p,22,358,177,"下一分钟",lab_minute,false,sky);
    } else if(alarm_band(r)) {
        const BandText band(r);
        auto &low=r.when[band.lo],&high=r.when[band.hi];
        const auto &f=lookup(low.protocol)->field[low.metric];
        float v=lab.target(low);
        snprintf(b,sizeof b,"%s    地址 %u",f.title,low.address);
        label(p,22,r.reduction.code?281:292,240,b,ink,&hc20);
        if(r.reduction.code) snprintf(b,sizeof b,"触发  %s %s 或 %s %s",low.op().symbol(),ReadingText(low.trip).s,high.op().symbol(),ReadingText(high.trip).s);
        else snprintf(b,sizeof b,"当前  %s %s",ReadingText(v).s,f.unit);
        label(p,265,r.reduction.code?281:292,325,lab.failed?"模拟断线":b,lab.failed?danger:r.reduction.code?muted:sky,&hc20,LV_TEXT_ALIGN_RIGHT);
        if(r.reduction.code) {
            snprintf(b,sizeof b,"共同恢复范围   %s",band.range);label(p,22,312,358,b,muted,&hc16);
            snprintf(b,sizeof b,"下次采样值  %s %s",ReadingText(v).s,f.unit);
            label(p,22,348,358,lab.failed?"下次采样值  —":b,ink,&hc16);
        } else {
            snprintf(b,sizeof b,"共同恢复范围   %s",band.range);label(p,22,338,358,b,muted,&hc16);
        }
        auto state=res.state[lab.index];
        if(r.reduction.code) {
            if(res.gathered[lab.index]==r.reduction.count()) snprintf(b,sizeof b,"%s  %s",r.reduction.title(),MeanText(r,res,lab.index,0,true).s);
            else snprintf(b,sizeof b,"%s   —",r.reduction.title());
        }
        else if(state==Decision::ready && r.sustain_s) snprintf(b,sizeof b,"同一方向持续 %u 秒",r.sustain_s);
        else {
            snprintf(b,sizeof b,"%s %s 或 %s %s",low.op().symbol(),ReadingText(low.trip).s,high.op().symbol(),ReadingText(high.trip).s);
            if(!fits(b,&hc16,206)) strcpy(b,"满足任一条件即触发");
        }
        label(p,382,r.reduction.code?348:338,208,b,r.reduction.code?sky:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        if(r.reduction.code && res.gathered[lab.index]) {
            unsigned count=res.gathered[lab.index];
            strcpy(b,count>3?"最后 3 次    ":"已采读数    ");
            for(int n=count>3?2:int(count)-1;n>=0;--n) {
                float part;
                if(!lab.history.recent(source(cfg,low),unsigned(n),low.metric,part)) break;
                snprintf(b+strlen(b),sizeof(b)-strlen(b),"%s%s",ReadingText(part).s,n?"   /   ":"");
            }
            label(p,22,448,590,b,muted,&hc16);
        }
        int first=lab.failed?0:lab_value;
        if(low.op().strict() || high.op().strict()) {
            auto choice=[&](int col,int id,const char *title,float value,bool marked) {
                auto o=box(p,22+col*116,376,106,52,marked?ink:button,10,first?id:0);
                label(o,1,14,104,title,marked?bg:muted,&hc16,LV_TEXT_ALIGN_CENTER);
                label(o,1,37,104,ReadingText(value).s,marked?bg:first?sky:muted,&hc16,LV_TEXT_ALIGN_CENTER);
            };
            choice(0,lab_value+2*band.lo+1,"低于下限",trial_beyond(low),first && v==trial_beyond(low));
            choice(1,lab_equal+band.lo,"等于下限",low.trip,first && v==low.trip);
            choice(2,lab_value+2*band.lo,"恢复",low.recover,first && v>=low.recover && v<=high.recover);
            choice(3,lab_equal+band.hi,"等于上限",high.trip,first && v==high.trip);
            choice(4,lab_value+2*band.hi+1,"高于上限",trial_beyond(high),first && v==trial_beyond(high));
        } else {
            snprintf(b,sizeof b,"下限 %s %s",low.op().symbol(),ReadingText(low.trip).s);
            key(p,22,376,184,b,first?first+band.lo*2+1:0,first && v==trial_trip(low),first?sky:muted);
            snprintf(b,sizeof b,"恢复  %s",ReadingText(low.recover).s);
            key(p,215,376,184,b,first?first+band.lo*2:0,first && v>=low.recover && v<=high.recover,first?sky:muted);
            snprintf(b,sizeof b,"上限 %s %s",high.op().symbol(),ReadingText(high.trip).s);
            key(p,408,376,184,b,first?first+band.hi*2+1:0,first && v==trial_trip(high),first?sky:muted);
        }
    } else {
        if(r.sustain_s) snprintf(b,sizeof(b),"%s连续 %u 秒",r.trigger==Trigger::all?"全部":"同一项",r.sustain_s);
        else strcpy(b,r.trigger==Trigger::all?"须满足全部条件":"满足任一条件即可");
        label(p,22,273,185,lab.failed?"模拟断线 · 条件无效":b,lab.failed?danger:muted,&hc16);
        bool strict=false;
        for(int j=0;j<r.count;j++) strict|=r.when[j].op().strict();
        if(strict) label(p,210,273,376,"选择推演读数",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        else {
            label(p,408,273,185,r.count>1?"全部恢复后再触发":"测量恢复值",muted,&hc16);
            label(p,214,273,176,"测量触发值",muted,&hc16);
        }
        for(int j=0;j<r.count;j++) {
            auto &c=r.when[j];auto &f=lookup(c.protocol)->field[c.metric];
            float v=lab.target(c);
            int y=291+55*j;
            snprintf(b,sizeof(b),"%s  地址 %u  %s",f.title,c.address,f.unit);
            label(p,22,r.reduction.code?y+12:y+24,184,b,lab.failed?danger:ink,&hc16);
            if(r.reduction.code) {
                if(res.gathered[lab.index]==r.reduction.count()) snprintf(b,sizeof b,"%s %s",r.reduction.title(),MeanText(r,res,lab.index,j,false).s);
                else snprintf(b,sizeof b,"%s  —",r.reduction.title());
                label(p,22,y+36,184,b,sky,&hc16);
            }
            auto reset=recovery_value(r,j);
            if(c.op().strict()) {
                const float options[]={trial_trip(c),c.trip,reset};
                const char *names[]={c.op().low()?"低于":"高于","等于","恢复"};
                const int ids[]={lab_value+j*2+1,lab_equal+j,lab_value+j*2};
                for(int i=0;i<3;i++) {
                    bool marked=!lab.failed && v==options[i];
                    auto o=box(p,210+128*i,y,120,48,marked?ink:button,10,lab.failed?0:ids[i]);
                    label(o,1,12,118,names[i],marked?bg:muted,&hc16,LV_TEXT_ALIGN_CENTER);
                    label(o,1,34,118,ReadingText(options[i]).s,marked?bg:lab.failed?muted:sky,&hc16,LV_TEXT_ALIGN_CENTER);
                }
                continue;
            }
            if(reset==c.recover) snprintf(b,sizeof(b),"%s %s",c.op().low()?"≥":"≤",ReadingText(c.recover).s);
            else snprintf(b,sizeof(b),"共同恢复 %s",ReadingText(reset).s);
            key(p,404,y,184,b,lab.failed?0:lab_value+j*2,!lab.failed && v==reset,lab.failed?muted:ink);
            snprintf(b,sizeof(b),"%s %s",c.op().symbol(),ReadingText(c.trip).s);
            key(p,210,y,184,b,lab.failed?0:lab_value+j*2+1,!lab.failed && v==trial_trip(c),lab.failed?muted:ink);
        }
    }
    auto d=res.state[lab.index];
    bool bad=d==Decision::interlock || d==Decision::invalid || d==Decision::contradiction || d==Decision::too_late;
    snprintf(b,sizeof(b),"推演 %lld 秒    %s",(long long)(lab.time/1000),describe(d));
    if(r.trigger==Trigger::interval) snprintf(b,sizeof(b),"%s",describe(d));
    if(d==Decision::running) {
        auto elapsed=(lab.time-res.started_ms[lab.index])/1000;
        if(elapsed) snprintf(b,sizeof(b),"本组已过 %lld 秒    模拟执行中",(long long)elapsed);
        else strcpy(b,"刚触发    模拟执行中");
    }
    const Schedule steps(cfg,r);
    if(r.sequence && d==Decision::running) {
        auto elapsed=(lab.time-res.started_ms[lab.index])/1000;
        for(int n=0;n<steps.count;n++) {
            int j=steps.id[n];
            auto &a=cfg.commands[j];
            int wait=int(steps.offset[n])-int(elapsed);
            if(wait+a.seconds<=0) continue;
            if(wait>0) snprintf(b,sizeof(b),"步间等待 · %d 秒后启动 %s",wait,ports[a.target-1]);
            else snprintf(b,sizeof(b),"第 %d 步 · %s 剩余 %d 秒",n+1,ports[a.target-1],wait+a.seconds);
            break;
        }
    }
    auto left=res.qualifying[lab.index];
    if(r.hours.days && d!=Decision::running) snprintf(b,sizeof(b),"%s",describe(d));
    if(r.trigger==Trigger::interval) {
        if(d==Decision::waiting && rest) strcpy(b,r.lead_s?"下一组倒计时":"启动倒计时");
        if(d==Decision::complete) strcpy(b,"本轮已完成");
    }

    bool recovering=r.reduction.code && d==Decision::invalid && !lab.failed;
    if(recovering) {strcpy(b,"通信恢复 · 等待首条读数");bad=false;}
    if(r.reduction.code && d==Decision::invalid && lab.failed) strcpy(b,"仪表断线 · 模拟输出已停");
    if(r.reduction.code && d==Decision::running && !r.sequence)
        snprintf(b,sizeof b,"推演 %lld 秒    模拟执行中",(long long)(lab.time/1000));
    if(d==Decision::running && !r.sequence) {
        bool on=false;
        for(auto duty:res.duty) on|=duty>0;
        if(!on) snprintf(b,sizeof b,"本组已过 %lld 秒    间歇停顿",(long long)((lab.time-res.started_ms[lab.index])/1000));
    }
    if(r.trigger==Trigger::daily && d!=Decision::running) {
        using Outcome=Rehearsal::Appointment;
        if(lab.appointment==Outcome::skipped) {strcpy(b,"定时已跳过 · 不补执行");bad=true;}
        else if(lab.appointment==Outcome::interrupted) {strcpy(b,"执行中断 · 不自动续跑");bad=true;}
        else if(lab.appointment==Outcome::completed) strcpy(b,"本次执行已完成");
        else if(lab.time<60000) snprintf(b,sizeof b,"距计划时刻还有 %lld 秒",(long long)((60000-lab.time+999)/1000));
    }
    if(d==Decision::limited) snprintf(b,sizeof(b),"近 60 分钟已启动 %u 次",r.hourly);
    if(left) snprintf(b,sizeof(b),"持续达标  %u / %u 秒",unsigned(r.sustain_s-left),unsigned(r.sustain_s));
    if(res.before_left[lab.index]) snprintf(b,sizeof b,"开始前等待 · 还剩 %u 秒",res.before_left[lab.index]);
    if(res.after_left[lab.index]) snprintf(b,sizeof b,"结束后等待 · 还剩 %u 秒",res.after_left[lab.index]);
    if(d==Decision::cooldown && r.tail_s) strcpy(b,"通道保护中");
    const bool countdown=r.trigger==Trigger::daily && lab.time<60000;
    label(p,638,159,321,b,countdown?ink:bad?danger:sky,&hc20);
    int row=0;
    auto remain=lab.engine.cooldown(lab.index,lab.time);
    if(r.trigger==Trigger::daily && !remain && lab.overlapping && d==Decision::running)
        label(p,638,194,319,"上次仍在执行 · 本次已跳过",danger,&hc16);
    else if(r.trigger==Trigger::daily && !remain && d!=Decision::limited && lab.blocked_inputs) {
        if(lab.blocked_inputs==3)
            snprintf(b,sizeof b,"当时 DI1 %s · DI2 %s",level[lab.blocked_levels[0]+1],level[lab.blocked_levels[1]+1]);
        else {
            int input=lab.blocked_inputs==2;
            if(lab.blocked_levels[input]==lab.di[input])
                snprintf(b,sizeof b,"DI%d %s · 联锁阻止",input+1,level[lab.di[input]+1]);
            else snprintf(b,sizeof b,"当时 DI%d %s · 当前%s",input+1,level[lab.blocked_levels[input]+1],level[lab.di[input]+1]);
        }
        label(p,638,194,319,b,muted,&hc16);
    } else if(r.trigger==Trigger::daily && !remain && d==Decision::expired)
        label(p,638,194,319,describe(d),danger,&hc16);
    else if((d==Decision::collecting || recovering) && !remain) {
        snprintf(b,sizeof b,recovering?"重新连续采集  %u / %u 次":"连续采集  %u / %u 次",res.gathered[lab.index],r.reduction.count());
        label(p,638,194,319,b,muted,&hc16);
    }
    else if(d==Decision::contradiction) {
        auto issue=condition_conflict(r);
        snprintf(b,sizeof(b),"第 %d、%d 项%s范围不相交",issue.first,issue.second,issue.recovery?"恢复":"触发");
        label(p,638,194,319,b,danger,&hc16);
    }
    else if(d==Decision::too_late) {
        snprintf(b,sizeof(b),r.interval_s?"等待与执行合计超时，整组需 %s":"整组需要 %s，无法启动",RestText(steps.total).s);
        label(p,638,194,319,b,muted,&hc16);
    }
    else if(left) label(p,638,194,319,r.trigger==Trigger::all?"全部条件需同时持续满足":"同一条件需连续满足",muted,&hc16);
    else if(!remain && d==Decision::running && (r.count==1 || alarm_band(r)) && lab.fired>=0) {
        auto &hit=r.when[lab.fired];
        snprintf(b,sizeof b,"触发时 %s%s%s %s %s",r.reduction.code?r.reduction.title():"",r.reduction.code?" ":"",
                 ReadingText(lab.at_trigger).s,hit.op().symbol(),ReadingText(hit.trip).s);
        if(!fits(b,&hc16,319)) snprintf(b,sizeof b,"触发时 %s %s %s",ReadingText(lab.at_trigger).s,hit.op().symbol(),ReadingText(hit.trip).s);
        if(r.reduction.displayed() && lab.at_trigger==hit.trip && lab.trigger_side)
            snprintf(b,sizeof b,"触发时均值略%s %s",hit.op().low()?"低于":"高于",ReadingText(hit.trip).s);
        label(p,638,194,319,b,muted,&hc16);
    }
    else if(!remain && !left && r.reduction.code && alarm_band(r) && d==Decision::ready) {
        snprintf(b,sizeof b,"%s尚未越限",r.reduction.title());
        label(p,638,194,319,b,muted,&hc16);
    }
    else if(!remain && r.count && d==Decision::ready) {
        const char *why=r.reduction.code?"等待计算结果满足触发条件":"等待读数满足触发条件";
        if((r.count==1 || alarm_band(r)) && !r.reduction.code)
            for(int j=0;j<r.count;j++) if(r.when[j].op().strict() && lab.target(r.when[j])==r.when[j].trip)
                why="等于阈值，未触发";
        label(p,638,194,319,why,muted,&hc16);
    }
    if(!remain && alarm_band(r) && (d==Decision::waiting || d==Decision::complete)) {
        snprintf(b,sizeof b,"等待读数回到 %s",BandText(r).range);
        label(p,638,194,319,b,muted,&hc16);
    } else if(!remain && r.count && d==Decision::waiting) {
        int first=-1,missing=0;
        for(int j=0;j<r.count;j++) {
            auto &c=r.when[j];
            int side=res.recovery_side[lab.index][j];
            if(c.op().low()?side<0:side>0) { if(first<0) first=j; ++missing; }
        }
        if(missing==1) {
            auto &c=r.when[first];
            snprintf(b,sizeof(b),"等待地址 %u 的 %s %s %s",c.address,lookup(c.protocol)->field[c.metric].title,c.op().low()?"≥":"≤",ReadingText(c.recover).s);
        } else snprintf(b,sizeof(b),"等待 %d 项读数恢复",missing);
        label(p,638,194,319,b,muted,&hc16);
    }
    if(!remain && d==Decision::limited) {
        snprintf(b,sizeof(b),"还需等 %s",RestText(res.limit_wait[lab.index]).s);
        label(p,638,194,319,b,muted,&hc16);
    }
    if(remain) {
        if(r.tail_s) snprintf(b,sizeof b,"通道保留 %s",RestText(unsigned(remain)).s);
        else if(r.trigger==Trigger::interval) snprintf(b,sizeof b,"冷却剩余 %s",RestText(unsigned(remain)).s);
        else snprintf(b,sizeof(b),"冷却剩余 %lld 秒",(long long)remain);
        label(p,638,194,319,b,muted,&hc16);
    }
    for(int n=0;n<steps.count;n++) {
        int j=steps.id[n];
        auto &a=cfg.commands[j];
        int k=a.target-1;
        auto &binding=cfg.bindings[k];
        int y=231+38*row++;
        const bool numbered=r.visits && steps.ambiguous(cfg);
        if(numbered) snprintf(b,sizeof b,"%d · %s 动作%02d",n+1,ports[k],j+1);
        else if(r.sequence) snprintf(b,sizeof(b),"%d · %s",n+1,ports[k]);
        else snprintf(b,sizeof(b),"%s  %s",ports[k],loads[int(binding.load)]);
        const bool solo=r.trigger==Trigger::daily && steps.count==1;
        char port[48];
        if(solo) snprintf(port,sizeof port,"%.42s",b);
        else if(numbered) {
            if(!fits(b,&hc16,110)) snprintf(b,sizeof b,"第%d步 动作%02d",n+1,j+1);
            label(p,638,y,110,b,ink,&hc16);
        } else label(p,638,y,113,b);
        const auto active_duty=(!r.visits || res.step[lab.index]==n+1)?res.duty[k]:0;
        int64_t phase=lab.time-res.started_ms[lab.index]-1000LL*steps.offset[n];
        if(res.before_left[lab.index] || res.after_left[lab.index]) strcpy(b,"等待中 · 无输出");
        else if(a.patterned() && d==Decision::running && phase>=0 && phase<1000LL*a.seconds) {
            unsigned t=unsigned(phase/1000);
            auto next=a.next_edge(t)-t;
            unsigned remain=a.seconds-unsigned(phase/1000);
            snprintf(b,sizeof b,"%s · %u 秒后%s",active_duty?"模拟吸合":"间歇停顿",next>=remain?remain:next,
                     next>=remain?(r.tail_s?"停":"结束"):active_duty?"停":"开");
        } else if(active_duty && k<4) {
            if(r.reduction.code && binding.guard==Guard::none) snprintf(b,sizeof b,"模拟吸合 · 共 %u 秒",a.seconds);
            else if(binding.guard>Guard::none) {
                int i=binding.guard>=Guard::d2_open;
                snprintf(b,sizeof(b),"DI%d %s · 模拟吸合",i+1,level[lab.di[i]+1]);
            } else strcpy(b,"模拟吸合");
        }
        else if(active_duty) snprintf(b,sizeof(b),"模拟 %u%%",active_duty);
        else if(r.sequence && d==Decision::running) {
            int64_t before=res.started_ms[lab.index]+1000LL*steps.offset[n]-lab.time;
            if(before>0) snprintf(b,sizeof(b),"%lld 秒后启动",(long long)((before+999)/1000));
            else strcpy(b,"本步已结束");
        }
        else if(binding.contact==Contact::nc) strcpy(b,"常闭锁定");
        else if(binding.guard>Guard::none) {
            int i=binding.guard>=Guard::d2_open;
            bool blocked=lab.di[i]<0 || lab.di[i]==(binding.guard==Guard::d1_open || binding.guard==Guard::d2_open);
            if(blocked && solo && lab.blocked_inputs && !remain) strcpy(b,"无输出");
            else if(blocked) snprintf(b,sizeof(b),"DI%d %s · 禁止",i+1,level[lab.di[i]+1]);
            else strcpy(b,"无输出");
        } else strcpy(b,d==Decision::interlock?"随组停止":"无输出");
        if(solo) {
            char line[176];snprintf(line,sizeof line,"%s   ·   %s",port,b);
            if(fits(line,&hc18,319)) label(p,638,y,319,line,active_duty?sky:d==Decision::interlock?danger:ink,&hc18);
            else {
                label(p,638,y,319,port,ink,&hc18);
                label(p,638,y+33,319,b,active_duty?sky:d==Decision::interlock?danger:muted,&hc16);
            }
        } else label(p,749,y,207,b,active_duty?sky:bad?danger:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    if(lab.fired>=0 && alarm_band(r) && !lab.failed && (d==Decision::waiting || d==Decision::complete)) {
        const auto &hit=r.when[lab.fired];
        if(r.reduction.displayed() && lab.at_trigger==hit.trip && lab.trigger_side)
            snprintf(b,sizeof b,"上次触发时均值略%s %s",lab.trigger_side<0?"低于":"高于",ReadingText(hit.trip).s);
        else snprintf(b,sizeof b,"上次触发  %s %s %s",ReadingText(lab.at_trigger).s,hit.op().symbol(),ReadingText(hit.trip).s);
        label(p,638,443,320,b,muted,&hc16);
    }
    box(p,22,466,938,1,rule);
    if(d==Decision::outside) {
        label(p,22,513,850,"工作时段已结束，点「重置推演」从时段起点推演",muted,&hc16);
        return;
    }
    if(r.count) key(p,22,489,173,lab.failed?"恢复模拟通信":"模拟全部仪表断线",lab_fail,false,lab.failed?sky:danger);
    bool ending=d==Decision::running && 1000LL*steps.total-(lab.time-res.started_ms[lab.index])==1000;
    bool staged=r.sequence || r.bordered();
    for(int n=0;n<steps.count;n++) staged|=cfg.commands[steps.id[n]].patterned();
    if(ending && staged) {
        key(p,210,489,383,"推进 1 秒结束",lab_second,false,sky);
        return;
    }
    key(p,210,489,141,ending?"推进 1 秒结束":"推进 1 秒",lab_second);
    if(r.reduction.code && !lab.failed && d!=Decision::running && !remain && d!=Decision::limited && d!=Decision::too_late && d!=Decision::contradiction) {
        snprintf(b,sizeof b,"推进 %lld 秒至下次采集",(long long)((lab.next_poll()-lab.time)/1000));
        key(p,640,489,320,b,lab_poll,false,sky);
    }
    if(d==Decision::limited) {
        snprintf(b,sizeof(b),"快进 %s 至解除限次",RestText(res.limit_wait[lab.index]).s);
        key(p,364,489,358,b,lab_cool,false,sky);
        return;
    }
    if(d==Decision::too_late || d==Decision::contradiction) return;
    if(staged && d==Decision::running) {
        auto elapsed=lab.time-res.started_ms[lab.index];
        if(elapsed+next_stage(cfg,steps,elapsed)<1000LL*steps.total) {
            key(p,364,489,229,"下一阶段",lab_phase,false,sky);
            key(p,640,489,320,"快进至本组结束",lab_finish);
        } else if(r.bordered()) key(p,640,489,320,"快进至本组结束",lab_finish,false,sky);
        else key(p,364,489,229,"快进至本组结束",lab_finish,false,sky);
        return;
    }
    if(left) snprintf(b,sizeof(b),"继续推演 %u 秒",left>60?60:unsigned(left));
    if(r.trigger==Trigger::interval) {
        if(rest || d==Decision::running)
            key(p,364,489,298,rest?(r.lead_s?"快进至下一组":"快进至下次启动"):"快进至本组结束",rest?lab_next:lab_finish,false,sky);
    } else if(left>1) key(p,364,489,229,b,lab_sustain,false,sky);
    else if(d==Decision::running && 1000LL*steps.total-(lab.time-res.started_ms[lab.index])>1000)
        key(p,364,489,229,"快进至本组结束",lab_finish,false,sky);
    if(remain>1 && !left && r.trigger!=Trigger::interval) {
        snprintf(b,sizeof(b),r.tail_s?"快进至保护结束  %lld 秒":"快进至冷却结束  %lld 秒",(long long)remain);
        key(p,640,489,320,b,lab_cool);
    }
}
