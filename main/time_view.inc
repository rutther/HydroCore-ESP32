static bool (*save_server)(TimeSource);
static void source_picker(lv_obj_t *root) {
    auto &u=prefs_ui;
    auto &v=u.draft;
    bool edit=v.mode==TimeMode::local;
    int w=edit?806:466;
    int h=edit?420:356;
    auto p=modal(root,w,h);
    label(p,22,38,215,"网络校时",ink,&hc20);
    char value[92];
    snprintf(value,sizeof(value),"已配置  %s",live->network.time.source.name());
    label(p,199,38,241,value,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    const char *options[]={"公网","指定 IP","仅手动"};
    for(int i=0;i<3;i++) key(p,22+143*i,82,133,options[i],server_pool+i,i==int(v.mode));
    if(edit) {
        label(p,22,173,350,"NTP 服务器 · IPv4",muted,&hc16);
        auto ip=box(p,22,195,419,58,panel,10);
        label(ip,18,29,390,v.ip[0]?v.ip:"输入服务器地址",v.ip[0]?sky:muted,&hc20);
        key(p,22,268,100,"清空",server_clear);
        for(int i=0;i<12;i++) {
            char digit_text[2]={char('1'+i),0};
            int id=i==9?server_dot:i==10?date_digit:i==11?date_erase:date_digit+1+i;
            key(p,470+(i%3)*106,82+61*(i/3),96,i==9?".":i==10?"0":i==11?"退格":digit_text,id);
        }
    } else {
        label(p,22,178,416,v.mode==TimeMode::pool?"pool.ntp.org":"仅手动校时",sky,&hc20);
    }
    bool changed=!(v==live->network.time.source);
    auto &clock=live->network;
    bool paused=!clock.synced || clock.expired;
    const char *hint=paused?"未校时或已过期 · 定时计划已暂停":
        changed && !clock.manual?"切换后暂停定时计划，直到重新校时":"";
    label(p,edit?135:22,edit?292:232,edit?330:418,u.feedback?u.feedback:hint,(u.feedback||paused)?danger:muted,&hc16);
    key(p,w-340,h-73,144,"取消",date_cancel);
    key(p,w-182,h-73,160,"保存",server_save,true);
}
static void source_edit(int id) {
    auto &u=prefs_ui;
    if(id==server_open) {
        u.keyboard=7;u.draft=live->network.time.source;return;
    }
    auto &v=u.draft;
    if(id==date_cancel) {u.keyboard=0;return;}
    if(id>=server_pool && id<=server_off) {v.mode=TimeMode(id-server_pool);return;}
    if(id==server_save) {
        auto candidate=v;
        if(candidate.mode!=TimeMode::local) memset(candidate.ip,0,sizeof(candidate.ip));
        if(!candidate.valid()) {u.feedback="请检查 IPv4 地址";return;}
        if(!save_server || !save_server(candidate)) {u.feedback="暂时无法保存";return;}
        u.keyboard=0;return;
    }
    if(v.mode!=TimeMode::local) return;
    auto len=strlen(v.ip);
    if(id==server_clear) {memset(v.ip,0,sizeof(v.ip));return;}
    if(id==date_erase) {if(len) v.ip[len-1]=0;return;}
    if(len>=sizeof(v.ip)-1) {u.feedback="地址已满";return;}
    if(id==server_dot || (id>=date_digit && id<date_digit+10)) {
        v.ip[len]=id==server_dot?'.':char('0'+id-date_digit);
        v.ip[len+1]=0;
    }
}
