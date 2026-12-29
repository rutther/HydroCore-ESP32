enum {log_inputs=429};
static bool show_inputs;
enum {log_open=lab_fail+1,log_close,log_next,log_prev,log_past,log_detail,log_stop=log_detail+6};
static uint8_t missing_code[DecisionLog::capacity],missing_address[DecisionLog::capacity];
static int log_page=-1,log_selected=-1;
static bool past_log;
static void take_log(bool previous) {
    auto &frozen=panel_history->frozen;
    memset(missing_code,0,sizeof missing_code);
    if(!previous || (!live->past.unresolved && !live->past.missing_slots)) frozen=previous?live->past.history:live->log;
    else {
        // Present the last 30 slots in timestamp-independent ring order.
        // These visual placeholders are never sent to control or statistics.
        auto &past=live->past;
        frozen.head=frozen.used=0;
        for(int i=0,k=0,g=0;i<DecisionLog::capacity;i++) {
            auto &row=frozen.entries[DecisionLog::capacity-1-i];
            const auto &gap=past.gaps[g];
            if(!(past.missing_slots & (1u<<i))) ++g;
            if(past.missing_slots & (1u<<i)) {
                row={};
                missing_code[i]=255;
            } else if(gap.protocol) {
                row={};row.ms=gap.ms;row.utc=gap.utc;row.batch=gap.batch;
                row.plan=gap.plan;row.mask=gap.mask;
                missing_code[i]=gap.protocol;missing_address[i]=gap.address;
            } else if(k<past.history.used) row=past.history.at(k++);
            else break;
            ++frozen.used;
        }
    }
    past_log=previous;log_page=0;log_selected=-1;
}
static void log_event(int id) {
    const auto &frozen=panel_history->frozen;
    if(id==log_inputs && log_selected>=0) {show_inputs=!show_inputs;return;}
    show_inputs=false;
    if(id==log_open) take_log(log_page>=0 && past_log);
    if(id==log_past) take_log(!past_log);
    if(id==log_close) {
        if(log_selected>=0) {
            log_selected=-1;
            if(past_log) {
                int previous=log_page;
                take_log(true);
                if(previous*6<panel_history->frozen.used)log_page=previous;
            }
        }
        else log_page=-1;
    }
    if(id>=log_detail && id<log_stop) {
        int i=log_page*6+id-log_detail;
        if(frozen.at(i).proof.count) log_selected=i;
    }
    if(id==log_next && (log_page+1)*6<frozen.used) ++log_page;
    if(id==log_prev && log_page>0) --log_page;
    if(id==log_stop) {halt_engine({*live,Pause::manual});log_page=-1;}
}
static void show_trigger(lv_obj_t *p,const LogItem &item) {
    const auto &proof=item.proof;
    char b[140];
    snprintf(b,sizeof(b),"模拟触发   /   计划 %02u",item.plan);
    label(p,24,44,405,b,ink,&hc20);
    key(p,802,20,142,"返回记录",log_close);
    if(!past_log && !live->decision.stopped) key(p,492,20,167,pause_caption,log_stop,false,danger);
    char stamp[48]="触发时未校时 · 日期未知";
    if(item.utc) {
        time_t sec=time_t((item.utc+live->zone.delta())/1000);struct tm dt{};
#ifdef _WIN32
        gmtime_s(&dt,&sec);
#else
        gmtime_r(&sec,&dt);
#endif
        strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S",&dt);
    }
    if(past_log) snprintf(b,sizeof b,"开机批次 %lu    %s %s    开机后 %lld 秒",
             (unsigned long)item.batch,stamp,item.utc?zone_name():"",(long long)(item.ms/1000));
    else snprintf(b,sizeof b,"%s %s    开机后 %lld 秒",stamp,item.utc?zone_name():"",(long long)(item.ms/1000));
    label(p,24,93,914,b,muted,&hc16);
    auto mode=proof.kind==Trigger::all?"全部条件同时满足":"任一条件满足";
    if(proof.sustain) snprintf(b,sizeof b,"%s    持续 %u 秒",mode,proof.sustain);
    else snprintf(b,sizeof b,"%s    无需持续等待",mode);
    if(proof.reduction.kind()==1) strcat(b,proof.reduction.basis());
    label(p,24,142,655,b,sky,&hc20);
    if(proof.reduction.code) key(p,704,117,240,show_inputs?"查看触发条件":"参与计算的读数",log_inputs,false,sky);
    if(proof.reduction.code && show_inputs) {
        const unsigned n=proof.reduction.count();
        label(p,24,194,175,"测点 / 地址",muted,&hc16);
        label(p,208,194,438,"采样顺序    从早到晚",muted,&hc16);
        int right=n==3?644:810;
        label(p,right,194,145,proof.reduction.title(),sky,&hc16);
        if(n==3) label(p,811,194,133,"触发条件",muted,&hc16);
        for(int j=0;j<proof.count;j++) {
            const auto &a=proof.row[j];
            const auto &f=lookup(a.protocol)->field[a.metric];
            int y=251+74*j;
            box(p,24,y-36,920,1,rule);
            snprintf(b,sizeof b,"%s  /  %u",f.title,a.address);
            label(p,24,f.unit[0]?y-13:y,177,b,ink,&hc16);
            if(f.unit[0]) label(p,24,y+12,177,f.unit,muted,&hc16);
            for(unsigned k=0;k<n;k++) {
                evidence_text(b,sizeof b,proof.inputs[j][k]);
                label(p,208+(n==3?143:119)*(k%5),y+(n<=5?0:k<5?-14:14),n==3?140:117,b,ink,&hc16);
            }
            evidence_text(b,sizeof b,a.value);
            if(proof.reduction.displayed() && a.value==a.trip && proof.side(j)) {
                snprintf(b,sizeof b,"约 %.10g",proof.precise_mean(j));
                if(!fits(b,&hc16,140) || strtod(b+strlen("约 "),nullptr)==displayed::Term::from(a.trip).number())
                    snprintf(b,sizeof b,"略%s %s",proof.side(j)<0?"低于":"高于",ReadingText(a.trip).s);
            }
            label(p,right,y,145,b,sky,&hc16);
            if(n==3) {
                snprintf(b,sizeof b,"%s %s",a.op().symbol(),ReadingText(a.trip).s);
                label(p,811,y,133,b,ink,&hc16);
            }
        }
    } else {
    const int col[]={24,200,385,566,770,946};
    const char *title[]={"测点 / 地址","触发条件","当时读数","采样距判断","判断结果"};
    if(proof.reduction.code) {title[2]=proof.reduction.title();title[3]="末次读数 / 距判断";}
    for(int k=0;k<5;++k) label(p,col[k],199,col[k+1]-col[k]-4,title[k],muted,&hc16);
    for(int j=0;j<proof.count;++j) {
        int y=254+j*63;
        auto &a=proof.row[j];
        auto &f=lookup(a.protocol)->field[a.metric];
        box(p,24,y-32,920,1,rule);
        snprintf(b,sizeof b,"%s  /  %u",f.title,a.address);
        label(p,col[0],y,172,b,ink);
        char value[48],limit[28];
        evidence_text(value,sizeof value,a.value);
        if(proof.reduction.displayed() && a.value==a.trip && proof.side(j))
            snprintf(value,sizeof value,"略%s %s",proof.side(j)<0?"低于":"高于",ReadingText(a.trip).s);
        evidence_text(limit,sizeof limit,a.trip);
        snprintf(b,sizeof b,"%s %s",a.op().symbol(),limit);
        label(p,col[1],y,180,b,ink,&hc16);
        label(p,col[2],f.unit[0]?y-10:y,176,value,ink,&hc16);
        if(f.unit[0]) label(p,col[2],y+12,176,f.unit,muted,&hc16);
        snprintf(b,sizeof b,"%lu 毫秒",(unsigned long)a.age_ms);
        label(p,col[3],proof.reduction.code?y+12:y,194,b,proof.reduction.code?muted:ink,proof.reduction.code?&hc16:&hc18);
        if(proof.reduction.code) {
            evidence_text(b,sizeof b,proof.last(j));
            label(p,col[3],y-10,194,b,ink,&hc16);
        }
        bool ok=(proof.met&(1u<<j))!=0;
        bool hit=a.op().accepts(proof.side(j));
        if(ok && proof.sustain) snprintf(b,sizeof b,"满足至少 %u 秒",proof.sustain);
        else if(!ok && hit) snprintf(b,sizeof b,"持续不足 %u 秒",proof.sustain);
        else strcpy(b,ok?"满足触发条件":"未满足阈值");
        label(p,col[4],y,170,b,ok?sky:muted,&hc16);
    }
    }
    box(p,24,437,920,1,rule);
    strcpy(b,"当时目标   ");
    for(int k=0;k<channels;++k) if(item.mask&(1u<<k)) {strcat(b,"  ");strcat(b,ports[k]);}
    if(item.load!=Load::unused) {strcat(b,"  ");strcat(b,loads[int(item.load)]);}
    label(p,24,483,553,b,ink);
    const char *level[]={"未知","闭合","断开"};
    snprintf(b,sizeof b,"DI1 %s     DI2 %s",level[item.levels[0]+1],level[item.levels[1]+1]);
    label(p,580,483,362,b,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
}
static void show_log(lv_obj_t *root) {
    const auto &frozen=panel_history->frozen;
    bool enabled=false;
    for(auto &r:live->config.rules) enabled|=r.enabled!=0;
    auto p=modal(root,968,536);
    if(log_selected>=0) {show_trigger(p,frozen.at(log_selected));return;}
    if(past_log && live->medium==Media::isolated)
        label(p,24,44,290,"往次模拟记录 · SD 卡已隔离",danger,&hc18);
    else if(past_log && live->past.state==AuditState::failed)
        label(p,24,44,290,"往次模拟记录 · 存储异常",danger,&hc18);
    else if(past_log) label(p,24,44,290,"模拟判断记录   /   往次开机",ink,&hc20);
    else {
        // The rows are frozen on entry. The live pause flag has its own
        // indicator, rebuilt on stop/resume along with the pause button.
        label(p,24,29,290,"模拟判断记录   /   本次开机",ink,&hc20);
        const char *state=live->pin_fault?"当前引脚故障锁定":live->config_fault?"当前配置未确认":
                          live->decision.stopped?"当前调度已暂停":!enabled?"当前无启用计划":
                          "调度运行中 · 满足条件可再触发";
        label(p,24,59,290,state,live->pin_fault || live->config_fault || live->decision.stopped?danger:sky,&hc16);
    }
    key(p,315,20,150,past_log?"查看本次":"查看往次",log_past,false,sky);
    if(past_log && live->past.unresolved && catalog_refresh && live->firmware.update.state==Install::idle)
        key(p,482,20,155,"查看协议库",book_open,false,sky);
    if(!past_log) key(p,482,20,121,"刷新",log_open,false,sky);
    if(!past_log && enabled && !live->decision.stopped) key(p,619,20,167,pause_caption,log_stop,false,danger);
    key(p,802,20,142,"关闭",log_close);
    if(past_log && !frozen.used && live->past.damaged && !live->past.unresolved &&
            live->storage && live->past.state==AuditState::ready) {
        char reason[100];
        snprintf(reason,sizeof reason,"%u 条往次判断记录损坏，无法显示",live->past.damaged);
        label(p,36,263,896,reason,danger,&hc20,LV_TEXT_ALIGN_CENTER);
        return;
    }
    if(past_log && !frozen.used && live->past.damaged && !live->past.unresolved &&
       live->storage && live->past.state==AuditState::failed) {
        char reason[96];
        snprintf(reason,sizeof reason,"往次 %u 条损坏，无法查看",live->past.damaged);
        label(p,36,246,896,reason,danger,&hc20,LV_TEXT_ALIGN_CENTER);
        label(p,36,295,896,"请检查存储卡",ink,&hc18,LV_TEXT_ALIGN_CENTER);
        return;
    }
    const int col[]={26,201,278,503,764,858};
    const char *titles[]={past_log?(live->zone.minutes?zone_name():"批次与时间 · UTC"):"开机后时间","计划","输出端子","当时判断结果","当时 DI1","当时 DI2"};
    for(int j=0;j<6;j++) label(p,col[j],103,143,titles[j],muted,&hc16);
    box(p,24,126,920,1,rule);
    auto &past=live->past;
    const bool pending=past.recoverable && catalog && past.models!=catalog->size();
    if(!frozen.used) {
        const char *empty=!past_log?"本次开机暂无判断记录":!live->storage?"SD 卡不可用":
            past.state==AuditState::failed?"往次记录无法读取":past.state==AuditState::loading?"正在读取":
            past.unresolved?"请载入原仪表协议库":"暂无往次判断记录";
        label(p,36,263,896,empty,muted,&hc20,LV_TEXT_ALIGN_CENTER);
    }
    if(past_log && (past.damaged || past.unresolved || past.state==AuditState::failed)) {
        char note[112]={};
        if(past.unresolved && pending)snprintf(note,sizeof note,"往次未更新 · %u 条待核对",past.unresolved);
        else if(past.unresolved) snprintf(note,sizeof note,past.recoverable?"全库 %u 条缺协议":"%u 条缺协议，补库后需重启",past.unresolved);
        if(past.damaged) snprintf(note+strlen(note),sizeof(note)-strlen(note),"%s%u 条损坏",note[0]?"  ·  ":"",past.damaged);
        if(past.state==AuditState::failed)strcat(note,note[0]?" · 请检查存储卡":"请检查存储卡");
        label(p,240,485,390,note,danger,&hc16);
    }
    if(!past_log && (past.lost || past.state==AuditState::failed || !live->storage)) {
        char b[90];
        if(past.lost) snprintf(b,sizeof(b),"%llu 条未确认写入",(unsigned long long)past.lost);
        else snprintf(b,sizeof(b),"仅保留在内存");
        label(p,275,485,350,b,danger,&hc16);
    }
    for(int j=0;j<6 && log_page*6+j<frozen.used;j++) {
        auto item=frozen.at(log_page*6+j);
        int y=154+j*50;
        if(missing_code[log_page*6+j]==255) {
            label(p,col[0],y,180,"记录损坏",danger,&hc16);
            label(p,col[2],y,470,"无法核对时间和读数",muted,&hc16);
            continue;
        }
        auto sec=item.ms/1000;
        char buf[88];
        snprintf(buf,sizeof(buf),"%02llu:%02u:%02u.%03u",(unsigned long long)(sec/3600),
             unsigned(sec/60%60),unsigned(sec%60),unsigned(item.ms%1000));
        if(!past_log) label(p,col[0],y,167,buf,ink,&hc16);
        else {
            if(item.utc) {
                time_t sec_utc=time_t((item.utc+live->zone.delta())/1000);struct tm dt{};
#ifdef _WIN32
                gmtime_s(&dt,&sec_utc);
#else
                gmtime_r(&sec_utc,&dt);
#endif
                strftime(buf,sizeof(buf),"%Y-%m-%d %H:%M:%S",&dt);
            } else snprintf(buf,sizeof(buf),"未校时");
            label(p,col[0],y-10,169,buf,ink,&hc16);
            snprintf(buf,sizeof(buf),"#%lu  +%llus",(unsigned long)item.batch,(unsigned long long)sec);
            label(p,col[0],y+11,171,buf,muted,&hc16);
        }
        snprintf(buf,sizeof(buf),"%02u",item.plan);
        label(p,col[1],y,82,buf,ink,&hc18);
        buf[0]=0;
        for(int k=0;k<channels;k++) if(item.mask&(1<<k)){
            if(buf[0]) strcat(buf," ");
            strcat(buf,ports[k]);
        }
        const int pos=log_page*6+j;
        if(missing_code[pos]) {
            label(p,col[2],y,219,buf,ink,&hc16);
            const auto stamp=model_stamp(Protocol(missing_code[pos]));
            const char *fmt=!stamp?"缺协议编号 %02u   ·   仪表地址 %u":
                past.required[missing_code[pos]]!=stamp?"协议 %02u 不符   ·   仪表地址 %u":
                !past.recoverable?"协议 %02u 待重启   ·   仪表地址 %u":
                live->medium==Media::isolated?"协议 %02u 待核对 · 地址 %u":"协议 %02u 读取中   ·   仪表地址 %u";
            snprintf(buf,sizeof buf,fmt,missing_code[pos],missing_address[pos]);
            label(p,col[3],y,260,buf,danger,&hc16);
            label(p,col[4],y,92,"--",muted,&hc16);
            label(p,col[5],y,92,"--",muted,&hc16);
            continue;
        }
        if(item.load!=Load::unused) {strcat(buf,"  ");strcat(buf,loads[int(item.load)]);}
        bool multi=item.blocked_by && (item.mask&(item.mask-1));
        label(p,col[2],multi?y-10:y,219,buf,ink,&hc16);
        if(multi) {
            char hints[144]{};
            const char *why[]={"DI1","DI2","常闭","缺配置"};
            for(int j=0;j<4;j++) if(item.blockers&(1<<j)) {
                if(hints[0]) strcat(hints,item.blockers==15?"  |  ":"   |   ");
                strcat(hints,why[j]);
                if(j<2) strcat(hints,(item.verify&(1u<<j))?"待核":item.levels[j]<0?"未稳":item.levels[j]?"断开":"闭合");
                strcat(hints," ");
                for(int k=0;k<channels;k++) if(item.cause(k)==(1u<<j)) {
                    strcat(hints," ");strcat(hints,ports[k]);
                }
            }
            label(p,col[2],y+11,474,hints,danger,&hc16);
        }
        auto d=item.result;
        auto reason=item.reconfigured?"配置变更中断":d==Decision::running?"触发 · 无读数记录":describe(d);
        if(item.pause==Pause::configuration && d==Decision::stopped) reason="配置保存待核对";
        else if(!item.reconfigured && d==Decision::stopped) reason=item.pause==Pause::configuration?"配置保存待核对":item.pause==Pause::pins?"输出引脚异常":item.pause==Pause::command?"动作核验异常":item.pause==Pause::gap?"调度中断":item.pause==Pause::unreadable?"停止状态未知":"当时手动停止全部";
        if(!item.reconfigured && d==Decision::interlock && item.blockers) {
            const char *di[]={"","DI1","DI2","DI1 + DI2"};
            auto bits=item.blockers&3;
            const char *level=bits==1 || bits==2?
                (item.verify?"待复核":item.levels[bits-1]<0?"未稳定":item.levels[bits-1]?"断开":"闭合"):"";
            snprintf(buf,sizeof(buf),"%s%s%s%s · 联锁阻止",di[bits],level,
                item.blockers&4?(bits?" / 常闭":"常闭"):"",item.blockers&8?"配置无效":"");
            reason=buf;
        }
        uint32_t c=item.reconfigured?danger:d==Decision::running?ink:d==Decision::complete?ink:
            d==Decision::cooldown?muted:danger;
        if(item.proof.count) {
            label(p,col[3],y,80,"已触发",ink,&hc16);
            auto hit=box(p,col[3]+85,y-24,137,48,panel,0,log_detail+j);
            auto action=box(hit,0,4,137,40,button,9);
            label(action,0,20,137,"查看读数",sky,&hc16,LV_TEXT_ALIGN_CENTER);
        }
        else label(p,col[3],multi?y-10:y,255,multi?"整组联锁阻止":reason,c,&hc16);
        for(int k=0;k<2;k++) label(p,col[4+k],y,92,item.levels[k]<0?"未知":item.levels[k]?"断开":"闭合",muted,&hc16);
    }
    if(frozen.used) {
        int rows=0;
        for(int i=0;i<frozen.used;i++)rows+=!missing_code[i];
        char b[64];
        if(!rows && pending)snprintf(b,sizeof b,"第 %d / %d 页",log_page+1,(frozen.used+5)/6);
        else if(!past_log || (!past.missing_slots && !pending))snprintf(b,sizeof b,"最近 %d 条     %d / %d",int(frozen.used),log_page+1,(frozen.used+5)/6);
        else snprintf(b,sizeof(b),rows<frozen.used?"%d 条有效     %d / %d":"最近 %d 条     %d / %d",rows,log_page+1,(frozen.used+5)/6);
        label(p,26,485,238,b,muted,&hc16);
        if(log_page) key(p,638,461,144,"较新记录",log_prev);
        if((log_page+1)*6<frozen.used) key(p,798,461,146,"较早记录",log_next);
    }
}
