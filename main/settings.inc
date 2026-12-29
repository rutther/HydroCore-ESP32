enum {
    section_id=504,change_wifi=510,join_wifi,share_wifi,forget_wifi,ssid_id,password_id,
    shift_id,symbol_id,space_id,del_id,exit_keyboard,show_pass,send_file,begin_id,end_id,reset_dates,
    date_cancel,date_accept,date_erase,clock_open,clock_set,net_prefs,net_back,net_save,net_clear,net_yes,retry_net,server_open,server_pool,server_local,server_off,server_save,server_clear,server_dot,cancel_export,reveal_export,character_id=550,date_digit=610
};
static constexpr int show_curve_job=620;
static constexpr int switch_raw_form=621;
static constexpr char folder_failed[]="未找到导出文件或无法打开目录";
struct Preferences {
    uint32_t watching;
    uint32_t source;
    lv_obj_t *stop;
    bool rejected_source;
    int pane,keyboard;
    uint32_t health;
    bool upper,symbols,reveal;
    WifiRequest wifi;
    char from[11],to[11],date[17];
    Zone range_zone;
    int64_t chosen;
    bool manual,expired;
    Link link;
    bool sharing,synced,storage,backlogged;
    Media medium;
    FileState saved;
    bool stopping,finishing,paused;
    lv_obj_t *progress;
    char ip[20],saved_name[33],network_name[33];
    WifiState profile;
    int network_page;
    TimeSource draft;
    TimeSave saved_source;
    uint32_t time_rev;
    const char *feedback;
};
static Preferences prefs_ui{};
#include "zone_view.inc"
#include "installation_view.inc"
#include "time_view.inc"
static SetClock change_clock;
static lv_obj_t *clock_label;
static void refresh_time() {
    auto &n=live->network;
    if(!n.synced) {text(clock_label,"未校时 · 定时计划已暂停",danger);return;}
    if(n.expired) {text(clock_label,"时间推算 · 定时暂停",danger);return;}
    char value[80],out[112];
    time_t sec=time_t((n.utc_ms+live->zone.delta())/1000);
    struct tm tm{};
#ifdef _WIN32
    gmtime_s(&tm,&sec);
#else
    gmtime_r(&sec,&tm);
#endif
    strftime(value,sizeof(value),"%Y-%m-%d %H:%M:%S",&tm);
    snprintf(out,sizeof(out),"%s   %s %s",n.manual?"手动":live->simulated?"模拟":"网络",value,zone_name());
    text(clock_label,out,muted);
}
static const char *titles[]={"设备信息","局域网访问","数据下载","系统版本","现场时间","配置备份"};
#include "console_monitor.inc"
static lv_obj_t *settings_rail(lv_obj_t *root) {
    auto divider=box(root,214,60,1,462,rule);
    if(light.save && !prefs_ui.pane) {
        key(root,12,62,190,light.theme_pending?"保存中":st.night?"切换至白色":"切换至黑色",
            light.theme_pending?0:theme_swap,false,ink);
    } else label(root,24,86,175,"本机设置",ink,&hc20);
    for(int i=0;i<6;i++) {
        auto b=box(root,12,128+i*69,190,57,prefs_ui.pane==i?side_face:bg,0,section_id+i);
        if(prefs_ui.pane==i) lv_obj_add_event_cb(b,monitor::selected_row,LV_EVENT_DRAW_MAIN_END,nullptr);
        label(b,12,29,37,i==0?LV_SYMBOL_SETTINGS:i==1?LV_SYMBOL_WIFI:i==2?LV_SYMBOL_DOWNLOAD:i==3?LV_SYMBOL_LIST:i==4?LV_SYMBOL_REFRESH:LV_SYMBOL_SAVE,
            prefs_ui.pane==i?bg:muted,&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
        label(b,69,29,117,titles[i],prefs_ui.pane==i?side_text:ink);
    }
    return divider;
}
static const char *keys_wifi(int i) {
    const char *normal[]={"1234567890","qwertyuiop","asdfghjkl","zxcvbnm.-_"};
    const char *shift[]={"1234567890","QWERTYUIOP","ASDFGHJKL","ZXCVBNM.-_"};
    const char *symbols[]={"!@#$%^&*()","_+-=[]{}/?",":;,.<>|~","'\"\\`"};
    return prefs_ui.symbols?symbols[i]:prefs_ui.upper?shift[i]:normal[i];
}
static void wifi_keyboard(lv_obj_t *root) {
    auto &u=prefs_ui;
    auto p=modal(root,876,464);
    key(p,22,16,128,"网络名称",ssid_id,u.keyboard==1);
    key(p,22,74,128,"密码",password_id,u.keyboard==2);
    char mask[64];size_t n=strlen(u.wifi.pass);memset(mask,'*',n);mask[n]=0;
    const char *v=u.reveal?u.wifi.pass:mask;
    label(p,172,40,666,u.wifi.ssid,ink,&hc16);
    while(*v && !fits(v,&hc16,548)) ++v;
    label(p,172,98,548,v,ink,&hc16);
    key(p,735,74,119,u.reveal?"隐藏":"查看",show_pass);
    for(int i=0;i<4;i++) {
        auto line=keys_wifi(i);
        for(int j=0;line[j];j++) {
            char c[2]={line[j],0};
            key(p,22+j*75,137+i*57,68,c,character_id+i*10+j);
        }
    }
    key(p,773,137,81,"退格",del_id);
    key(p,773,194,81,"大写",shift_id,u.upper);
    key(p,773,251,81,"符号",symbol_id,u.symbols);
    key(p,773,308,81,"空格",space_id);
    label(p,23,409,466,u.feedback?u.feedback:"WPA2 / WPA3    连接后可设置开机重连",u.feedback?danger:muted,&hc16);
    key(p,534,385,146,"取消",exit_keyboard);
    key(p,694,385,158,"连接",join_wifi,true);
}
static void calendar_input(lv_obj_t *root) {
    auto &u=prefs_ui;
    if(u.keyboard==6) {
        auto p=modal(root,788,314);
        label(p,24,36,624,"确认校时",ink,&hc20);
        char t[80],before[17];
        if(live->network.synced) iso_time(before,live->network.utc_ms);
        else strcpy(before,"未校时");
        snprintf(t,sizeof(t),"%s  %s",before,zone_name());
        label(p,24,86,133,live->network.expired?"当前推算":"当前时间",muted);
        label(p,164,86,494,t,muted,&hc20);
        snprintf(t,sizeof(t),"%.16s:00 %s",u.date,zone_name());
        label(p,24,134,133,"新时间",ink);
        label(p,164,134,494,t,sky,&hc20);
        label(p,24,192,636,u.feedback?u.feedback:"后续记录和计划按新时间运行，跳过的任务不补执行",u.feedback?danger:muted,&hc16);
        key(p,433,239,125,"取消",date_cancel);
        key(p,590,239,174,"确认校时",clock_set,true);
        return;
    }
    const bool locked=u.keyboard!=5 && live->medium==Media::isolated;
    auto b=modal(root,398,locked?250:455);
    char stamp[12];u.range_zone.format(stamp);
    char title[72];snprintf(title,sizeof(title),"%s · %s",u.keyboard==5?"手动校时":u.keyboard==3?"开始日期":"结束日期",u.keyboard==5?zone_name():stamp);
    label(b,23,37,234,title,ink,&hc20);
    key(b,264,15,110,"取消",date_cancel);
    if(locked) {
        box(b,24,75,350,1,rule);
        label(b,24,108,350,"SD 卡已隔离，无法应用日期",danger,&hc20,LV_TEXT_ALIGN_CENTER);
        label(b,24,146,350,"保留原日期范围",ink,&hc18,LV_TEXT_ALIGN_CENTER);
        label(b,24,179,350,"请联系维护人员检查存储卡",muted,&hc18,LV_TEXT_ALIGN_CENTER);
        if(live->power_warning()) label(b,24,215,350,"仍有记录待写，暂勿断电",danger,&hc18,LV_TEXT_ALIGN_CENTER);
        return;
    }
    label(b,24,99,348,*u.date?u.date:u.keyboard==5?"YYYY-MM-DD HH:MM":"YYYY-MM-DD",*u.date?sky:muted,&hc20,LV_TEXT_ALIGN_CENTER);
    for(int i=0;i<9;i++) {
        char num[2]={char('1'+i),0};
        key(b,24+119*(i%3),139+59*(i/3),110,num,date_digit+i+1);
    }
    key(b,24,316,110,"退格",date_erase);
    key(b,143,316,110,"0",date_digit);
    key(b,262,316,110,"确定",date_accept,true);
    if(u.feedback) label(b,24,405,352,u.feedback,danger,&hc16,LV_TEXT_ALIGN_CENTER);
    else if(u.keyboard==5) label(b,24,405,352,"按上方时差输入现场时间",muted,&hc16,LV_TEXT_ALIGN_CENTER);
}
static void local_qr(lv_obj_t *root,bool download) {
    auto &n=live->network;
    auto &u=prefs_ui;
    char url[146];
    snprintf(url,sizeof(url),"http://%.19s/#key=%.32s%s&from=%.10s&to=%.10s",n.ip,n.token,download?"&view=csv":"",download?u.from:"",download?u.to:"");
    if(download && (u.from[0] || u.to[0])) snprintf(url+strlen(url),sizeof(url)-strlen(url),"&offset=%d",u.range_zone.minutes);
    auto b=box(root,734,142,254,254,0xffffff,13);
    auto qr=lv_qrcode_create(b);
    lv_qrcode_set_size(qr,212);
    lv_obj_set_pos(qr,21,21);
    lv_qrcode_set_dark_color(qr,lv_color_black());
    lv_qrcode_set_light_color(qr,lv_color_white());
    if(lv_qrcode_update(qr,url,strlen(url))!=LV_RESULT_OK) label(b,8,128,235,"访问码生成失败",danger,&hc16,LV_TEXT_ALIGN_CENTER);
    if(download && live->backlogged)
        label(root,729,111,261,"当前下载不含待写记录",danger,&hc18,LV_TEXT_ALIGN_CENTER);
    else if(download && (live->download.paused() || *u.from || *u.to))
        label(root,729,111,261,live->simulated?"模拟手机下载":live->download.paused()?"手机仍可扫码下载":"手机扫码下载 CSV",sky,&hc18,LV_TEXT_ALIGN_CENTER);
    const char *caption=!download?"扫码查看仪表":(*u.from||*u.to)?"扫码下载所选时段":"扫码下载已存记录";
    char chosen[72];
    if(download && (live->download.paused() || *u.from || *u.to)) {
        if(!*u.from && !*u.to) caption="扫码下载全部已存记录";
        else {
            if(*u.from && *u.to) {
                if(!strcmp(u.from,u.to)) snprintf(chosen,sizeof chosen,"仅 %.10s 当天",u.from);
                else snprintf(chosen,sizeof chosen,"%.10s 至 %.10s",u.from,u.to);
            } else if(*u.from) snprintf(chosen,sizeof chosen,"从 %.10s 起，结束不限",u.from);
            else snprintf(chosen,sizeof chosen,"截至 %.10s 当天",u.to);
            caption=chosen;
        }
    }
    label(root,729,421,261,caption,muted,&hc16,LV_TEXT_ALIGN_CENTER);
}
static bool chosen_span(Span &s) {
    auto &u=prefs_ui;
    if(u.from[0] && !date_utc(u.from,s.from_ms)) return false;
    if(u.to[0]) {
        if(!date_utc(u.to,s.until_ms)) return false;
        s.until_ms+=86400000LL;
    }
    if(s.from_ms) s.from_ms-=u.range_zone.delta();
    if(s.until_ms) s.until_ms-=u.range_zone.delta();
    return !s.until_ms || s.until_ms>s.from_ms;
}
static void wifi_startup(lv_obj_t *root) {
    const auto &n=live->network;
    auto &u=prefs_ui;
    auto p=modal(root,716,356);
    bool remove=u.network_page==3;
    if(u.network_page==1) {
        label(p,24,40,400,"开机重连",ink,&hc20);
        key(p,564,16,128,"关闭",net_back);
        label(p,24,105,200,"已保存网络",muted,&hc16);
        label(p,24,142,664,n.saved_ssid[0]?n.saved_ssid:n.profile==WifiState::damaged?"无法读取":"未设置",ink,&hc18);
        label(p,24,193,250,"当前连接",muted,&hc16);
        label(p,24,230,664,n.link==Link::online?n.ssid:"未连接",ink,&hc18);
        if(n.saved_ssid[0] || n.profile==WifiState::damaged) key(p,24,280,174,"移除保存",net_clear,false,danger);
        if(n.link==Link::online) key(p,470,280,222,"保存当前网络",net_save,true);
    } else {
        label(p,24,42,658,remove?"移除已保存网络？":"开机自动连接此网络？",ink,&hc20);
        label(p,24,105,663,remove?n.saved_ssid:n.ssid,sky);
        label(p,24,162,663,remove?"当前连接保持不变。":"网络密码将保存在本机，未加密。",remove?muted:danger,&hc18);
        label(p,24,204,664,remove?"下次开机不再自动连接。":n.saved_ssid[0]?"将替换已保存网络。重启后共享关闭。":"重启后共享关闭。",muted);
        key(p,remove?280:498,280,170,"取消",net_back);
        key(p,remove?467:24,280,206,remove?"确认移除":"确认保存",net_yes,!remove,remove?danger:ink);
        if(u.feedback) label(p,24,249,650,u.feedback,danger,&hc16);
    }
}
static void settings(lv_obj_t *root) {
    bool combined=false;
    auto &u=prefs_ui;
    auto &n=live->network;
    auto &f=live->download;
    // A folder belongs to one card. A rejected stop still belongs to the
    // running job, even if the card changed while the finger was down.
    if(u.pane==2 && u.source!=Journal::epoch() && u.feedback==folder_failed) u.feedback=nullptr;
    u.source=Journal::epoch();
    if(u.saved==FileState::writing && (f.state!=u.saved || f.finishing) && u.pane==2 && !u.keyboard) u.feedback=nullptr;
    u.health=live->health.stamp;u.link=n.link;u.sharing=n.sharing;u.synced=n.synced;u.expired=n.expired;u.manual=n.manual;u.saved=f.state;u.paused=f.paused();u.stopping=f.stopping;u.finishing=f.finishing;u.storage=live->storage;u.medium=live->medium;
    u.backlogged=live->power_warning();
    memcpy(u.ip,n.ip,sizeof(u.ip));u.profile=n.profile;
    u.wifi.generation=n.generation;
    memcpy(u.network_name,n.ssid,sizeof(u.network_name));memcpy(u.saved_name,n.saved_ssid,sizeof(u.saved_name));
    u.saved_source=n.time.save;u.time_rev=n.time.revision;
    auto divider=settings_rail(root);
    using monitor::Sheet;
    label(root,241,86,465,titles[u.pane],ink,&hc20);
    if(u.pane==5) {
        if(installations && live->storage && !installations->busy() && copies_ui.page!=CopyUI::writing)
            monitor::sheet(divider,Sheet::copies);
        show_copies(root);return;
    }
    if(u.pane==3) {monitor::sheet(divider,Sheet::version);version_info(root);return;}
    if(u.pane==4) {
        monitor::sheet(divider,Sheet::zone);
        zone_editor(root);
        if(edit_zone.minutes==live->zone.minutes && live->zone_state!=ZoneState::damaged && live->zone_state!=ZoneState::failed) {
            if(save_server) key(root,648,448,166,"网络校时",server_open,false,sky);
            if(change_clock) key(root,825,448,166,"手动校时",clock_open,false,sky);
        }
        if(u.keyboard==7) source_picker(root);
        else if(u.keyboard>=5) calendar_input(root);
        return;
    }
    if(!u.pane) {
        if(emblems) key(root,461,62,130,"设备标志",mark_open,false,sky);
        if(light.set) key(root,603,62,146,"屏幕亮度",lamp_open,false,sky);
        if(save_identity) key(root,761,62,233,"名称、位置与编号",id_open,false,sky);
        if(light.theme_failed) label(root,337,86,122,"外观保存失败",danger,&hc16);
        else if(live->light_state==LightSave::brightness_only) label(root,337,86,122,"主题读取失败",danger,&hc16);
        else if(live->light_state==LightSave::theme_only) label(root,337,86,122,"亮度读取失败",danger,&hc16);
        else if(live->light_state==LightSave::damaged) label(root,337,86,122,"显示设置异常",danger,&hc16);
        else if(live->identity_state==IdentityState::damaged) label(root,337,86,122,"名称读取失败",danger,&hc16);
        else if(live->identity_state==IdentityState::ok) label(root,337,86,122,"已保存",sky,&hc16);
        monitor::sheet(divider,Sheet::counters);
        auto card=box(root,240,126,754,281,panel);
        label(card,22,35,164,live->simulated?"设备监控 · 模拟":"设备监控",bg,&hc20);
        clock_label=label(card,406,35,324,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        const auto &h=live->health;
        if(h.reset!=PowerReset::none) {
            box(card,189,23,3,24,danger,0);
            label(card,201,35,200,h.reset==PowerReset::brownout?"上次重启 · 供电欠压":"上次重启 · 电源波动",danger,&hc18);
        }
        const char *rows[]={"存储占用","CPU 占用","片内堆占用","PSRAM 占用"};
        int rates[]={live->storage && h.disk_total?int(100*h.disk_used/h.disk_total):-1,h.cpu,h.heap,h.psram};
        // Freeze the four meter widths with this page, just as the
        // captions are frozen. Avoid eight extra child objects.
        uintptr_t ticks=0;
        for(int i=0;i<4;i++) {
            int y=91+i*50;
            label(card,22,y,174,rows[i],header_text,&hc18);
            char buf[88];
            bool ok=h.stamp && rates[i]>=0;
            if(!ok) snprintf(buf,sizeof(buf),"%s",!i && live->medium==Media::isolated?"SD 卡已隔离":!i && !live->storage?"SD 卡不可用":h.stamp?"暂无读数":"读取中");
            else if(!i) snprintf(buf,sizeof(buf),"%.1fG / %.1fG",double(h.disk_used)/1e9,double(h.disk_total)/1e9);
            else snprintf(buf,sizeof(buf),"%d %%",rates[i]);
            label(card,537,y,193,buf,!i&&!live->storage?danger:ink,&hc18,LV_TEXT_ALIGN_RIGHT);
            if(ok && rates[i]>0) ticks|=uintptr_t(rates[i]>100?100:rates[i])<<(i*8);
        }
        lv_obj_add_event_cb(card,monitor::readout,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(ticks));
        if(live->config_fault) label(root,242,432,260,"配置读取失败，修改已锁定",danger,&hc16);
        else label(root,242,432,330,"本次运行 · 采样窗口（个）",ink,&hc18);
        auto saved=n.time.save;
        if(saved!=TimeSave::idle) {
            const char *result=saved==TimeSave::pending?"正在保存校时设置":saved==TimeSave::ok?"校时设置已保存":
                saved==TimeSave::error?"保存失败，网络校时已停":"校时设置损坏，网络校时已停";
            label(root,603,428,388,result,saved>=TimeSave::error?danger:sky,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
        archive_warning=label(root,saved==TimeSave::idle?635:505,432,saved==TimeSave::idle?355:84,"",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        const char *captions[]={"已写入","等待写入","已漏写","写入未确认"};
        for(int i=0;i<4;++i) {
            int x=242+i*190;
            label(root,x,469,180,captions[i],muted,&hc18);
            archive_values[i]=label(root,x,502,170,"",ink,&hc20);
        }
        if(light.open) lamp_modal(root);
        return;
    }
    if(u.pane==1) {
        monitor::sheet(divider,n.sharing?Sheet::sharing:Sheet::devices);
        const char *states[]={"未连接","连接中","已连接","正在重连","启动失败","上次联网中断，本次启动已暂停重连"};
        label(root,242,161,420,live->simulated && !request_wifi?"离线模拟":states[int(n.link)],u.link>=Link::failure?danger:sky,&hc20);
        if(n.link==Link::online) label(root,242,211,440,n.ip,ink,&hc20);
        if(live->simulated && !request_wifi) label(root,242,222,665,"电脑演示不连接无线网络",muted,&hc16);
        else {
            key(root,801,62,193,"开机重连",net_prefs,false,sky);
            if(n.ssid[0]) {
                char name[38];memcpy(name,n.ssid,33);
                for(int len=int(strlen(n.ssid));len>0 && !fits(name,&hc16,468);) strcpy(name+(--len),"...");
                label(root,242,250,468,name,muted,&hc16);
            }
            const char *info=n.profile==WifiState::failed?"开机网络未确认":n.profile==WifiState::damaged?"开机网络读取失败":
                n.profile==WifiState::removed?"已移除保存的网络":n.saved_ssid[0] && n.link!=Link::suspended?"已设置开机重连":nullptr;
            if(info) label(root,492,86,290,info,n.profile>=WifiState::failed?danger:muted,&hc16);
            key(root,242,282,190,n.link==Link::idle?"连接 Wi-Fi":"更换网络",change_wifi);
            if(n.link==Link::suspended && n.saved_ssid[0]) key(root,446,282,184,"重新连接",retry_net,false,sky);
            else if(n.link!=Link::idle) key(root,446,282,162,"断开连接",forget_wifi,false,danger);
            if(n.sharing) local_qr(root,false);
            if(n.link==Link::online) {
                key(root,242,368,204,n.sharing?"关闭共享":"开启只读共享",share_wifi,!n.sharing);
                label(root,242,446,475,"HTTP 明文访问，仅用于可信局域网",muted,&hc16);
            }
        }
    } else {
        Span span{};
        bool valid=chosen_span(span);
        char date_label[64];
        bool busy=f.state==FileState::writing;
        const bool blocked=live->reader!=ReadHealth::ready;
        const bool stopped=live->medium==Media::isolated;
        if(f.content==Contents::archive) u.watching=0;
        if(busy && f.content!=Contents::archive) u.watching=f.ticket;
        bool receipt_only=!busy && u.watching==f.ticket && pending_receipt() &&
            !stopped && !blocked && !u.keyboard && !f.paused() && live->storage;
        if((busy && f.content!=Contents::archive) || receipt_only) {
            if(f.finishing || receipt_only) {
                char from[25],until[25],summary[160];
                exact_time(from,f.range.from_ms);exact_time(until,f.range.until_ms);
                snprintf(summary,sizeof summary,"%s    %s  至  %s    不含结束时刻",zone_name(),from,until);
                label(root,242,150,745,summary,ink,&hc18);
                if(receipt_only) {
                    bool good=f.state==FileState::done && !f.previous(true) && !f.report.corrupt && !f.prior_uncertain && !f.residue;
                    const char *outcome=good?(live->simulated?"曲线模拟导出完成":"曲线导出完成"):
                        f.state==FileState::cancelled?"曲线导出已停止":f.state==FileState::unconfirmed?"曲线文件未确认":"请检查曲线导出结果";
                    label(root,242,215,740,outcome,good?sky:danger,&hc20);
                    if(good) {
                        snprintf(summary,sizeof summary,"%s    %lu 份 CSV    %llu 行数据",f.name,(unsigned long)f.parts,(unsigned long long)f.rows);
                        label(root,242,267,740,summary,ink,&hc18);
                    } else if(f.state==FileState::unconfirmed) {
                        snprintf(summary,sizeof summary,"文件编号  %08lX    请勿删除或使用",(unsigned long)f.uncertain_id);
                        label(root,242,267,740,summary,ink,&hc18);
                    }
                    key(root,242,352,218,f.state==FileState::unconfirmed?"查看曲线异常":"查看曲线结果",show_curve_job,true);
                    key(root,482,352,218,"新建原始数据导出",switch_raw_form,false,sky);
                } else {
                    u.progress=check_meter(root,242,215,"正在核验曲线文件");
                    if(pending_receipt()) key(root,242,352,218,"查看曲线进度",show_curve_job,false,sky);
                }
            } else {
                label(root,242,186,745,f.stopping?"正在停止导出":"仪表正在导出所选曲线",ink,&hc20);
                if(!f.stopping) label(root,242,246,750,"可在仪表的「操作」中查看进度或停止导出",muted,&hc16);
            }
            char prior[164]{};
            previous_copy(prior,f);
            if(*prior && !(receipt_only && f.state==FileState::unconfirmed)) label(root,242,317,740,prior,danger,&hc16);
            return;
        }
        char saved_zone[12];
        const bool dated=*u.from||*u.to;
        if(f.paused() && !u.keyboard && (!n.sharing || !live->storage)) {
            paused_copy(root,242,136,735,f);
            box(root,242,354,736,1,rule);
            const bool available=!blocked && request_wifi && live->storage;
            if(blocked && live->storage) {
                label(root,242,388,700,"手机下载暂停",ink,&hc18);
                label(root,242,423,700,read_issue(),live->reader==ReadHealth::unresolved?danger:muted,&hc16);
            } else label(root,242,395,485,stopped?"SD 卡已隔离，手机下载暂停":!live->storage?"SD 卡不可用，手机下载暂停":
                  !request_wifi?"离线模拟，无法使用手机下载":n.link==Link::online?"手机共享已关闭":"未连接网络，手机共享不可用",muted);
            if(available) key(root,755,373,220,n.link==Link::online?"去开启共享":"局域网访问",section_id+1);
            if(live->power_warning()) {
                if(stopped) label(root,641,136,337,"仍有记录待写，暂勿断电",danger,&hc18,LV_TEXT_ALIGN_RIGHT);
                else label(root,242,468,670,"仍有记录待写，暂勿断电",danger,&hc18);
            }
            return;
        }
        auto destination=Sheet::dates;
        if(!blocked && !u.keyboard && valid && live->storage && !stopped) {
            if(n.sharing) destination=Sheet::scan;
            else if(!busy && request_wifi) destination=Sheet::phone;
            else if(!request_wifi) destination=Sheet::file;
        }
        monitor::sheet(divider,destination);
        label(root,404,87,562,"全部入库测点与报警  ·  文件时间 UTC",muted,&hc16);
        (dated?u.range_zone:live->zone).format(saved_zone);
        snprintf(date_label,sizeof(date_label),"开始日期 · %.19s",saved_zone);
        label(root,242,150,220,date_label,bg,&hc16,LV_TEXT_ALIGN_CENTER);
        snprintf(date_label,sizeof(date_label),"结束日期 · %.19s",saved_zone);
        label(root,477,150,222,date_label,bg,&hc16,LV_TEXT_ALIGN_CENTER);
        bool same=valid && f.content==Contents::archive && f.range.from_ms==span.from_ms && f.range.until_ms==span.until_ms;
        if(busy || stopped) {
            label(root,242,198,217,*u.from?u.from:"不限",ink,&hc20);
            label(root,477,198,217,*u.to?u.to:"不限",ink,&hc20);
        } else {
            key(root,242,174,218,*u.from?u.from:"不限",begin_id,false,sky);
            key(root,476,174,218,*u.to?u.to:"不限",end_id,false,sky);
        }
        if(!valid) label(root,242,260,291,"结束日期不能早于开始日期",danger,&hc16);
        else if(live->storage) {
            const char *scope=!*u.from && !*u.to?"全部日期，含未校时记录":
                !*u.to?"从开始当天起，不含未校时记录":
                !*u.from?"截至结束当天，不含未校时记录":
                !strcmp(u.from,u.to)?"仅选中当天，不含未校时记录":"含起止当天，不含未校时记录";
            if(dated && u.range_zone.minutes!=live->zone.minutes)
                label(root,242,260,291,"沿用原时差，不含未校时记录",sky,&hc16);
            else label(root,242,dated && !busy?260:250,291,scope,muted,&hc16);
        }
        if(!busy && !stopped && dated) key(root,544,236,150,"清除日期",reset_dates);
        bool done=same && f.state==FileState::done;
        bool old=done && f.previous(live->storage);
        bool partial=done && f.report.corrupt;
        bool retry=same && !u.rejected_source && (f.state==FileState::read_failed || f.state==FileState::failed || f.state==FileState::space_unknown);
        if(stopped && !u.keyboard && !busy) {
            box(root,720,159,1,271,rule);
            label(root,739,198,255,"SD 卡已隔离",danger,&hc20,LV_TEXT_ALIGN_CENTER);
            label(root,730,244,272,"本机导出和手机下载均暂停",ink,&hc18,LV_TEXT_ALIGN_CENTER);
            label(root,730,292,272,"请联系维护人员检查存储卡",ink,&hc18,LV_TEXT_ALIGN_CENTER);
            if(live->power_warning()) label(root,730,367,272,"仍有记录待写，暂勿断电",danger,&hc18,LV_TEXT_ALIGN_CENTER);
        }
        if(blocked && !u.keyboard && !busy && live->storage) {
            label(root,721,199,278,f.paused()?"手机下载暂停":"本机导出和手机下载均暂停",ink,&hc20,LV_TEXT_ALIGN_CENTER);
            label(root,721,238,278,read_issue(),live->reader==ReadHealth::unresolved?danger:muted,&hc16,LV_TEXT_ALIGN_CENTER);
            if(live->reader==ReadHealth::recovering) label(root,721,273,278,f.paused()?"恢复后请重新扫码":"恢复后请重新下载",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        }
        if(!blocked && !u.keyboard && n.sharing && valid && live->storage) {
            local_qr(root,true);
            if((partial && !old) || retry) label(root,729,451,261,partial?"同一存储卡，扫码也可能缺数据":"同一存储卡，扫码也可能失败",danger,&hc16,LV_TEXT_ALIGN_CENTER);
            else if(live->backlogged) label(root,729,451,261,"补写后请重新下载",danger,&hc16,LV_TEXT_ALIGN_CENTER);
        }
        if(f.paused()) {
            paused_copy(root,242,309,462,f);
            if(!blocked && !u.keyboard && valid && n.sharing && live->storage)
                label(root,729,live->backlogged?481:451,261,"从当前卡入库记录重新生成 CSV",muted,&hc16,LV_TEXT_ALIGN_CENTER);
            if(live->backlogged) label(root,242,501,461,"仍有记录待写，暂勿断电",danger,&hc18);
            if(u.keyboard>=3) calendar_input(root);
            return;
        }
        if(done) {
            char msg[160];
            const char *title=stopped?"文件待核验，暂勿使用":old?(u.rejected_source?"存储已变化，未开始导出":live->storage?"存储已变化，请核对 SD 卡":"无法访问，请检查 SD 卡"):
                              partial?(dated?"无法确认时段数据完整性":f.rows?"仅导出部分数据":"未读到有效记录"):
                              live->simulated?"模拟导出完成":"已导出到 SD 卡";
            label(root,242,308,270,title,stopped?ink:old || partial?danger:sky,&hc20);
            if(f.residue && f.prior_uncertain) {
                snprintf(msg,sizeof msg,"%s%.8s.TMP 未清理",old?"原卡 ":"",f.name);
                label(root,513,308,210,msg,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
            }
#ifdef _WIN32
            if(live->simulated && !old) key(root,523,434,174,u.feedback==folder_failed?"重试打开文件夹":"打开文件夹",reveal_export,!partial);
#endif
            const char *where=live->simulated?"临时目录":"SD 卡根目录";
            snprintf(msg,sizeof(msg),"%s / %s%s    %lu 份 CSV",where,f.parts>1?"文件夹 ":"",f.name,(unsigned long)f.parts);
            if(f.prior_uncertain) snprintf(msg,sizeof msg,"%s    %s%s    %lu 份 CSV",partial?"部分数据":"已保存",f.parts>1?"文件夹 ":"",f.name,(unsigned long)f.parts);
            if(old) snprintf(msg,sizeof(msg),"上次导出    %s%s    %lu 份 CSV",f.parts>1?"文件夹 ":"",f.name,(unsigned long)f.parts);
            label(root,242,356,478,msg,old?muted:ink,&hc18);
            snprintf(msg,sizeof(msg),"%llu 行数据",(unsigned long long)f.rows);
            if(partial) snprintf(msg+strlen(msg),sizeof(msg)-strlen(msg),"    未读出 %lu 条%s",(unsigned long)f.report.corrupt,dated?"，日期未知":"");
            label(root,242,395,474,f.rows || partial || (dated && f.report.undated)?msg:
                  old?"上次文件仅含表头":"所选范围无数据，文件仅含表头",partial?danger:muted,&hc16);
            if(dated && f.report.undated) {
                snprintf(msg,sizeof(msg),"已跳过未校时记录 %lu 条",(unsigned long)f.report.undated);
                label(root,242,418,474,msg,muted,&hc16);
            }
        }
        if(same && !u.rejected_source && f.state==FileState::cancelled) label(root,242,371,460,"已停止，未生成导出文件。原始数据保留",muted);
        if(same && !u.rejected_source && f.state==FileState::low_space) label(root,242,371,460,"空间不足，已停止导出以保留采集空间",danger);
        const bool uncertain=same && f.state==FileState::unconfirmed;
        if(!same && f.state==FileState::unconfirmed && !u.feedback) {
            char prior[126];
            snprintf(prior,sizeof prior,"%s %08lX 未确认，请勿使用或删除%s",
                     f.content==Contents::archive?"上次导出":"上次图表导出",(unsigned long)f.uncertain_id,
                     f.check_original(live->storage)?"，请检查原卡":"");
            label(root,242,507,713,prior,danger,&hc16);
        }
        if(uncertain) {
            char id[80];snprintf(id,sizeof id,"文件编号  %08lX",(unsigned long)f.uncertain_id);
            label(root,242,308,462,f.check_original(live->storage)?"上次导出未确认，请检查原卡":"导出结果未确认",danger,&hc20);
            label(root,242,351,462,id,ink);
            label(root,242,390,474,"原文件请交维护人员核查，请勿删除或使用",ink,&hc18);
        } else if(retry) {
            label(root,242,308,294,f.state==FileState::read_failed?"历史记录读取中断":
                  f.state==FileState::space_unknown?"无法查询剩余空间":"导出失败",danger,&hc20);
            label(root,242,361,460,blocked || stopped?"未生成导出文件":"未生成文件，请检查存储卡后重试",ink,&hc18);
        }
        if(f.prior_uncertain && !u.keyboard) {
            char msg[164]{};
            previous_copy(msg,f);
            if(same && !done && f.residue) strcat(msg,"  ·  临时目录未清理");
            label(root,242,507,475,msg,danger,&hc16);
            if(u.feedback) label(root,728,507,268,u.feedback,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
            combined=true;
        } else if(same && f.residue && !uncertain && !u.keyboard) {
            label(root,242,507,466,"临时目录未清理，请检查存储",danger,&hc16);
            if(u.feedback) label(root,728,507,268,u.feedback,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
            combined=true;
        }
        const bool receipt=uncertain || (same && f.state!=FileState::idle && !u.rejected_source);
        if(busy && f.finishing) {
            u.progress=check_meter(root,242,309,"正在核验文件");
        } else if(busy) {
            label(root,242,289,463,f.stopping?"正在停止导出":live->simulated?"正在模拟导出":"正在导出，请勿拔卡",ink,&hc20);
            u.progress=label(root,242,338,470,"",sky,&hc18);
            if(!f.stopping && !f.finishing) u.stop=key(root,528,434,166,"停止导出",cancel_export,false,danger);
        } else if(stopped) {
            if(!receipt && !done) {
                label(root,242,306,452,"新记录无法写入",ink,&hc20);
                label(root,242,352,455,"实时读数仍可在「仪表」查看",ink,&hc18);
            }
        } else if(blocked && live->storage) {
            if(live->backlogged) label(root,242,456,461,"仍有记录待写，暂勿断电",danger,&hc18);
        } else if(!live->local_copy_ready() && !old && !receipt && !done) {
            const bool writing=live->medium==Media::writable;
            const char *state=!live->storage?"SD 卡不可用":live->medium==Media::full?"SD 空间不足":
                writing?"正在补写记录":"SD 写入失败，本机导出暂停";
            label(root,242,308,458,state,writing?sky:danger,&hc20);
            const char *next=writing?"请保持供电，补写结束后再导出":
                live->storage && live->backlogged?"设备会自动重试。持续失败请联系维护人员":
                live->storage?"无法本机导出，请联系维护人员检查存储卡":"无法导出，请联系维护人员检查存储卡";
            label(root,242,353,470,next,ink,&hc18);
        } else if(live->storage && !live->local_copy_ready()) {
            label(root,242,456,270,live->backlogged?"仍有记录待写，暂勿断电":"无法本机导出，请检查存储卡",danger);
        } else if(live->storage && headroom(live->config,live->medium,live->health.disk_total,live->health.disk_used).copy_low) {
            label(root,242,456,270,"余量仅供采集，无法本机导出",danger,&hc16);
        } else if(live->storage && valid) {
            if(u.rejected_source && !done && !uncertain) {
                label(root,242,307,462,"存储已变化，未开始导出",danger,&hc20);
                label(root,242,352,462,"请核对 SD 卡后重试",ink);
            }
            key(root,242,434,267,uncertain?(dated?"按所选日期另存":"另存全部日期"):old?"重新导出到当前卡":(retry || partial)?"重试导出":done?"再次导出":live->simulated?"本机导出模拟 CSV":*u.from||*u.to?"按日期导出到 SD 卡":"全部导出到 SD 卡",
                send_file,!done || partial || old);
            if(uncertain) label(root,521,458,186,"保留原编号文件",muted,&hc16);
        } else if(!live->storage && !old) label(root,242,448,663,"SD 卡不可用",danger);
        if(!blocked && request_wifi && !busy && !n.sharing && live->storage && valid) {
            const char *state=n.link==Link::online?"手机共享已关闭":
                n.link==Link::lost?"网络中断，正在重连":
                n.link==Link::starting?"正在连接网络":
                n.link==Link::suspended?"自动重连已暂停":
                n.link==Link::failure?"网络启动失败":"未连接网络";
            label(root,730,232,262,state,muted,&hc18,LV_TEXT_ALIGN_CENTER);
            key(root,756,266,210,n.link==Link::online?"去开启共享":"局域网访问",section_id+1);
        }
    }
    if(u.network_page) {wifi_startup(root);return;}
    if(u.feedback && !u.keyboard && !combined) label(root,242,507,727,u.feedback,danger,&hc16);
    if(u.keyboard==1 || u.keyboard==2) wifi_keyboard(root);
    if(u.keyboard>=3) calendar_input(root);
}
static void settings_event(int id) {
    auto &u=prefs_ui;
    u.rejected_source=false;
    u.feedback=nullptr;
    if(id==switch_raw_form) {u.watching=0;return;}
    if(id==server_open || u.keyboard==7) {source_edit(id);return;}
    if(id>=section_id && id<section_id+6) {
        u.pane=id-section_id;
        if(u.pane==4) edit_zone=live->zone;
        if(u.pane==5) enter_copies();
        return;
    }
    if(id==net_prefs || id==net_clear || id==net_save) {
        u.network_page=id==net_prefs?1:id==net_clear?3:2;return;
    }
    if(id==net_back) {u.network_page=u.network_page>1?1:0;return;}
    if(id==net_yes) {
        WifiRequest req{};
        req.op=u.network_page==3?Operation::erase:Operation::remember;
        if(req.op==Operation::remember && live->network.link!=Link::online) {u.feedback="网络已断开";return;}
        memcpy(req.ssid,live->network.ssid,sizeof(req.ssid));
        if(!request_wifi || !request_wifi(req)) {u.feedback="网络忙，请稍后重试";return;}
        u.network_page=0;return;
    }
    if(id==retry_net) {
        WifiRequest req{};req.op=Operation::retry_saved;
        if(!request_wifi || !request_wifi(req)) u.feedback="网络忙，请稍后重试";
        return;
    }
    if(id==change_wifi) {u.keyboard=1;u.reveal=false;return;}
#ifdef _WIN32
    if(id==reveal_export) {
        if(!live->simulated || !reveal_csv(live->download)) u.feedback=folder_failed;
        return;
    }
#endif
    if(id==cancel_export) {
        if(!request_copy || !request_copy({},true,nullptr,0)) u.feedback="未能停止，请核对导出状态";
        return;
    }
    if(live->medium==Media::isolated && (id==begin_id || id==end_id || id==reset_dates ||
       (u.keyboard!=5 && (id==date_accept || id==date_erase || (id>=date_digit && id<date_digit+10))))) return;
    if(live->download.paused() && (!live->storage || !live->network.sharing) &&
       (id==begin_id || id==end_id || id==reset_dates)) return;
    if(live->download.state==FileState::writing &&
       (id==begin_id || id==end_id || id==reset_dates || id==send_file)) return;
    if(id==begin_id || id==end_id) {
        if(!u.from[0] && !u.to[0]) u.range_zone=live->zone;
        u.keyboard=id==begin_id?3:4;u.date[0]=0;return;
    }
    if(id==reset_dates) {u.from[0]=u.to[0]=0;return;}
    if(id==clock_open) {u.keyboard=5;u.date[0]=0;return;}
    if(id==clock_set) {
        if(!change_clock || !change_clock(u.chosen)) {u.feedback="无法校时";return;}
        u.keyboard=0;query_again();return;
    }
    if(id==date_cancel) {u.keyboard=0;return;}
    if(id==date_accept) {
        int64_t temp;
        if(u.keyboard==5) {
            if(strlen(u.date)!=16) {u.feedback="请填完整日期、小时和分钟";return;}
            if(!minute_utc(u.date,temp) || temp-live->zone.delta()<1704067200000LL || temp-live->zone.delta()>=4102444800000LL) {
                u.feedback="日期或时间无效";return;
            }
            u.chosen=temp-live->zone.delta();u.keyboard=6;return;
        }
        if(!date_utc(u.date,temp)) {u.feedback="请输入有效的八位日期";return;}
        memcpy(u.keyboard==3?u.from:u.to,u.date,sizeof(u.from));u.keyboard=0;return;
    }
    if(id==date_erase || (id>=date_digit && id<date_digit+10)) {
        int n=int(strlen(u.date));
        if(id==date_erase) {
            if(n) --n;
            if(n && strchr("- :",u.date[n-1])) --n;
        } else if(n<(u.keyboard==5?16:10)) {
            if(n==10) u.date[n++]=' ';
            if(n==13) u.date[n++]=':';
            if(n==4 || n==7) u.date[n++]='-';
            u.date[n++]=char('0'+id-date_digit);
        }
        u.date[n]=0;return;
    }
    if(id==send_file) {
        if(live->reader!=ReadHealth::ready || live->download.paused()) return;
        Span s{};
        if(!chosen_span(s) || !request_copy || !request_copy(s,false,nullptr,u.source)) {
            u.rejected_source=u.source!=Journal::epoch();
            if(!u.rejected_source) u.feedback=live->download.state==FileState::unconfirmed && live->download.content==Contents::archive?
                "另存未开始，请检查存储":"未开始导出，请检查存储";
        }
        return;
    }
    if(id==ssid_id || id==password_id) {u.keyboard=id==ssid_id?1:2;return;}
    if(id==show_pass) {u.reveal=!u.reveal;return;}
    if(id==shift_id) {u.upper=!u.upper;u.symbols=false;return;}
    if(id==symbol_id) {u.symbols=!u.symbols;return;}
    if(id==exit_keyboard) {u.keyboard=0;u.wifi={};return;}
    if(id==join_wifi || id==share_wifi || id==forget_wifi) {
        if(id==join_wifi && (!u.wifi.ssid[0] || strlen(u.wifi.pass)<8)) {
            u.feedback="请输入网络名称和至少 8 位密码";return;
        }
        u.wifi.op=id==join_wifi?Operation::join:id==forget_wifi?Operation::disconnect:u.sharing?Operation::revoke:Operation::share;
        if(!request_wifi || !request_wifi(u.wifi)) {u.feedback="网络忙，请稍后重试";return;}
        u.wifi={};u.keyboard=0;return;
    }
    char *v=u.keyboard==1?u.wifi.ssid:u.wifi.pass;
    size_t n=strlen(v);
    if(id==del_id) {if(n) v[n-1]=0;return;}
    if(n>=(u.keyboard==1?32u:63u)) {u.feedback="已到长度上限";return;}
    if(id==space_id) v[n]=' ';
    else if(id>=character_id && id<character_id+40) v[n]=keys_wifi((id-character_id)/10)[(id-character_id)%10];
    v[n+1]=0;
}
