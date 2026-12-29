// Keep the review local to the sampling editor. All references here are
// from the committed configuration, never from an edited plan.
static unsigned period_ports(const Plan &r) {
    unsigned mask=0;
    for(int j=0;j<actions;j++) if(r.mask&(1u<<j)) {
        unsigned k=live->config.commands[j].target;
        if(k && k<=channels) mask|=1u<<(k-1);
    }
    return mask;
}
static void port_list(char (&b)[64],unsigned mask) {
    b[0]=0;
    for(int k=0;k<channels;k++) if(mask&(1u<<k))
        snprintf(b+strlen(b),sizeof b-strlen(b),"%s%s",*b?" ":"",ports[k]);
}
static void period_rows(lv_obj_t *root) {
    unsigned old=live->config.sensors[st.index].period_s;
    unsigned next=st.draft.sensors[st.index].period_s;
    const unsigned count=__builtin_popcount(st.bus_mask);
    label(root,240,172,202,"已启用计划",muted,&hc16);
    label(root,442,172,170,"取值方式",muted,&hc16);
    label(root,612,172,164,"首末读数间隔",muted,&hc16);
    label(root,776,172,217,"关联输出",muted,&hc16);
    box(root,240,190,753,1,rule);
    int y=211;
    for(int i=0;i<plans;i++) if(st.bus_mask&(1u<<i)) {
        auto &r=live->config.rules[i];
        char b[160],names[64];
        snprintf(b,sizeof b,"计划 %02d   %s",i+1,r.name);
        label(root,240,y,201,b,ink,&hc16);
        const unsigned gaps=r.reduction.count()-1;
        if(r.reduction.legacy_mean()) snprintf(b,sizeof b,"%u 次均值 · 旧算法",gaps+1);
        else snprintf(b,sizeof b,"%s",r.reduction.title());
        label(root,442,y,168,b,ink,&hc16);
        if(gaps) snprintf(b,sizeof b,"%u 秒 → %u 秒",gaps*old,gaps*next);
        else strcpy(b,"单次读数");
        label(root,612,y,162,b,ink,&hc16);
        auto mask=period_ports(r);
        port_list(names,mask);
        if(mask && !(mask&(mask-1))) snprintf(b,sizeof b,"%s  %s",names,equipment(live->config.bindings[__builtin_ctz(mask)]));
        else snprintf(b,sizeof b,"%s",names);
        label(root,776,y,217,b,ink,&hc16);
        if(count<=2) {
            char ids[40];
            if(r.count==1) {
                auto &c=r.when[0];
                auto &field=lookup(c.protocol)->field[c.metric];
                snprintf(b,sizeof b,"%s %s %s %s",field.title,c.op().symbol(),ReadingText(c.trip).s,field.unit);
            } else snprintf(b,sizeof b,"%u 项条件 · %s",r.count,triggers[int(r.trigger)]);
            label(root,240,y+28,399,b,muted,&hc16);
            snprintf(b,sizeof b,"关联动作  %s",numbers(ids,r.mask));
            label(root,655,y+28,338,b,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
            y+=66;
        } else y+=28;
    }
}
static void period_effects(lv_obj_t *root,unsigned excluded,bool review) {
    unsigned remaining=0,ports_off=0,ports_on=0;
    for(int i=0;i<plans;i++) {
        const auto &r=live->config.rules[i];
        if(!r.enabled) continue;
        if(excluded&(1u<<i)) ports_off|=period_ports(r);
        else {remaining|=1u<<i;ports_on|=period_ports(r);}
    }
    if(review && remaining) {
        char b[160],ids[40],names[64];
        port_list(names,ports_off&ports_on);
        snprintf(b,sizeof b,"计划 %s 保持启用%s%s",numbers(ids,remaining),*names?"，仍可控制 ":"",names);
        label(root,240,379,753,b,danger,&hc16);
    }
    period_status=label(root,240,review?408:378,753,"",muted,&hc16);
}
static void refresh_period_status() {
    unsigned running=0;
    bool condition=false,interval=false,daily=false;
    for(int i=0;i<plans;i++) {
        const auto &r=live->config.rules[i];
        if(!r.enabled) continue;
        if(live->decision.state[i]==Decision::running) running|=1u<<i;
        if(st.mode==4 && (st.bus_mask&(1u<<i))) continue;
        condition|=r.count>0;
        interval|=r.trigger==Trigger::interval;
        daily|=r.trigger==Trigger::daily;
    }
    char b[200],ids[40];
    const char *what=st.mode==4?"停用":"保存";
    if(running) snprintf(b,sizeof b,"%s会中断计划 %s 的动作",what,numbers(ids,running));
    else snprintf(b,sizeof b,"当前无动作，%s时若有动作将中断",what);
    if(condition && !interval && !daily) strcat(b,st.mode==4?"，其余条件计划按新读数判断":"，已启用计划按新读数重新判断");
    else if(condition) strcat(b,"，按新读数判断");
    if(interval) strcat(b,"，间隔重计");
    if(daily) strcat(b,"，到点任务可能跳过");
    text(period_status,b,running?danger:muted);
}
