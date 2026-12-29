enum {copy_scan=1040,copy_choice,copy_group=1045,copy_prev=1049,copy_next,copy_leave,
      copy_review,copy_cancel,copy_apply};
struct CopyUI {
    enum Screen {list,detail,confirm,writing} page=list;
    int group=0,offset=0;
    InstallationJob shown=InstallationJob::idle;
    const char *message=nullptr;
};
static CopyUI copies_ui;
static void enter_copies() {
    copies_ui={};
    if(installations && !installations->busy() && live->storage) installations->post(InstallationJob::scan);
}
static int profile_items(const Config &c,int group,int *list=nullptr) {
    int n=0;
    auto add=[&](int i){if(list) list[n]=i;++n;};
    if(group==0) {for(int i=0;i<slots;i++) if(lookup(c.sensors[i].protocol)) add(i);}
    if(group==1) {for(int i=0;i<channels;i++) if(c.bindings[i].load!=Load::unused) add(i);}
    if(group==2) {for(int i=0;i<actions;i++) if(c.commands[i].target) add(i);}
    if(group==3) {for(int i=0;i<plans;i++) if(c.rules[i].mask) add(i);}
    return n;
}
static void profile_summary(char *s,size_t n,const Config &c) {
    snprintf(s,n,"%d 台仪表    %d 路输出    %d 个动作    %d 项计划",profile_items(c,0),profile_items(c,1),profile_items(c,2),profile_items(c,3));
}
static constexpr Config initial_installation=defaults();
static const char *restore_block() {
    const auto &b=*installations;
    if(isolated() || !live->storage || live->config_fault || live->pin_fault) return "设备异常，无法恢复";
    if(live->probe.busy || live->save==SaveState::pending) return "设备忙，请稍后重试";
    if(b.index<0 || b.index>=installation_slots || b.slot[b.index]!=CopySlot::good) return "备份不可用";
    if(enabled_plan(live->config)) return "请先停用本机全部计划";
    if(same_config(b.item[b.index].paused(),live->config)) return "与本机配置一致";
    if(!same_config(live->config,initial_installation) && b.backup(live->config)<0) return "请先备份本机配置，关闭后在空位点「备份到这里」";
    return nullptr;
}
// Keep the restore candidate off the stack while rendering the next screen.
[[gnu::noinline]] static void refresh_copies() {
    if(st.tab!=5 || prefs_ui.pane!=5 || !installations) return;
    auto &u=copies_ui;
    auto &b=*installations;
    if(u.page==CopyUI::writing) {
        if(live->save==SaveState::pending) return;
        bool ok=live->save==SaveState::ok && same_config(live->config,b.item[b.index].paused());
        u.page=CopyUI::list;
        u.message=ok?"已恢复，所有计划停用。核对接线和采样后逐项启用":"恢复未确认，请核对本机配置";
        if(ok) {reset_selection();query_again();}
        st.dirty=true;return;
    }
    auto job=b.step();
    if(job==InstallationJob::idle && live->storage) {b.post(InstallationJob::scan);st.dirty=true;return;}
    if(job==u.shown) return;
    u.shown=job;st.dirty=true;
    if(job==InstallationJob::checked && u.page==CopyUI::confirm) {
        u.message=restore_block();
        if(!u.message && submit_bank && submit_bank(b.item[b.index].cfg,Submission::restore)) {
            u.page=CopyUI::writing;return;
        }
        u.page=CopyUI::list;
        if(!u.message) u.message="无法提交，请稍后重试";
    } else if(job==InstallationJob::changed) {
        u.page=CopyUI::list;u.message="文件已变化，已取消恢复";b.post(InstallationJob::scan);
    } else if(job==InstallationJob::full) u.message="存储不可写，未创建备份";
    else if(job==InstallationJob::saved) u.message="已备份并核对文件";
    else if(job==InstallationJob::failed) u.message="备份失败，请检查文件和剩余空间";
}
static void copy_event(int id) {
    if(!installations || installations->busy() || !live->storage) return;
    auto &b=*installations;auto &u=copies_ui;
    if(id==copy_scan) {enter_copies();return;}
    if(id>=copy_choice && id<copy_choice+installation_slots && u.page==CopyUI::list) {
        b.index=id-copy_choice;u.message=nullptr;
        if(b.slot[b.index]==CopySlot::good) {u.page=CopyUI::detail;u.group=u.offset=0;}
        else if(b.slot[b.index]==CopySlot::empty && live->medium==Media::writable &&
            !live->config_fault && !same_config(live->config,initial_installation)) {
            const auto &n=live->network;
            b.draft={live->config,live->zone,{},n.synced && !n.expired?n.utc_ms:0};
            snprintf(b.draft.code,sizeof(b.draft.code),"%.16s",live->identity.code);
            u.shown=InstallationJob::write;b.post(InstallationJob::write);
        }
        return;
    }
    if(id==copy_leave) {u.page=CopyUI::list;return;}
    if(id==copy_cancel) {u.page=CopyUI::detail;return;}
    if(id==copy_review && u.page==CopyUI::detail && !restore_block()) {u.page=CopyUI::confirm;return;}
    if(id==copy_apply && u.page==CopyUI::confirm) {
        if(auto why=restore_block()) {u.page=CopyUI::list;u.message=why;return;}
        b.other=b.backup(live->config);
        u.shown=InstallationJob::verify;b.post(InstallationJob::verify);return;
    }
    if(id>=copy_group && id<copy_group+4) {u.group=id-copy_group;u.offset=0;}
    int step=u.group==3?1:4;
    int count=profile_items(b.item[b.index].cfg,u.group);
    if(id==copy_next && u.offset+step<count) u.offset+=step;
    if(id==copy_prev && u.offset>=step) u.offset-=step;
}
static void backup_source(char *s,size_t n,const Installation &v) {
    char date[17]{};
    if(v.stamp) iso_time(date,v.stamp);
    snprintf(s,n,"%s    %s %s",v.code[0]?v.code:"无设备编号",v.stamp?date:"备份时未校时",v.stamp?zone_name():"");
}
static void profile_preview(lv_obj_t *root,const Installation &v) {
    auto &u=copies_ui;
    auto p=modal(root,944,554);
    const auto &c=v.cfg;char buf[200];
    snprintf(buf,sizeof(buf),"HC7CFG%d.BAK    /    %lu bps",installations->index+1,(unsigned long)c.baud);
    label(p,24,22,725,buf,ink,&hc20);
    backup_source(buf,sizeof(buf),v);label(p,24,53,725,buf,muted,&hc16);
    key(p,787,14,133,"关闭",copy_leave);
    const char *titles[]={"仪表与采样","执行器","动作","自动计划"};
    for(int i=0;i<4;i++) {
        snprintf(buf,sizeof(buf),"%s  %d",titles[i],profile_items(c,i));
        key(p,24+226*i,79,216,buf,copy_group+i,u.group==i);
    }
    int list[8]{},n=profile_items(c,u.group,list);
    int step=u.group==3?1:4;
    if(!n) label(p,24,282,890,"无配置",muted,&hc20,LV_TEXT_ALIGN_CENTER);
    if(u.group==1 && (c.tank[0]!=LowLevel::unused || c.tank[1]!=LowLevel::unused)) {
        const char *level[]={"未启用","断开报警","闭合报警"};
        snprintf(buf,sizeof(buf),"开关量    DI1 %s      DI2 %s",level[int(c.tank[0])],level[int(c.tank[1])]);
        label(p,28,421,885,buf,sky,&hc16);
    }
    for(int j=0;j<step && u.offset+j<n;j++) {
        int i=list[u.offset+j],y=169+j*70;
        if(j) box(p,24,y-36,892,1,rule);
        if(u.group==0) {
            auto &s=c.sensors[i];auto m=lookup(s.protocol);
            snprintf(buf,sizeof(buf),"%s   ·   地址 %u",m->name,s.address);label(p,28,y,249,buf);
            snprintf(buf,sizeof(buf),"采样 %u 秒     入库 %u 秒",s.period_s,s.persist_s);label(p,275,y,298,buf,muted,&hc16);
            buf[0]=0;
            for(int k=0;k<m->count;k++) if(s.selected&(1u<<k)) {
                if(buf[0]) strcat(buf,"  ");
                strcat(buf,m->field[k].title);
            }
            label(p,578,y,340,buf,sky,&hc16);
        } else if(u.group==1) {
            auto &a=c.bindings[i];
            label(p,28,y,70,ports[i],sky);
            snprintf(buf,sizeof buf,"%s%s%s",a.name,a.name[0]?" · ":"",loads[int(a.load)]);
            label(p,104,y,193,buf,ink,&hc16);
            label(p,301,y,168,contacts[int(a.contact)]);
            snprintf(buf,sizeof(buf),"%s%s",a.guard==Guard::none?"":"阻止条件    ",guards[int(a.guard)]);
            label(p,484,y,423,buf,muted);
        } else if(u.group==2) {
            auto &a=c.commands[i];
            snprintf(buf,sizeof(buf),"动作 %02d",i+1);label(p,28,y,165,buf);
            snprintf(buf,sizeof(buf),"%s    %s",ports[a.target-1],equipment(c.bindings[a.target-1]));label(p,218,y,263,buf,sky,&hc20);
            snprintf(buf,sizeof(buf),"%u 秒",a.seconds);label(p,502,y,178,buf);
            if(a.patterned()) {snprintf(buf,sizeof buf,"开 %u / 停 %u 秒",a.on_s,a.off_s);label(p,701,y,216,buf,sky,&hc16);}
            if(a.target>4) {snprintf(buf,sizeof(buf),"占空比 %u%%",a.duty);label(p,701,y,216,buf);}
        } else {
            const auto &r=c.rules[i];
            snprintf(buf,sizeof(buf),"计划 %02d    触发方式 · %s     /     冷却 %u 秒",i+1,r.once_day?"仅一次":triggers[int(r.trigger)],r.cooldown_s);
            if(r.sustain_s) snprintf(buf,sizeof(buf),"计划 %02d   %s   持续 %u 秒   冷却 %u 秒",i+1,triggers[int(r.trigger)],r.sustain_s,r.cooldown_s);
            if(r.hourly) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"   每小时最多 %u 次",r.hourly);
            label(p,28,167,593,buf);
            snprintf(buf,sizeof buf,"%s   %s",r.name,r.enabled?"备份时已启用":"备份时已停用");
            label(p,638,167,277,buf,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
            if(r.trigger==Trigger::interval) {
                snprintf(buf,sizeof(buf),"等待间隔   %s",RestText(r.interval_s).s);label(p,28,231,825,buf,sky);
            }
            if(r.trigger==Trigger::daily) {
                auto m=local_minute(r.minute);
                snprintf(buf,sizeof(buf),"%s   %02u:%02u %s",WeekText(r,live->zone).s,m/60,m%60,zone_name());label(p,28,231,825,buf,sky);
            }
            if(r.bordered()) {
                snprintf(buf,sizeof buf,"开始前等 %u 秒    结束后等 %u 秒    整组 %u 秒",r.lead_s,r.tail_s,Schedule(c,r).total);
                label(p,28,196,594,buf,muted,&hc16);
            }
            if(r.reduction.code) label(p,640,196,275,r.reduction.title(),sky,&hc16,LV_TEXT_ALIGN_RIGHT);
            for(int k=0;k<r.count;k++) {
                auto &a=r.when[k];const auto &f=lookup(a.protocol)->field[a.metric];
                snprintf(buf,sizeof(buf),"%s  地址 %u",f.title,a.address);label(p,28,223+48*k,247,buf);
                snprintf(buf,sizeof(buf),"触发 %s %s %s",a.op().symbol(),ReadingText(a.trip).s,f.unit);label(p,282,223+48*k,303,buf,sky,&hc16);
                snprintf(buf,sizeof(buf),"复位 %s %s %s",a.op().low()?"≥":"≤",ReadingText(a.recover).s,f.unit);label(p,590,223+48*k,326,buf,muted,&hc16);
            }
            int y=240+48*(r.count?r.count:1);
            box(p,28,y-27,884,1,rule);
            summary(buf,sizeof(buf),c,r);
            if(r.varied()) {
                const Order order(r);
                for(int n=1;n<order.count;n++)
                    snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"%s%u",n==1?"    依次等待（秒）  ":" / ",r.before(n));
            } else if(r.sequence) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"    步间等待 %u 秒",r.pause_s);
            label(p,28,y+7,885,buf);
            if(r.hours.days) label(p,28,y+36,885,HoursText(r.hours,live->zone).s,sky,&hc16);
        }
    }
    box(p,24,438,892,1,rule);
    if(n>step) {
        key(p,24,473,88,"上一页",u.offset?copy_prev:0,false,u.offset?ink:muted);
        snprintf(buf,sizeof(buf),"%d / %d",1+u.offset/step,(n+step-1)/step);
        label(p,112,497,88,buf,muted,&hc16,LV_TEXT_ALIGN_CENTER);
        key(p,200,473,88,"下一页",u.offset+step<n?copy_next:0,false,u.offset+step<n?ink:muted);
    }
    auto cause=restore_block();
    label(p,310,497,cause?605:412,cause?cause:"恢复后所有计划停用",cause?ink:sky,&hc16);
    if(!cause) key(p,741,473,179,"恢复配置",copy_review,true);
}
static void show_copies(lv_obj_t *root) {
    auto &u=copies_ui;
    if(!installations || !live->storage) {
        label(root,241,171,719,live->medium==Media::isolated?"SD 卡已隔离，备份与恢复暂停。请联系维护人员":"SD 卡不可用",danger);
        if(u.message) label(root,241,224,721,u.message,ink,&hc18);
        return;
    }
    auto &b=*installations;
    if(b.busy() || u.page==CopyUI::writing) {
        label(root,242,206,721,u.page==CopyUI::writing?"正在保存本机配置":b.step()==InstallationJob::write?"正在备份":"正在读取备份",sky);return;
    }
    char buf[192];
    key(root,847,62,147,"重新读取",copy_scan,false,sky);
    profile_summary(buf,sizeof(buf),live->config);
    label(root,242,144,161,"本机当前配置",sky,&hc18);label(root,408,144,584,buf,ink,&hc18);
    label(root,242,193,730,live->simulated?"电脑备份文件":"SD 卡备份文件",muted,&hc16);
    for(int i=0;i<installation_slots;i++) {
        int y=247+80*i;
        box(root,240,y-41,753,1,rule);
        snprintf(buf,sizeof(buf),"HC7CFG%d.BAK",i+1);label(root,242,y,152,buf);
        if(b.slot[i]==CopySlot::good) {
            auto &v=b.item[i];
            label(root,408,y-14,373,v.code[0]?v.code:"无设备编号",ink,&hc16);
            if(v.stamp) {char date[17];iso_time(date,v.stamp);
                snprintf(buf,sizeof(buf),"%s  %s",date,zone_name());}
            else strcpy(buf,"备份时未校时");
            label(root,408,y+14,386,buf,muted,&hc16);
            key(root,834,y-24,160,"查看内容",copy_choice+i,false,sky);
        } else if(b.slot[i]==CopySlot::empty) {
            label(root,408,y,337,"空位",muted);
            if(!live->config_fault && !same_config(live->config,initial_installation) && live->medium==Media::writable)
                key(root,834,y-24,160,"备份到这里",copy_choice+i);
        } else label(root,408,y,404,b.slot[i]==CopySlot::damaged?"文件损坏或版本不兼容":"读取失败",danger);
    }
    if(u.message) label(root,242,491,752,u.message,
        (!strncmp(u.message,"已",3))?sky:danger,&hc18);
    else if(live->config_fault || live->medium!=Media::writable)
        label(root,242,491,752,live->config_fault?"本机配置异常":"存储不可写",danger);
    if(u.page==CopyUI::detail) profile_preview(root,b.item[b.index]);
    if(u.page==CopyUI::confirm) {
        auto p=modal(root,704,353);
        snprintf(buf,sizeof(buf),"恢复 HC7CFG%d.BAK？",b.index+1);label(p,24,37,633,buf,ink,&hc20);
        backup_source(buf,sizeof(buf),b.item[b.index]);label(p,24,76,648,buf,muted,&hc16);
        profile_summary(buf,sizeof(buf),b.item[b.index].cfg);label(p,24,116,648,buf);
        label(p,24,163,645,"覆盖仪表与采样、输出与联锁、动作和计划。",danger);
        label(p,24,198,645,"恢复后所有计划停用，请核对现场接线。",danger);
        label(p,24,237,645,"保留设备名称、网络、现场时差和历史记录。",muted,&hc16);
        key(p,24,275,219,"确认恢复",copy_apply,true);
        key(p,491,275,185,"取消",copy_cancel);
    }
}
