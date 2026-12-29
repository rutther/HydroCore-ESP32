enum {zone_h_down=1020,zone_h_up,zone_m_down,zone_m_up,zone_utc,zone_east,zone_save,zone_plans,zone_close};
static bool reviewing_zone;
static Zone edit_zone;
static lv_obj_t *wall_label,*utc_label;
static void refresh_zone() {
    if(!live->network.synced) {
        text(wall_label,"未校时",danger);text(utc_label,"—",muted);return;
    }
    char wall[17],utc[17];
    iso_time(wall,live->network.utc_ms+edit_zone.delta()-live->zone.delta());
    iso_time(utc,live->network.utc_ms-live->zone.delta());
    text(wall_label,wall,live->network.expired?danger:ink);
    text(utc_label,utc,muted);
}
static void zone_editor(lv_obj_t *root) {
    auto state=live->zone_state;
    bool busy=state==ZoneState::saving;
    bool changed=edit_zone.minutes!=live->zone.minutes || state==ZoneState::damaged || state==ZoneState::failed;
    char now[64],next[12];
    edit_zone.format(next);
    snprintf(now,sizeof(now),"当前    %s",zone_name());
    if(changed) label(root,443,86,342,now,muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    auto p=box(root,240,126,754,115,panel,13);
    label(p,22,28,188,changed?"时差预览":"固定时差",muted,&hc16);
    label(p,22,74,180,next,sky,&hc20);
    label(p,215,28,244,changed?(live->network.expired?"调整后现场时间 · 推算":"调整后现场时间"):live->network.expired?"现场时间 · 推算":"现场时间",muted,&hc16);
    label(p,494,28,233,"UTC",muted,&hc16);
    wall_label=label(p,215,74,267,"",ink,&hc20);
    utc_label=label(p,494,74,248,"",muted,&hc20);
    auto adjust=[&](int x,int delta,const char *name,int id) {
        bool ok=!busy && Zone{edit_zone.minutes+delta}.valid();
        key(root,x,260,163,name,ok?id:0,false,ok?ink:muted);
    };
    adjust(240,-60,"− 1 小时",zone_h_down);adjust(414,60,"+ 1 小时",zone_h_up);
    adjust(657,-15,"− 15 分钟",zone_m_down);adjust(831,15,"+ 15 分钟",zone_m_up);
    key(root,240,322,163,"UTC",busy?0:zone_utc,!edit_zone.minutes);
    key(root,414,322,163,"UTC+08:00",busy?0:zone_east,edit_zone.minutes==480);
    label(root,657,346,337,"不自动切换夏令时",muted,&hc16);
    bool found=false;
    char plan[180]="已保存的定时计划保持原执行时刻";
    for(int i=0;i<plans;i++) {
        auto &r=live->config.rules[i];if(r.trigger!=Trigger::daily) continue;
        auto old=local_minute(r.minute),wall=edit_zone.local(r.minute);
        found=true;
        int relative=int(old)+edit_zone.minutes-live->zone.minutes;
        const char *day=relative>=2880?"后天 ":relative>=1440?"次日 ":relative< -1440?"前天 ":relative<0?"前日 ":"";
        if(changed && (r.weekdays || r.once_day))
            snprintf(plan,sizeof(plan),"计划 %02d   %s %02u:%02u %s  →  %s %02u:%02u %s",i+1,
                WeekText(r,live->zone).s,old/60,old%60,zone_name(),WeekText(r,edit_zone).s,wall/60,wall%60,next);
        else if(changed) snprintf(plan,sizeof(plan),"计划 %02d  (%s)     %02u:%02u %s  →  %s%02u:%02u %s",
            i+1,r.enabled?"已启用":"已停用",old/60,old%60,zone_name(),day,wall/60,wall%60,next);
        else snprintf(plan,sizeof(plan),"计划 %02d  (%s)     %s %02u:%02u",i+1,r.enabled?"已启用":"已停用",WeekText(r,live->zone).s,wall/60,wall%60);

        break;
    }
    if(!changed && !live->network.synced) strcpy(plan,"未校时 · 定时计划已暂停");
    else if(!changed && live->network.expired) strcpy(plan,"时间推算 · 定时暂停");
    else if(!changed && !found) snprintf(plan,sizeof(plan),"校时来源    %s",live->network.manual?"手动":live->network.time.source.name());
    int count=0;
    for(auto &r:live->config.rules) if(r.trigger==Trigger::daily) ++count;
    if(changed && count>1) {
        snprintf(plan,sizeof(plan),"%d 项定时计划保持原执行时刻",count);
        key(root,779,386,215,"查看时间变化",zone_plans,false,sky);
    }
    label(root,242,411,changed && count>1?502:740,plan,!changed && (!live->network.synced || live->network.expired)?danger:ink,&hc18);
    const char *msg=state==ZoneState::damaged?"时差读取失败，当前使用 UTC":
        state==ZoneState::failed?"保存未确认，请重新保存":busy?"正在保存":!changed && state==ZoneState::ok?"时差已保存":"";
    if(changed && count==1 && (state==ZoneState::idle || state==ZoneState::ok)) msg="实际触发时刻不变";
    auto saved=live->network.time.save;
    if(!changed && saved!=TimeSave::idle)
        msg=saved==TimeSave::pending?"正在保存校时设置":saved==TimeSave::ok?"校时设置已保存":
            saved==TimeSave::error?"保存失败，网络校时已停":"校时设置损坏，网络校时已停";
    label(root,242,480,392,prefs_ui.feedback?prefs_ui.feedback:msg,
        prefs_ui.feedback || state>=ZoneState::failed || saved>=TimeSave::error?danger:sky,&hc16);
    if(!busy && changed) key(root,805,62,189,"保存时差",zone_save,true);
    if(reviewing_zone) {
        int h=196+count*52;
        auto m=modal(root,896,h);
        label(m,24,37,700,"定时计划   /   时差预览",ink,&hc20);
        label(m,24,89,93,"计划",muted,&hc16);
        label(m,116,89,106,"状态",muted,&hc16);
        snprintf(plan,sizeof(plan),"当前    %s",zone_name());
        label(m,231,89,308,plan,muted,&hc16);
        snprintf(plan,sizeof(plan),"调整后    %s",next);
        label(m,552,89,316,plan,sky,&hc16);
        int y=133;
        for(int i=0;i<plans;i++) {
            auto &r=live->config.rules[i];if(r.trigger!=Trigger::daily) continue;
            snprintf(plan,sizeof(plan),"%02d",i+1);
            label(m,24,y,87,plan);
            label(m,116,y,106,r.enabled?"已启用":"已停用",r.enabled?ink:muted);
            unsigned old=local_minute(r.minute),wall=edit_zone.local(r.minute);
            snprintf(plan,sizeof(plan),"%s  %02u:%02u",WeekText(r,live->zone).s,old/60,old%60);
            label(m,231,y,308,plan,muted);
            snprintf(plan,sizeof(plan),"%s  %02u:%02u",WeekText(r,edit_zone).s,wall/60,wall%60);
            label(m,552,y,316,plan);
            y+=52;
        }
        key(m,696,h-70,176,"返回",zone_close);
    }
}
static void zone_event(int id) {
    prefs_ui.feedback=nullptr;
    if(live->zone_state==ZoneState::saving) return;
    if(id==zone_plans || id==zone_close) {reviewing_zone=id==zone_plans;return;}
    auto next=edit_zone;
    if(id==zone_save) {
        if(!save_zone || !save_zone(next)) prefs_ui.feedback="保存失败，请重试";
        return;
    }
    if(id==zone_utc) next.minutes=0;
    else if(id==zone_east) next.minutes=480;
    else if(id>=zone_h_down && id<=zone_m_up) {
        constexpr int steps[]={-60,60,-15,15};
        next.minutes+=steps[id-zone_h_down];
    }
    if(next.valid()) edit_zone=next;
}
