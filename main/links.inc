// References always describe committed wiring, even when a draft selects another port.
static const char *numbers(char (&s)[40],unsigned mask) {
    if(!mask) return "—";
    s[0]=0;
    for(int i=0;i<actions;i++) if(mask&(1u<<i))
        snprintf(s+strlen(s),sizeof(s)-strlen(s),"%s%02d",*s?"  ":"",i+1);
    return s;
}
static void move(unsigned tab,int section);
static References origin_links() {
    if(!st.origin) return {};
    return references(live->config,st.origin-1,st.origin-channels-1);
}
// A drill-down shows the live list, but only its saved references are actionable.
// Recheck on dispatch too: bindings may have changed since the last drawing.
static bool in_scope(const References &links,int tab,int i) {
    if(tab==3 && i>=0 && i<actions) return !st.origin || (links.commands&(1u<<i));
    if(tab==4 && i>=0 && i<plans) return !st.origin || ((links.enabled|links.disabled)&(1u<<i));
    return tab==1 && !st.origin && i>=0 && i<channels;
}
static bool can_edit_link(const References &links,int tab,int i) {
    // Disabled plans may be rehearsed. Rearm from the full plan list.
    return in_scope(links,tab,i) && (tab!=4 || !st.origin || (links.enabled&(1u<<i)));
}
static void control_links(lv_obj_t *root) {
    const auto &cfg=live->config;
    bool port=st.tab==1;
    int ch=port?st.item:cfg.commands[st.item].target-1;
    auto &a=cfg.bindings[ch];
    auto refs=references(cfg,ch,port?-1:st.item);
    int h=212+40*__builtin_popcount(refs.commands);
    auto p=modal(root,820,h);
    char b[128],ids[40];
    snprintf(b,sizeof(b),"%s %s   ·   %s",ports[ch],equipment(a),contacts[int(a.contact)]);
    if(!port) snprintf(b,sizeof(b),"动作 %02d    /    %s %s   ·   %s",st.item+1,ports[ch],equipment(a),contacts[int(a.contact)]);
    label(p,24,36,375,b,ink,&hc20);
    if(a.contact==Contact::nc) strcpy(b,"常闭锁定");
    else if(a.guard==Guard::none) strcpy(b,"无单独联锁");
    else snprintf(b,sizeof(b),"%s时阻止",guards[int(a.guard)]);
    label(p,414,36,381,b,a.guard==Guard::none || a.contact==Contact::nc?danger:muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    const int xs[]={24,107,228,347,578};
    const int ws[]={82,120,118,230,218};
    const char *names[]={"动作","总时长","占空比","已启用计划","已停用计划"};
    for(int i=0;i<5;i++) if(i!=2 || ch>=4) label(p,xs[i],89,ws[i],names[i],muted,&hc16);
    int y=132;
    for(int i=0;i<actions;i++) if(refs.commands&(1u<<i)) {
        auto &cmd=cfg.commands[i];
        auto linked=references(cfg,ch,i);
        snprintf(b,sizeof(b),"%02d",i+1);
        label(p,xs[0],y,ws[0],b,ink);
        snprintf(b,sizeof(b),cmd.patterned()?"间歇运行，共 %u 秒":"%u 秒",cmd.seconds);
        label(p,xs[1],y,ch>=4?ws[1]:231,b,ink,cmd.patterned()?&hc16:&hc18);
        snprintf(b,sizeof(b),"%u %%",cmd.duty);
        if(ch>=4) label(p,xs[2],y,ws[2],b,ink);
        label(p,xs[3],y,ws[3],numbers(ids,linked.enabled),linked.enabled?ink:muted);
        label(p,xs[4],y,ws[4],numbers(ids,linked.disabled),muted);
        y+=40;
    }
    box(p,24,h-84,772,1,0xb4bac2);
    if(refs.enabled && !port) snprintf(b,sizeof(b),"编辑前先停用计划 %s。",numbers(ids,refs.enabled));
    else if(refs.enabled) snprintf(b,sizeof(b),"改绑 %s 前先停用计划 %s。",ports[ch],numbers(ids,refs.enabled));
    else if(port) snprintf(b,sizeof(b),"改绑保留动作，解绑需先移走全部动作。");
    else snprintf(b,sizeof(b),"计划 %s 已停用，再次启用后使用新动作。",numbers(ids,refs.disabled));
    label(p,24,h-42,port && !refs.enabled?300:460,b,ink,&hc16);
    if(port && !refs.enabled) key(p,326,h-66,150,"更改绑定",edit_linked,true);
    if(port || refs.enabled) key(p,488,h-66,150,refs.enabled?"去自动计划":"去动作配置",follow_links,false,sky);
    key(p,650,h-66,146,"返回",cancel_pick);
}
