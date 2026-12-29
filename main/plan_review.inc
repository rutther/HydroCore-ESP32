// Called only with a fully validated draft. Render the exact conditions and loads together.
static void plan_review(lv_obj_t *root) {
    const auto &cfg=st.draft;
    const auto &r=cfg.rules[st.item];
    bool daily=r.trigger==Trigger::daily;
    bool interval=r.trigger==Trigger::interval;
    int shift=r.hours.days?34:0;
    const int count=Order(r).count;
    const int base_height=226+shift+36*(((daily || interval)?1:r.count)+count);
    // Keep the confirmation button fixed when supplementing an existing
    // layout. Dense schedules borrow space from the output row gaps.
    const int pitch=r.count && base_height>534?31:36;
    const int h=base_height+(r.count?30:0)-(36-pitch)*count;
    const int extra=(r.varied() || r.visits || (r.bordered() && r.sequence))?96:0;
    auto p=modal(root,904+extra,h);
    if(r.count) lv_obj_set_y(p,(600-base_height)/2-(h-base_height));
    char b[168];
    snprintf(b,sizeof(b),"计划 %02d   /   %s",st.item+1,live->config_fault?"只读副本":live->config.rules[st.item].enabled?"更新模拟计划":"启用模拟计划");
    if(*r.name) snprintf(b,sizeof b,r.sequence?"计划 %02d   %s   ·   %d 步%s":"计划 %02d   %s   ·   %d 路%s",st.item+1,r.name,count,count==1?"":r.sequence?"依次启动":"同时启动");

    label(p,24,34,375,b,ink,*r.name?&hc16:&hc20);
    const WaitText cooldown(r.cooldown_s);
    snprintf(b,sizeof(b),r.once_day?(r.tail_s?"整组结束后通道冷却 %s":"动作结束后通道冷却 %s"):(daily || interval)?"冷却 %s":"通道冷却 %s · 全部恢复后可再触发",cooldown.s);
    if(!r.cooldown_s && !daily && !interval) strcpy(b,"全部读数恢复后才可再次触发");
    if(alarm_band(r) && !r.cooldown_s) strcpy(b,"回到共同恢复范围后才可再次触发");
    if(r.reduction.kind()==1 && !r.cooldown_s) strcpy(b,alarm_band(r)?"均值回到共同恢复范围后才可再次触发":"各项均值恢复后才可再次触发");
    if(r.hourly) snprintf(b,sizeof(b),"最近 60 分钟最多 %u 次 · 冷却 %s",r.hourly,cooldown.s);
    const bool uncertain=live->config_fault && !live->recoverable && live->attempted.baud;
    if(uncertain) {
        if(st.uncertain_plan==st.item+1 && st.prior_address && st.intended_address)
            snprintf(b,sizeof b,"原地址 %u   ·   拟改为 %u   ·   保存未确认",st.prior_address,st.intended_address);
        else strcpy(b,"保存未确认 · 自动调度已停");
    }
    const bool impact=restarts_plans();
    label(p,410+extra,impact?21:34,470,b,uncertain?danger:muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    if(impact) label(p,410+extra,46,470,save_impact(b,sizeof b),danger,&hc16,LV_TEXT_ALIGN_RIGHT);
    box(p,24,62,856+extra,1,rule);
    const auto timing=shift?first_cycle_seconds(cfg,r):0u;
    const bool tight=shift && timing>=60u*r.hours.span;
    if(shift) {
        snprintf(b,sizeof(b),"%s   %s    /    截止时整组停止",HoursText(r.hours,live->zone).s,zone_name());
        label(p,24,85,528,b,sky,&hc16);
        if(tight) snprintf(b,sizeof b,"估计需 %s，剩余时间不足不启动",RestText(timing).s);
        else strcpy(b,"剩余时间不够整组执行时不启动");
        label(p,554,85,324,b,tight?danger:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    bool separate=false;
    if(r.count) {
        int slot[criteria]{},n=0;
        for(int j=0;j<r.count;j++) {
            const int k=source(cfg,r.when[j]);
            bool found=false;
            for(int i=0;i<n;i++) if(slot[i]==k) found=true;
            if(k>=0 && !found) slot[n++]=k;
        }
        bool equal=n>0;
        for(int i=1;i<n;i++) equal&=cfg.sensors[slot[i]].period_s==cfg.sensors[slot[0]].period_s;
        if(equal) {
            const auto &s=cfg.sensors[slot[0]];
            unsigned period=s.period_s;
            if(n>1) snprintf(b,sizeof b,"全部 %d 台仪表    每 %u 秒采样    读数有效期 %u 秒",n,period,period*2);
            else if(alarm_band(r) && previous_address(r,0) && previous_address(r,0)==previous_address(r,1))
                snprintf(b,sizeof b,"每 %u 秒采样    读数有效期 %u 秒",period,period*2);
            else if(alarm_band(r) && (previous_address(r,0) || previous_address(r,1))) {
                unsigned a=previous_address(r,0),c=previous_address(r,1);
                snprintf(b,sizeof b,"地址 %u、%u → %u    每 %u 秒采样    读数有效期 %u 秒",a?a:s.address,c?c:s.address,s.address,period,period*2);
            } else snprintf(b,sizeof b,"地址 %u    每 %u 秒采样    读数有效期 %u 秒",s.address,period,period*2);
            if(r.reduction.code)
                snprintf(b+strlen(b),sizeof b-strlen(b),"    %u 次读数首末间隔 %u 秒",r.reduction.count(),period*(r.reduction.count()-1));
            label(p,24,85+shift,856,b,ink,&hc16);
        } else {
            separate=true;
        }
        if(!separate) shift+=30;
    }
    int y=124+shift;
    if(interval) {
        snprintf(b,sizeof(b),(r.sequence || r.bordered())?"间隔循环    整组用时 %s    两次启动至少相隔 %s":"间隔循环    各路到时停止，最长 %s    两次启动至少相隔 %s",
                 RestText(longest_action(cfg,r)).s,RestText(longest_action(cfg,r)+rest_after(r)).s);
        label(p,24,89+shift,836,b,sky,&hc16);
        snprintf(b,sizeof(b),"首次或恢复后等 %s      整组结束后再等 %s",RestText(r.interval_s).s,
                 RestText(rest_after(r)).s);
        label(p,24,y,844,b,ink);
        y+=36;
    } else if(daily) {
        label(p,24,89,600,r.once_day?"仅一次":"触发时间",muted,&hc16);
        unsigned when=local_minute(r.minute);
        snprintf(b,sizeof(b),"%s  %02u:%02u   %s",WeekText(r,live->zone).s,when/60,when%60,zone_name());
        label(p,24,y,482,b,ink);
        if(!live->network.synced || live->network.expired)
            label(p,510,y,369,"校时前不触发",danger);
        else if(r.once_day) label(p,510,y,369,invalid_time(r)?"已到期":"错过不补做",invalid_time(r)?danger:muted);
        else {
            char date[17];
            iso_time(date,60000LL*next_due_minute(r,live->network.utc_ms/60000));
            snprintf(b,sizeof(b),"下个定时点    %s",date);
            label(p,510,y,369,b,sky);
        }
        y+=36;
    } else if(alarm_band(r)) {
        const BandText band(r);auto &low=r.when[band.lo],&high=r.when[band.hi];
        const auto &f=lookup(low.protocol)->field[low.metric];
        unsigned prior=previous_address(r,band.lo);
        if(prior && prior==previous_address(r,band.hi)) {
            snprintf(b,sizeof b,"%s  地址 %u → %u  %s",f.title,prior,low.address,f.unit);
            if(!fits(b,&hc16,285)) snprintf(b,sizeof b,"%s  %u → %u  %s",f.title,prior,low.address,f.unit);
        } else snprintf(b,sizeof b,"%s   地址 %u   %s",f.title,low.address,f.unit);
        label(p,24,89+shift,285,b,sky,&hc16);
        if(r.sustain_s) snprintf(b,sizeof b,"同一方向连续满足 %u 秒",r.sustain_s);
        else strcpy(b,"满足任一条件即触发");
        label(p,24,y+7,274,b,ink,&hc16);
        snprintf(b,sizeof b,"触发范围   ·   %s%s",r.reduction.title(),r.reduction.legacy_mean()?"算法":r.reduction.basis());
        label(p,300,89+shift,282,b,muted,&hc16);
        snprintf(b,sizeof b,"%s %s  或  %s %s",low.op().symbol(),ReadingText(low.trip).s,high.op().symbol(),ReadingText(high.trip).s);
        label(p,300,y+7,286,b,ink,fits(b,&hc20,286)?&hc20:&hc16);
        label(p,593,89+shift,277,"共同恢复范围",muted,&hc16);
        label(p,593,y+7,277,band.range,ink);
        y+=72;
    } else {
        const char *kind=r.trigger==Trigger::all?"全部":"任一";
        if(r.sustain_s) snprintf(b,sizeof(b),"%s连续满足 %u 秒",r.trigger==Trigger::all?"全部同时":"任一项独立",r.sustain_s);
        else snprintf(b,sizeof(b),"%s满足时触发",kind);
        box(p,14,73+shift,876+extra,32,button);
        label(p,24,89+shift,268,b,sky,&hc16);
        if(r.reduction.code) snprintf(b,sizeof b,"触发值   ·   %s%s",r.reduction.title(),r.reduction.legacy_mean()?"算法":r.reduction.basis());
        else strcpy(b,"触发阈值");
        label(p,300,89+shift,282,b,muted,&hc16);
        label(p,593,89+shift,286,r.hourly?"恢复值 · 全部恢复后才能再触发":"恢复值",muted,&hc16);
        const int row=36+(separate?30/r.count:0);
        if(separate) y-=7;
        for(int j=0;j<r.count;j++,y+=row) {
            const auto &c=r.when[j];
            const auto &f=lookup(c.protocol)->field[c.metric];
            unsigned prior=previous_address(r,j);
            if(prior) snprintf(b,sizeof b,"%s  地址 %u → %u",f.title,prior,c.address);
            else snprintf(b,sizeof(b),"%s  ·  地址 %u",f.title,c.address);
            label(p,24,y,270,b,prior?uint32_t(sky):uint32_t(ink),prior && !fits(b,&hc18,270)?&hc16:&hc18);
            const auto *old=base_condition(r,j);
            for(int q=0;q<2;q++) {
                const int width=q?286:282;
                const auto value=q?c.recover:c.trip;
                const char *op=q?(c.op().low()?"≥":"≤"):c.op().symbol();
                bool change=old && (value!=(q?old->recover:old->trip) ||
                    (q?c.op().low()!=old->op().low():c.comparison!=old->comparison));
                if(change) {
                    const char *was=q?(old->op().low()?"≥":"≤"):old->op().symbol();
                    snprintf(b,sizeof b,"%s %s → %s %s %s",was,ReadingText(q?old->recover:old->trip).s,op,ReadingText(value).s,f.unit);
                }
                if(!change || !fits(b,&hc16,width))
                    snprintf(b,sizeof b,"%s %s %s",op,ReadingText(value).s,f.unit);
                label(p,q?593:300,y,width,b,change?sky:ink,change && !fits(b,&hc18,width)?&hc16:&hc18);
            }
            if(separate) {
                const int k=source(cfg,c);
                if(k<0) continue;
                unsigned period=cfg.sensors[k].period_s;
                snprintf(b,sizeof b,"每 %u 秒采样",period);
                label(p,24,y+21,270,b,muted,&hc16);
                if(r.reduction.code) {
                    snprintf(b,sizeof b,"%u 次读数首末间隔 %u 秒",r.reduction.count(),period*(r.reduction.count()-1));
                    label(p,300,y+21,282,b,muted,&hc16);
                }
                snprintf(b,sizeof b,"读数有效期 %u 秒",period*2);
                label(p,593,y+21,286,b,muted,&hc16);
            }
        }
        if(separate) y+=7;
    }
    box(p,14,y,876+extra,32,button);
    const int xs[]={24,106,270,352,578,661+extra};
    if(extra) label(p,661,y+16,94,"到下步等待",muted,&hc16);
    bool timed=false;
    for(int i=0;i<actions;++i) if((r.mask&(1u<<i)) && cfg.commands[i].patterned()) timed=true;
    const char *columns[]={r.sequence?"步 / 动作":"动作","执行器","接线",timed?"运行方式（秒）":"运行方式",r.sequence?"单步时长":r.bordered()?"动作时长":"总时长","阻止条件"};
    for(int i=0;i<5;i++) label(p,xs[i],y+16,xs[i+1]-xs[i],columns[i],muted,&hc16);
    label(p,xs[5],y+16,124,columns[5],muted,&hc16);
    auto guard_title=label(p,xs[5]+124,y+16,98,"核对时输入",muted,&hc16);
    y+=52;
    bool nc=false,blocked=false;
    const Order order(r);
    unsigned longest=0;
    for(int j=0;j<order.count;j++) {
        unsigned length=cfg.commands[order.id[j]].seconds;
        if(length>longest)longest=length;
    }
    for(int n=0;n<order.count;n++) {
        int i=order.id[n];
        auto &a=cfg.commands[i];
        auto &w=cfg.bindings[a.target-1];
        if(r.sequence) snprintf(b,sizeof(b),"%d  /  %02d",n+1,i+1);
        else snprintf(b,sizeof(b),"%02d",i+1);
        label(p,xs[0],y,81,b,ink);
        snprintf(b,sizeof(b),"%s  %s",ports[a.target-1],equipment(w));
        label(p,xs[1],y,162,b,ink,&hc16);
        snprintf(b,sizeof(b),"PWM %u %%",a.duty);
        bool locked=w.contact==Contact::nc;nc|=locked;
        label(p,xs[2],y,82,w.contact==Contact::pwm?"PWM":contacts[int(w.contact)],locked?danger:ink,&hc16);
        if(a.patterned()) snprintf(b,sizeof b,"开 %u  停 %u  末次开 %u",a.on_s,a.off_s,a.last_on());
        else if(w.contact!=Contact::pwm) strcpy(b,locked?"禁止启动":"连续运行");
        label(p,xs[3],y,225,b,a.patterned()?sky:ink,&hc16);
        snprintf(b,sizeof(b),"%u 秒",a.seconds);
        const bool scaled=a.seconds>=60 && !(a.seconds%60);
        label(p,xs[4],y,82,scaled?WaitText(a.seconds).s:b,count>1 && a.seconds==longest?sky:ink);
        if(extra) {
            snprintf(b,sizeof b,"%u 秒",r.before(n+1));
            label(p,661,y,94,n+1<order.count?b:"结束",n+1<order.count?ink:muted,&hc16);
        }
        // Snapshot only. A clear input cannot promise a future output.
        const auto g=check_guard(w,live->levels);
        const int di=guarded_tank(w.guard);
        const bool pending=di>=0 && (live->tanks[di].pending() || held_for_tank(w.guard,live->decision.verify));
        const bool stale=di>=0 && live->pin_sample.current(live->now)<0;
        const bool denied=di>=0 && (pending || stale || g!=Interlock::pass);
        blocked|=denied;
        const char *note=di<0?"":stale?"未知":g==Interlock::unknown?"未稳定":
                         pending?"待复核":live->levels[di]?"断开":"闭合";
        // With the pinned hc16 face both DI labels have the same width.
        // One native line owns the two read-only cells. Never concatenate
        // variable device names here or use this format for another font.
        if(di>=0) snprintf(b,sizeof b,"%s或未知    %s%s",guards[int(w.guard)],note,denied?" 受阻":"");
        label(p,xs[5],y,di<0 && !locked && count==1 && w.guard==Guard::none?124:222,locked?"常闭锁定":count>1 && w.guard==Guard::none?"无单独联锁，随组停":
              di<0?guards[int(w.guard)]:b,locked || denied?danger:ink,&hc16);
        if(di<0 && !locked && count==1 && w.guard==Guard::none)
            label(p,xs[5]+124,y,98,"不适用",muted,&hc16);
        y+=pitch;
    }
    if(live->config_fault) {
        label(p,24,h-34,663,live->recoverable?"只读副本 · 计划已停用":uncertain?
              (live->stable_stop()?"重启后仍暂停调度，请核对地址与启用状态":"调度已停。重启可能自动运行，请核对地址与启用状态"):"只读副本 · 配置未确认",danger,&hc18);
        key(p,711,h-59,167,"返回",back);
        return;
    }
    bool group=count>1;
    if(!nc && blocked)
        text(guard_title,"核对时输入",danger);
    const char *status=nc?"常闭锁定，整组不能运行":group?"同时启动，任一路受阻则整组停止":"仅模拟 · 不下发动作";
    if(!nc && group && !r.sequence) {
        snprintf(b,sizeof b,"%d 路同时启动，任一路受阻则整组停止",count);
        status=b;
    }
    if(!nc && r.sequence) {
        if(extra) snprintf(b,sizeof b,"共 %u 秒，任一路受阻整组停止",Schedule(cfg,r).total);
        else snprintf(b,sizeof(b),"步间等 %u 秒，任一路受阻整组停止",r.pause_s);
        status=b;
    }
    if(!nc && live->decision.stopped) label(p,726+extra,h-34,172,"调度已暂停",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
    else if(!nc && blocked) {
        const char *after=daily?"错过定时不补做":interval?"解除后重新计时":"读数先恢复再触发";
        label(p,726+extra,h-34,162,after,ink,&hc16,LV_TEXT_ALIGN_CENTER);
    }
    if(r.bordered()) {
        char span[110];
        snprintf(span,sizeof span,"开始前等 %u 秒   ·   结束后等 %u 秒",r.lead_s,r.tail_s);
        label(p,24,h-48,337,span,ink,&hc16);
        snprintf(span,sizeof span,"共 %u 秒%s",Schedule(cfg,r).total,group?"，任一路受阻整组停止":"   ·   仅模拟，不下发动作");
        label(p,24,h-23,337,nc?status:span,nc||blocked?danger:muted,&hc16);

    } else label(p,24,h-34,337,status,nc||blocked?danger:group?ink:muted,&hc16);
    key(p,(impact?573:374)+extra,h-59,145,tight?"返回修改":"继续修改",cancel_pick,impact||tight||blocked);
    if(!nc && !invalid_time(r)) key(p,(impact?374:532)+extra,h-59,186,tight?(live->config.rules[st.item].enabled?"仍更新模拟计划":"仍保存并启用模拟"):live->config.rules[st.item].enabled?(r.once_day?"确认更新并启用模拟":"确认更新模拟"):"保存并启用模拟",accept_pick,!impact&&!tight&&!blocked,impact?danger:ink);
}
