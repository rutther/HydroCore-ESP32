enum {trial_keep=920,trial_revert,trial_done,trial_touch};
static BootChoice boot_choice;
static bool trial_ack,touch_passed;
static lv_obj_t *countdown;
static bool showing_trial() {
    auto &f=live->firmware;
    return f.blocking() || (!trial_ack && (f.phase==BootPhase::accepted || f.phase==BootPhase::restored));
}
static void trial_dialog(lv_obj_t *root) {
    auto &f=live->firmware;
    bool testing=f.phase==BootPhase::testing;
    bool kept=f.phase==BootPhase::accepted;
    bool done=kept || f.phase==BootPhase::restored;
    bool service=f.phase==BootPhase::service;
    auto p=modal(root,714,334);
    const char *title=testing?"新版试运行":service?"需要维护":done?(kept?"新版已确认":"已退回原版"):
                       f.phase==BootPhase::accepting?"正在确认新版":"正在回退";
    char buf[144];
    snprintf(buf,sizeof(buf),"%s%s",live->simulated?"模拟 · ":"",title);
    label(p,26,42,656,buf,service?danger:ink,&hc20);
    if(testing) snprintf(buf,sizeof(buf),"试用  %.14s        原版  %s",f.version,*f.previous?f.previous:"—");
    else snprintf(buf,sizeof(buf),"当前版本  %.32s",f.version);
    label(p,26,93,656,buf,muted,&hc16);
    box(p,26,126,662,1,rule);
    if(testing) {
        const char *reason[]={touch_passed?"基础检查通过，已检测到本次触摸":"基础检查通过，请点右侧测试触摸","正在检查显示、采集和存储",
            "显示刷新异常","配置读取异常","输出锁定异常","串口未就绪","输入监测异常",
            live->medium==Media::missing?"SD 卡不可用，请退回原版后检查":"SD 卡不可写，请退回原版后检查","未找到可回退的原版本",
            "暂停记录异常，请退回原版检查「自动计划」","仍有自动计划启用，请退回原版检查",
            "无法核实升级记录，请退回原版","配置与升级前不符，请退回原版核对「配置备份」"};
        static_assert(sizeof(reason)/sizeof(*reason)==int(Blocker::count));
        bool ready=f.blocker==Blocker::none;
        label(p,26,163,658,reason[int(f.blocker)],ready?sky:f.blocker==Blocker::waiting?ink:danger);
        if(f.blocker!=Blocker::previous) {
            countdown=label(p,26,212,657,"",muted);
            key(p,26,263,198,"退回原版",trial_revert,!ready && f.blocker!=Blocker::waiting,danger);
            if(ready && !touch_passed) key(p,476,139,210,"测试触摸",trial_touch,true);
            if(ready && touch_passed) key(p,474,263,212,"确认使用新版",trial_keep,true);
        } else label(p,26,208,647,"请联系维护人员检查应用分区",muted);
    } else if(done) {
        label(p,26,178,655,kept?"已保留当前版本":
            f.receipt==TrialReceipt::manual?"已按选择退回原版":
            f.receipt==TrialReceipt::timeout?"未在两分钟内确认，已自动退回原版":"试运行中断，已退回原版",sky);
        key(p,256,263,202,"进入仪表",trial_done,true);
    } else label(p,26,181,659,service?"无法确认系统版本，请联系维护人员":"请保持供电",service?danger:ink);
}
enum { check_package=930, update_write, update_back, update_restart, update_retry, update_ack, update_counts, update_check_risk, update_cancel_ack };
static UpdateChoice choose_update;
static bool update_failed;
static void version_info(lv_obj_t *root) {
    const auto &f=live->firmware;
    label(root,242,156,540,"HydroCore 7B",ink,&hc20);
    label(root,242,199,658,"ESP32-P4    /    1024 × 600    /    B22",muted);
    box(root,242,235,752,1,rule);
    const char *row[]={"版本","构建编号","运行分区"};
    const char *value[]={f.version,f.build,f.slot};
    for(int i=0;i<3;i++) {
        label(root,243,278+i*53,182,row[i],muted);
        label(root,449,278+i*53,545,value[i][0]?value[i]:"—");
    }
    if(f.signed_update && f.known && choose_update) {
        if(live->medium==Media::isolated) {
            if(f.update.state!=Install::idle) return;
            label(root,242,459,740,"SD 卡已隔离，更新暂停。请联系维护人员",danger);
            return;
        }
        label(root,242,459,494,update_failed?"设备忙，请重试":live->simulated?"模拟 · SD  /  HC7B.BIN":"SD  /  HC7B.BIN",update_failed?danger:muted);
        key(root,778,435,216,"检查更新",check_package,false,sky);
    } else if(live->simulated) label(root,242,459,740,"Windows 离线模拟",muted);
    else if(!f.known) label(root,242,459,740,"无法确认运行分区状态",danger);
    else if(!f.signed_update) label(root,242,459,740,"工程版本，不支持存储卡更新",muted);
}


static const char *install_error(Install i) {
    switch(i) {
    case Install::missing:return "SD 卡根目录未找到 HC7B.BIN";
    case Install::invalid:return "文件格式或设备型号不符";
    case Install::version:return "请使用比当前版本更新的 7B 固件";
    case Install::changed:return "检查后文件已变化，请重新检查更新包";
    case Install::note:return "升级记录写入失败，未切换启动分区";
    case Install::io:return "文件读取或分区写入失败";
    case Install::signature:return "固件校验失败，未切换启动分区";
    case Install::partition:return "请检查应用分区和引导程序";
    case Install::uncertain:return "启动分区未确认，请联系维护人员";
    case Install::storage:return "请检查 SD 卡及剩余空间";
    case Install::sharing:return "请先关闭局域网分享并结束下载";
    case Install::busy:return "设备忙，请稍后重试";
    case Install::plans:return "请在自动计划中停用所有计划";
    case Install::pause:return "请先在自动计划中点暂停调度";
    case Install::power:return "上次供电异常，请检查电源后重新开机";
    default:return "请检查配置与输出锁定状态";
    }
}
static bool show_store,risk_page,retry_sent;
static RestartReceipt shown_receipt;
static void staged_dialog(lv_obj_t *root) {
    const auto &d=*live;
    const auto &f=d.firmware;
    shown_receipt=d.receipt();
    bool wait=d.waiting_storage(),fault=d.storage_issue(),risk=d.restart_risk();
    auto p=modal(root,620,342);
    const char *title=show_store?"本次运行 · 写入记录":wait?(fault?"写入受阻":"正在保存记录"):
                      risk_page?"确认重启并试运行":risk?"重启前核对记录":"更新包校验通过";
    char line[160];
    snprintf(line,sizeof(line),"%s%s",d.simulated?"模拟 · ":"",title);
    label(p,26,34,564,line,ink,&hc20);
    snprintf(line,sizeof(line),"当前版本  %s     新版本  %s",f.version,f.update.version);
    label(p,26,72,show_store?370:560,show_store?"采样窗口（个）":line,muted,&hc16);
    if(show_store) {
        const char *names[]={"已写入","等待写入","已漏写","写入未确认"};
        const uint32_t counts[]={d.records,d.queued,d.missed,d.unconfirmed};
        for(int i=0;i<4;i++) {
            label(p,26+143*i,119,135,names[i],muted,&hc16);
            snprintf(line,sizeof(line),"%lu",static_cast<unsigned long>(counts[i]));
            label(p,26+143*i,153,135,line,i>1 && counts[i]?danger:ink,&hc18);
        }
        snprintf(line,sizeof(line),"判断记录待写 %llu    未确认或漏写 %llu",
            static_cast<unsigned long long>(d.waiting_log()),static_cast<unsigned long long>(d.past.lost));
        label(p,26,208,562,line,muted,&hc16);
        key(p,416,28,178,"返回",update_counts,true);
        return;
    }
    if(wait) {
        auto band=box(p,24,98,572,78,button,10);
        label(band,17,39,113,"等待写入",muted,&hc18);
        snprintf(line,sizeof(line),"采样窗口  %lu",static_cast<unsigned long>(d.queued));
        label(band,145,39,178,line,ink,&hc20);
        snprintf(line,sizeof(line),"判断记录  %llu",static_cast<unsigned long long>(d.waiting_log()));
        label(band,330,39,228,line,ink,&hc20);
        const char *reason=d.medium==Media::isolated?"SD 卡已隔离":d.medium==Media::full?"SD 空间不足":fault?"记录写入异常":"正在保存";
        snprintf(line,sizeof(line),"%s  ·  请保持供电",reason);
        label(p,26,205,562,line,fault?danger:sky,&hc18);
        label(p,26,239,562,d.medium==Media::isolated?"请联系维护人员，暂勿重启":update_failed?"设备忙，请重试":fault?(retry_sent?"已请求重试，仍有积压时请检查存储卡":"系统将自动重试，待写清零后可手动重启"):"写完后可手动重启",muted,&hc16);
        key(p,26,271,182,"查看写入记录",update_counts,false,sky);
        if(fault && d.medium!=Media::isolated) key(p,221,271,144,"立即重试",update_retry,true);
        return;
    }
    if(risk) {
        snprintf(line,sizeof(line),"采样窗口    已漏写 %lu    写入未确认 %lu",
                 static_cast<unsigned long>(d.missed),static_cast<unsigned long>(d.unconfirmed));
        label(p,26,120,564,line,d.lost?danger:ink,&hc18);
        snprintf(line,sizeof(line),"判断记录    漏写 %llu%s",static_cast<unsigned long long>(d.past.lost),fault?"    SD 异常":"");
        label(p,26,159,564,line,fault || d.past.lost?danger:muted,&hc18);
        label(p,26,196,564,"重启会中断采集并清空本次计数",danger,&hc18);
    } else {
        label(p,26,122,562,"待写 0     漏写 0     写入未确认 0",muted,&hc18);
        label(p,26,180,564,"重启会中断采集",ink,&hc20);
    }
    label(p,26,232,564,update_failed?"设备忙，请重试":"启动后两分钟内请在试运行页确认，超时自动退回原版",update_failed?danger:muted,&hc16);
    key(p,26,271,182,risk_page?"返回":"查看写入记录",risk_page?update_cancel_ack:update_counts,false,sky);
    key(p,376,271,218,risk&&!risk_page?"核对重启风险":"重启并试运行",risk?(risk_page?update_ack:update_check_risk):update_restart,true);
}
static void install_dialog(lv_obj_t *root) {
    if(live->firmware.update.state==Install::staged) {staged_dialog(root);return;}
    auto &f=live->firmware;
    auto &u=f.update;
    auto state=u.state;
    auto p=modal(root,628,316);
    char text[120];
    const bool locked=live->medium==Media::isolated && (state==Install::preview || state==Install::storage || state==Install::missing ||
        state==Install::io || state==Install::changed);
    const char *title=locked?"更新暂停":state==Install::preview?"确认更新":state==Install::checking?"正在检查更新包":
        state==Install::writing?"正在写入备用分区":
        state==Install::restarting?"正在重启":state==Install::uncertain?"需要维护":"无法更新";
    snprintf(text,sizeof(text),"%s%s",live->simulated?"模拟 · ":"",title);
    label(p,28,42,566,text,ink,&hc20);
    box(p,28,76,572,1,rule);
    if(locked) {
        label(p,28,127,572,"SD 卡已隔离，请联系维护人员检查存储卡",danger);
        if(live->power_warning()) label(p,28,181,572,"仍有记录待写，暂勿断电",danger,&hc18);
        key(p,449,16,151,"返回",update_back,true);
        return;
    }
    if(state==Install::preview) {
        snprintf(text,sizeof(text),"当前版本  %s      新版本  %s",f.version,u.version);
        label(p,28,117,572,text);
        label(p,28,162,572,"SD  /  HC7B.BIN    写入后需重启，请预留停采时间",muted);
        label(p,28,202,572,"新版启动后两分钟内未确认，将自动退回原版",sky,&hc16);
        if(update_failed) label(p,28,228,566,"设备忙，请重试",danger,&hc16);
        key(p,218,244,150,"取消",update_back);
        key(p,384,244,216,"写入备用分区",update_write,true);
    } else if(state==Install::writing) {
        snprintf(text,sizeof(text),"%u%%    请保持供电，勿拔卡",u.progress);
        label(p,28,131,570,text);
        box(p,28,187,572,8,rule);
        if(u.progress) box(p,28,187,u.progress*572/100,8,sky);
    } else if(state==Install::checking || state==Install::restarting)
        label(p,28,142,572,"请保持供电，勿拔卡",muted);
    else {
        label(p,28,136,572,install_error(state),danger);
        if(state==Install::signature) label(p,28,176,566,"仍运行原版，请更换更新包后重试",muted,&hc16);
        if(u.allows(Request::close)) key(p,410,244,190,"返回",update_back,true);
    }
    if(update_failed && state!=Install::preview) label(p,28,218,568,"设备忙，请重试",danger,&hc16);
}
