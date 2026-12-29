enum {tank_open=1100,tank_close,tank_cancel,tank_save,tank_back,tank_change=1110,tank_review=1120,
      tank_ack=1122,tank_toggle=1124};
static TankConfirm tank_confirm;
struct TankPage {
    bool open=false,writing=false,from_trial=false,from_resume=false,unconfirmed=false;
    int review=-1;
    uint32_t revision=0;
    LowLevel draft[2]{};
    char names[2][19]{};
    TankState seen[2]{};
    int last[2]={-2,-2};
    char conflict[175]{};
    const char *message=nullptr;
    bool good=false;
    bool changed() const {return memcmp(names,live->config.input_name,sizeof names) || draft[0]!=live->config.tank[0] || draft[1]!=live->config.tank[1];}
    void fetch() {memcpy(names,live->config.input_name,sizeof names);for(int i=0;i<2;i++) draft[i]=live->config.tank[i];}
    void note(const char *msg,bool success=false) {message=msg;good=success;}
    void update() {
        if(!open) return;
        if(writing && live->save!=SaveState::pending) {
            writing=false;st.dirty=true;
            bool ok=live->save==SaveState::ok && !changed();
            if(ok && live->interrupted) {
                char ids[40];
                snprintf(conflict,sizeof conflict,"输入设置已保存 · 已中断计划 %s 的本轮动作",numbers(ids,live->interrupted));
                note(conflict,true);
            } else if(!ok && live->config_fault) {
                unconfirmed=true;
                note(nullptr);
            } else if(!ok && live->save==SaveState::failed && live->release_failed) {
                note(live->interrupted?"未保存，已中断本轮动作，调度暂停":"未保存，调度暂停，请检查存储");
            } else if(!ok && live->save==SaveState::failed && live->running_at_save) {
                char ids[40];
                snprintf(conflict,sizeof conflict,"原配置未变 · 写入失败时计划 %s 仍在运行 · 请检查存储",numbers(ids,live->running_at_save));
                note(conflict);
            } else note(ok?"输入设置已保存":live->save==SaveState::failed?
                        "保存失败，原配置未变，请检查存储":"保存未确认，请检查配置",ok);
        }
        for(int i=0;i<2;i++) {
            const auto &t=live->tanks[i];
            auto current=t.state(live->now);
            if(seen[i]!=current || last[i]!=live->levels[i]) {
                if(current==TankState::alarm && good && last[i]!=live->levels[i]) note(nullptr);
                st.dirty=true;
            }
            seen[i]=current;last[i]=live->levels[i];
            if(review==i && (t.revision!=revision || current!=TankState::verify)) {
                review=-1;st.dirty=true;note("信号变化，请重新核对");
            }
        }
    }
    void event(int id,bool confirmed_impact=false) {
        if(writing) return;
        if(live->config_fault) {
            if(id==tank_open) {
                if(!unconfirmed) {*this={};fetch();}
                open=true;
            } else if(id==tank_close) open=false;
            return;
        }
        note(nullptr);
        if(id==tank_open) {*this={};open=true;fetch();return;}
        if(!open) return;
        if(id==tank_close) {open=false;return;}
        if(id==tank_cancel) {fetch();return;}
        if(id==tank_back) {review=-1;return;}
        if(id>=tank_toggle && id<tank_toggle+2 && simulate_contact && live->simulated) {
            simulate_contact(id-tank_toggle);return;
        }
        if(id>=tank_change && id<tank_change+6) {
            draft[(id-tank_change)/3]=LowLevel((id-tank_change)%3);return;
        }
        if(id==tank_save && changed()) {
            auto c=live->config;
            memcpy(c.input_name,names,sizeof names);
            for(int i=0;i<2;i++) if(c.tank[i]!=draft[i]) {
                for(auto &r:c.rules) if(r.enabled && required_contact(c,r,i)) {
                    note(i?"请先停用关联 DI2 的计划":"请先停用关联 DI1 的计划");return;
                }
                for(int k=0;k<channels && draft[i]!=LowLevel::unused;k++) {
                    auto g=c.bindings[k].guard;
                    if(guarded_tank(g)!=i || stops_open(g)==(draft[i]==LowLevel::open)) continue;
                    snprintf(conflict,sizeof(conflict),"DI%d 与 %s 冲突，请选%s或核对联锁",i+1,ports[k],stops_open(g)?"断开报警":"闭合报警");
                    note(conflict);return;
                }
                c.tank[i]=draft[i];
            }
            auto err=validate(c);
            if(err!=Error::ok) {note(describe(err));return;}
            if(edit_impact.review(id,confirmed_impact,edit_effect(live->config,c)==EditEffect::restart)) return;
            writing=submit_bank && submit_config(c);
            if(!writing) note("无法保存，请检查本机状态");
            return;
        }
        if(changed()) return;
        if(id>=tank_review && id<tank_review+2) {
            int i=id-tank_review;
            if(live->tanks[i].state(live->now)!=TankState::verify) return;
            review=i;revision=live->tanks[i].revision;return;
        }
        if(id==tank_ack && review>=0) {
            bool ok=tank_confirm && tank_confirm(review,revision);
            note(ok?(review?"DI2 已复核，本次不启动设备":"DI1 已复核，本次不启动设备"):"未能复核，请核对信号和主机状态",ok);review=-1;
        }
    }
    void show(lv_obj_t *root) {
        if(!open) return;
        if(live->config_fault) {
            auto p=modal(root,848,402);
            auto caption=[](LowLevel level) {
                return level==LowLevel::unused?"未启用":level==LowLevel::open?"断开报警":"闭合报警";
            };
            label(p,24,37,595,unconfirmed?"开关量输入   /   保存未确认":"开关量输入   /   只读副本",ink,&hc20);
            key(p,696,14,128,"关闭",tank_close);
            label(p,24,98,100,"输入",muted,&hc16);
            label(p,128,98,324,"原配置",muted,&hc16);
            if(unconfirmed) label(p,472,98,342,"拟保存",muted,&hc16);
            for(int i=0;i<2;i++) {
                const int y=148+i*60;
                char b[96];
                box(p,24,y-29,800,1,rule);
                label(p,24,y,94,i?"DI2":"DI1",ink,&hc18);
                const auto &config=live->config;
                snprintf(b,sizeof b,"%s    %s",caption(config.tank[i]),config.input_name[i]);
                label(p,128,y,330,b,ink,&hc18);
                if(unconfirmed) {
                    const bool same=draft[i]==config.tank[i] && !strcmp(names[i],config.input_name[i]);
                    snprintf(b,sizeof b,"%s    %s",caption(draft[i]),names[i]);
                    label(p,472,y,350,same?"未修改":b,same?muted:ink,&hc18);
                }
            }
            box(p,24,240,800,1,rule);
            char detail[128],ids[40];
            if(live->interrupted) snprintf(detail,sizeof detail,"调度已停 · 已中断计划 %s 的本轮动作",numbers(ids,live->interrupted));
            else strcpy(detail,live->recoverable?"旧配置，计划已停用":"配置未确认，调度已停");
            label(p,24,286,800,detail,danger,&hc18);
            label(p,24,341,800,live->recoverable?"请先到自动计划核对旧副本":live->stable_stop()?"重启后仍暂停调度，请核对输入与关联计划":"重启可能自动运行，请在重启后核对输入与关联计划",ink,&hc18);
            return;
        }
        if(review>=0) {
            auto p=modal(root,620,296);
            label(p,24,39,550,review?"复核 DI2":"复核 DI1",ink,&hc20);
            if(live->simulated) label(p,473,39,118,"模拟",sky);
            label(p,24,91,564,live->levels[review]?"当前断开 · 报警时闭合":"当前闭合 · 报警时断开",sky);
            linked_ports(p,review,24,131,565,true);
            label(p,24,177,572,from_resume?"复核接点后仍暂停，恢复调度需另行确认。":from_trial?"复核后不会启动。点“确认复核”后再点“核对试动”。":
                live->simulated?"复核模拟触点后等待新触发，本次不启动。":"请核对输入和接线。复核后等待新触发，本次不启动。",ink,&hc18);
            key(p,432,224,164,"确认复核",tank_ack,true);
            key(p,270,224,144,"取消复核",tank_back);
            return;
        }
        auto p=modal(root,946,498);
        label(p,24,38,555,live->simulated?"开关量输入  /  模拟":"开关量输入",ink,&hc20);
        if(!changed() && !writing) key(p,798,14,124,"关闭",tank_close);
        const char *choice[]={"未启用","断开报警","闭合报警"};
        label(p,24,96,145,"端子与名称",muted,&hc16);
        label(p,227,96,342,"报警条件",muted,&hc16);
        label(p,636,96,202,"报警状态",muted,&hc16);
        for(int i=0;i<2;i++) {
            int y=158+124*i;
            box(p,24,y-46,898,1,rule);
            char name[48];
            snprintf(name,sizeof name,"DI%d   %s",i+1,*names[i]?names[i]:"未命名");
            auto entry=box(p,22,y-36,183,48,button,10,writing?0:1126+i);
            label(entry,10,24,148,name,ink,&hc16);
            label(entry,154,24,26,LV_SYMBOL_EDIT,sky,&lv_font_montserrat_16);
            label(p,24,y+31,168,live->levels[i]<0?"未稳定":live->levels[i]?"触点断开":"触点闭合",muted,&hc16);
            for(int j=0;j<3;j++) key(p,219+123*j,y-26,115,choice[j],tank_change+i*3+j,int(draft[i])==j);
            linked_ports(p,i,220,y+51,396,true);
            auto state=live->tanks[i].state(live->now);
            bool waiting=state==TankState::verify;
            bool editing=live->config.tank[i]!=draft[i];
            if(editing) label(p,636,y+39,137,"待保存",muted,&hc16);
            label(p,636,y-3,144,tank_text(state),
                state==TankState::alarm || state==TankState::unstable?danger:
                state==TankState::unused?muted:sky,&hc18);
            if(waiting && !changed() && !writing) key(p,790,y-35,132,live->simulated?"模拟复核":"现场复核",tank_review+i,false,sky);
            if(live->simulated && simulate_contact && !changed() && !writing)
                key(p,790,y+21,132,"模拟切换",tank_toggle+i,false,sky);
        }
        box(p,24,364,898,1,rule);
        bool low=seen[0]==TankState::alarm || seen[1]==TankState::alarm;
        const char *which=seen[0]==TankState::alarm?(seen[1]==TankState::alarm?"DI1 和 DI2":"DI1"):"DI2";
        char alarm[146];
        snprintf(alarm,sizeof(alarm),live->simulated?"%s 报警，请核对模拟触点和报警条件":"%s 报警，请核对输入和接线",which);
        label(p,24,395,891,low?alarm:
            "启用、重启或解除报警后，触点正常 2 秒再复核",low?danger:muted,&hc16);
        if(writing) label(p,24,452,500,"正在保存",sky);
        else {
            if(message) label(p,24,452,552,message,good?sky:danger,&hc16);
            if(changed()) {
                key(p,610,428,145,"放弃修改",tank_cancel);
                key(p,767,428,155,message && live->save==SaveState::failed?"重试保存":"保存设置",tank_save,true);
            }
        }
    }
};
static TankPage tank_ui;

static void input_preview(lv_obj_t *p) {
    const auto &old=live->config;
    auto meaning=[](LowLevel mode) {
        return mode==LowLevel::unused?"未启用":mode==LowLevel::open?"断开报警":"闭合报警";
    };
    int row=0;
    for(int i=0;i<2;i++) {
        if(old.tank[i]==tank_ui.draft[i] && !strcmp(old.input_name[i],tank_ui.names[i])) continue;
        char line[144];
        snprintf(line,sizeof line,"DI%d    %s %s   →   %s %s",i+1,
                 meaning(old.tank[i]),old.input_name[i],meaning(tank_ui.draft[i]),tank_ui.names[i]);
        label(p,24,86+row++*32,612,line,ink,&hc16);
    }
}
