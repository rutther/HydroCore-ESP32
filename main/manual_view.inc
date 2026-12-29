enum {manual_open=2300,manual_back,manual_preview,manual_start,manual_end,manual_reset,manual_minus,manual_plus,
      manual_less,manual_more,manual_toggle,manual_verify,manual_edit,manual_cancel,manual_apply,manual_clear,manual_erase,
      manual_slot=2320,manual_time=2330,manual_digit=2340,
      manual_log=2350,manual_log_exit,manual_newer,manual_older};
#include "recipe_view.inc"
struct OutputTrial {
    RecipeView recipes{};
    bool open=false,stop_requested=false;
    int page=-1;
    void advance() {
        run.tick(*live);
        if(stop_requested) {run.stop();stop_requested=false;}
        panel_history->trials.finish(run);
    }
    void receipts(lv_obj_t *p) const {
        const auto &trials=panel_history->trials;
        char s[100];
        label(p,24,42,190,"模拟试动记录",ink,&hc20);
        label(p,202,42,430,"本次开机  ·  仅保留最近 16 次",muted,&hc16);
        key(p,660,18,170,"返回",manual_log_exit);
        box(p,24,76,806,1,rule);
        if(!trials.used) {
            label(p,24,222,806,"还没有模拟试动记录",ink,&hc20,LV_TEXT_ALIGN_CENTER);
            return;
        }
        label(p,24,102,158,"试动开始（开机后）",muted,&hc16);
        label(p,193,102,200,"试动对象",muted,&hc16);
        label(p,407,102,170,"运行 / 设定",muted,&hc16);
        label(p,589,102,240,"结果",muted,&hc16);
        for(int j=0;j<4 && page*4+j<trials.used;j++) {
            int n=page*4+j;
            const auto &r=trials.at(n);
            int y=142+j*67;
            box(p,24,y-21,806,1,rule);
            long long sec=r.began/1000;
            snprintf(s,sizeof s,"%02lld:%02lld:%02lld",sec/3600,sec/60%60,sec%60);
            label(p,24,y,156,s,ink,&hc18);
            snprintf(s,sizeof s,"第 %u 次",unsigned(trials.total)-unsigned(n));
            label(p,24,y+27,156,s,muted,&hc16);
            if(r.plan) snprintf(s,sizeof s,"计划 %02u  ·  %u 步",r.plan,r.steps);
            else snprintf(s,sizeof s,"%s  %s",ports[r.channel],equipment(r.binding));
            label(p,193,y,211,s,ink,&hc18);
            if(r.plan) snprintf(s,sizeof s,"%s",r.title[0]?r.title:"计划整组试动");
            else if(r.action && r.channel>=4) snprintf(s,sizeof s,"动作 %02u  ·  %u%%",r.action,r.duty);
            else if(r.action) snprintf(s,sizeof s,"动作 %02u",r.action);
            else if(r.channel<4) snprintf(s,sizeof s,"GPIO %d",board::relay_n[r.channel]);
            else snprintf(s,sizeof s,"占空比 %u%%",r.duty);
            label(p,193,y+27,207,s,muted,&hc16);
            if(r.ambiguous) snprintf(s,sizeof s,"最多 %u 秒",r.seconds);
            else if(r.ms<1000) snprintf(s,sizeof s,"不足1秒 / %u秒",r.seconds);
            else snprintf(s,sizeof s,"%u / %u 秒",r.ms/1000,r.seconds);
            label(p,407,y,174,s,ink,&hc18);
            int di=guarded_tank(r.binding.guard);
            if(r.plan && r.step) snprintf(s,sizeof s,"第 %u 步 · 动作 %02u",r.step,r.action);
            else if(r.plan && (r.result==ManualPulse::cut || r.result==ManualPulse::stopped)) strcpy(s,"未定位到单步");
            else if(r.plan) snprintf(s,sizeof s,"%s",r.steps>1?"整组模拟":"单步模拟");
            else if(di<0) strcpy(s,"未设输入联锁");
            else snprintf(s,sizeof s,"%s时阻止",guards[int(r.binding.guard)]);
            label(p,407,y+27,174,s,muted,&hc16);
            bool cut=r.result==ManualPulse::cut;
            bool blocked=r.cause && !strcmp(r.cause,"输入联锁阻止");
            const char *state=r.ambiguous?"到时与异常先后不明":cut?(blocked?"联锁中止":"中止"):r.result==ManualPulse::elapsed?"到时停止":"手动停止";
            if(r.plan && cut && r.channel>=0 && !r.ambiguous)
                snprintf(s,sizeof s,"%s  %s",ports[r.channel],state);
            else snprintf(s,sizeof s,"%s",state);
            label(p,589,y,241,s,cut?danger:ink,&hc18);
            if(r.plan && r.ambiguous && r.channel>=0 && di>=0 && blocked)
                snprintf(s,sizeof s,"%s  ·  DI%d %s",ports[r.channel],di+1,r.final_input<0?"未知":r.final_input?"断开":"闭合");
            else if(r.plan && r.ambiguous && r.channel>=0)
                snprintf(s,sizeof s,"%s  %s",ports[r.channel],r.cause?r.cause:"");
            else if(di>=0 && r.cause && !strcmp(r.cause,"输入曾不稳定"))
                snprintf(s,sizeof s,"DI%d 曾不稳定",di+1);
            else if(di>=0 && (!r.cause || blocked || !strcmp(r.cause,"输入已变化")))
                snprintf(s,sizeof s,"DI%d %s%s",di+1,r.final_input<0?"未知":r.final_input?"断开":"闭合",cut && !blocked?" · 输入变化":"");
            else snprintf(s,sizeof s,"%s",r.cause?r.cause:"");
            label(p,589,y+27,241,s,cut?ink:muted,&hc16);
        }
        if(trials.used>4) {
            box(p,24,389,806,1,rule);
            snprintf(s,sizeof s,"第 %d / %d 页",page+1,(trials.used+3)/4);
            label(p,24,431,190,s,muted,&hc18);
            bool more=page*4+4<trials.used;
            key(p,491,407,164,"较新",page?manual_newer:0,false,page?ink:0x777777);
            key(p,666,407,164,"较早",more?manual_older:0,false,more?ink:0x777777);
        }
    }
    unsigned protection=0;
    lv_obj_t *wait_label=nullptr,*remaining_label=nullptr,*elapsed_label=nullptr,*progress=nullptr;
    void reset_labels() {recipes.widgets={};wait_label=remaining_label=elapsed_label=progress=nullptr;}
    unsigned progress_width() const {return unsigned(806LL*run.duration_ms()/(1000LL*run.seconds));}
    void show_running() const {
        if(!remaining_label || !elapsed_label || !progress) return;
        char s[72];
        snprintf(s,sizeof s,"模拟运行中    ·    剩余 %u 秒",run.left());
        text(remaining_label,s,sky);
        snprintf(s,sizeof s,"本次运行 %u 秒",run.duration());
        text(elapsed_label,s,muted);
        lv_obj_set_width(progress,int(progress_width()));
    }
    void show_wait() const {
        if(!wait_label) return;
        char s[48];
        snprintf(s,sizeof s,"%02u:%02u:%02u 后可核对",protection/3600,protection/60%60,protection%60);
        text(wait_label,s,ink);
    }
    static void adjust(lv_obj_t *p,int x,int y,int id,bool plus,bool enabled) {
        auto b=box(p,x,y,60,48,enabled?button:panel,11,enabled?id:0);
        label(b,0,24,60,plus?LV_SYMBOL_PLUS:LV_SYMBOL_MINUS,enabled?ink:0x777777,&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
    }
    bool verifying=false;
    int verify_input=-1;
    int64_t next_toggle=0;
    int waiting_input() const {
        int di=run.input(*live);
        return run.state==ManualPulse::setup && !ManualPulse::global_block(*live,false) && di>=0 &&
            live->tanks[di].state(live->now)==TankState::verify ? di : -1;
    }
    ManualPulse run{};
    static constexpr unsigned times[]={1,5,10,30,60,300};
    const char *blocked=nullptr;
    int last_input=-2;
    bool editing=false;
    unsigned entry=0,count=0;
    bool acceptable() const {return entry>=1 && entry<=3600 && count<=4;}
    void number_event(int id) {
        if(id==manual_cancel) editing=false;
        if(id==manual_apply && acceptable()) {run.seconds=entry;editing=false;}
        if(id==manual_clear) entry=count=0;
        if(id==manual_erase && count) {entry/=10;--count;}
        if(id>=manual_digit && id<manual_digit+10 && count<5) {
            if(!entry) count=0;
            ++count;entry=entry*10+(id-manual_digit);
        }
    }
    void number_pad(lv_obj_t *root) {
        auto p=modal(root,440,480);
        char s[56];
        snprintf(s,sizeof s,"%s  /  试动时长",run.channel<0?"模拟":ports[run.channel]);
        label(p,20,34,255,s,ink,&hc20);
        snprintf(s,sizeof s,"原值 %u 秒",run.seconds);
        label(p,275,34,145,s,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        bool invalid=count && !acceptable();
        label(p,20,97,222,invalid?"请输入 1 至 3600 秒":"1 至 3600 秒",invalid?danger:muted,&hc16);
        snprintf(s,sizeof s,"%u 秒",entry);
        label(p,239,97,181,count?s:"— 秒",invalid?danger:sky,&hc20,LV_TEXT_ALIGN_RIGHT);
        box(p,20,125,400,2,invalid?danger:sky);
        for(int j=0;j<9;j++) {
            snprintf(s,sizeof s,"%d",j+1);
            key(p,20+136*(j%3),146+60*(j/3),128,s,manual_digit+1+j,false,ink,&hc20);
        }
        key(p,20,326,128,"清空",manual_clear,false,muted);
        key(p,156,326,128,"0",manual_digit,false,ink,&hc20);
        key(p,292,326,128,LV_SYMBOL_BACKSPACE,manual_erase,false,ink,&lv_font_montserrat_16);
        key(p,20,408,192,"取消",manual_cancel);
        if(acceptable()) key(p,228,408,192,"设定时长",manual_apply,true);
        else {
            auto disabled=box(p,228,408,192,48,panel,11);
            label(disabled,0,24,192,"设定时长",0x969696,&hc18,LV_TEXT_ALIGN_CENTER);
        }
    }
    void event(int id) {
        if(id==manual_open) {
            *this={};open=true;
            for(int i=0;i<channels;i++) if(live->config.bindings[i].load!=Load::unused) {run.channel=i;run.duty=i<4?100:50;break;}
            return;
        }
        if(!open) return;
        // Latch on press. Settle on the next controller snapshot, before
        // rendering or accepting any further operation on this trial.
        if(id==manual_end) {stop_requested=true;return;}
        if(stop_requested) return;
        if(recipes.open || id==recipe_open) {
            if(id==recipe_open && (run.state!=ManualPulse::setup || page>=0 || editing)) return;
            recipes.event(id);return;
        }
        advance();
        if(page>=0) {
            if(id==manual_log_exit) page=-1;
            if(id==manual_newer && page>0) --page;
            if(id==manual_older && page*4+4<panel_history->trials.used) ++page;
            return;
        }
        if(id==manual_log && run.state!=ManualPulse::review && run.state!=ManualPulse::running && !editing) {page=0;return;}
        if(editing) {number_event(id);return;}
        if(id==manual_edit && run.state==ManualPulse::setup) {editing=true;entry=count=0;return;}
        if(id==manual_verify) {
            int di=waiting_input();
            if(di<0 || di!=verify_input || tank_ui.open) return;
            tank_ui.event(tank_open);
            tank_ui.event(tank_review+di);
            if(tank_ui.review==di) {
                tank_ui.from_trial=true;
                verifying=true;
                open=false;
            } else tank_ui.event(tank_close);
            return;
        }
        if(id==manual_toggle && (run.state==ManualPulse::setup || run.state==ManualPulse::running) && simulate_contact && live->simulated && run.input(*live)>=0) {
            // Reject only double taps on the setup simulator. Never mask a
            // running fault injection, actual input change, or stop command.
            if(run.state==ManualPulse::setup) {
                if(live->now<next_toggle) return;
                next_toggle=live->now+450;
            }
            simulate_contact(run.input(*live));return;
        }
        if(run.state==ManualPulse::running) return;
        if(id==manual_back) {open=false;return;}
        if(id==manual_reset) {run.state=ManualPulse::setup;return;}
        if(id==manual_start) {if(run.begin(*live)) panel_history->trials.started(run);return;}
        if(run.state!=ManualPulse::setup) return;
        if(id>=manual_slot && id<manual_slot+channels) {
            run.channel=id-manual_slot;run.duty=run.channel<4?100:50;
        }
        if(id>=manual_time && id<manual_time+6) run.seconds=times[id-manual_time];
        if(id==manual_minus && run.seconds>1) --run.seconds;
        if(id==manual_plus && run.seconds<3600) ++run.seconds;
        if(id==manual_less && run.channel>=4 && run.duty>5) run.duty-=5;
        if(id==manual_more && run.channel>=4 && run.duty<100) run.duty+=5;
        if(id==manual_preview) run.prepare(*live);
    }
    void update() {
        if(verifying && tank_ui.review<0) {
            // The existing acknowledgement checks the input revision. Return to
            // setup even after cancellation or signal loss, never to start.
            tank_ui.event(tank_close);
            verifying=false;open=true;st.dirty=true;
        }
        // Setup has no output. A background tick must not replace keys while
        // a digit is pressed. Interlocks are read afresh on exit and preview.
        if(!open || editing || page>=0) return;
        if(recipes.open) {recipes.update(stop_requested);stop_requested=false;return;}
        auto before=run.state;auto remaining=run.left();
        advance();
        int di=run.input(*live),v=di>=0?live->levels[di]:-1;
        auto why=run.block(*live);
        // In-place refresh keeps a captured pointer alive across second boundaries.
        if(before==ManualPulse::running && run.state==before && remaining!=run.left()) show_running();
        if(why!=blocked || v!=last_input || before!=run.state ||
           waiting_input()!=verify_input) st.dirty=true;
        if(why==ManualPulse::reserved && protection!=run.protection(*live)) {
            protection=run.protection(*live);
            show_wait();
        }
        blocked=why;last_input=v;
    }
    void draw(lv_obj_t *root) {
        if(recipes.open) {recipes.draw(root);return;}
        if(editing) {number_pad(root);return;}
        verify_input=waiting_input();
        auto p=modal(root,854,484);
        if(page>=0) {receipts(p);return;}
        char s[125];
        int k=run.channel;
        bool busy=run.state==ManualPulse::running;
        label(p,24,42,183,"手动试动   /   模拟",ink,&hc20);
        if(!busy && run.state!=ManualPulse::review) key(p,212,18,146,"近期试动记录",manual_log,false,sky);
        if(run.state==ManualPulse::setup) key(p,369,18,140,"动作与计划",recipe_open,false,sky);
        label(p,busy?707:516,42,123,"实物输出锁定",busy?ink:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        box(p,24,76,806,1,rule);
        if(run.state==ManualPulse::setup) {
            for(int j=0;j<channels;j++) {
                auto &assigned=live->config.bindings[j];
                bool empty=assigned.load==Load::unused;
                auto tile=box(p,24+j*136,87,124,66,k==j?ink:empty?panel:button,10,manual_slot+j);
                label(tile,0,19,124,ports[j],k==j?bg:empty?muted:ink,&hc18,LV_TEXT_ALIGN_CENTER);
                label(tile,0,46,124,assigned.load==Load::unused?"未绑定":equipment(assigned),
                      k==j?bg:muted,&hc16,LV_TEXT_ALIGN_CENTER);
            }
            if(k<0) label(p,24,195,740,"尚未绑定执行器",muted);
            else {
                auto &b=live->config.bindings[k];
                snprintf(s,sizeof s,"%s  ·  %s  /  GPIO %d  /  %s%s",equipment(b),contacts[int(b.contact)],
                    k<4?board::relay_n[k]:board::pwm[k-4],b.guard==Guard::none?"未设输入联锁":guards[int(b.guard)],run.input(*live)>=0?"时阻止":"");
                label(p,24,185,k>=4?456:534,s,ink,&hc18);
                if(k>=4) {
                    label(p,481,185,88,"占空比",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
                    adjust(p,586,161,manual_less,false,run.duty>5);
                    snprintf(s,sizeof s,"%u%%",run.duty);label(p,650,185,110,s,sky,&hc20,LV_TEXT_ALIGN_CENTER);
                    adjust(p,769,161,manual_more,true,run.duty<100);
                }
            }
            label(p,24,241,212,"试动时长",muted);
            for(int j=0;j<6;j++) {
                snprintf(s,sizeof s,"%u 秒",times[j]);key(p,24+136*j,267,124,s,manual_time+j,times[j]==run.seconds);
            }
            adjust(p,24,335,manual_minus,false,run.seconds>1);
            adjust(p,240,335,manual_plus,true,run.seconds<3600);
            snprintf(s,sizeof s,"%u 秒",run.seconds);
            auto duration=box(p,92,335,140,48,button,11,manual_edit);
            label(duration,5,24,100,s,sky,&hc20,LV_TEXT_ALIGN_CENTER);
            label(duration,101,24,32,LV_SYMBOL_EDIT,sky,&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
            auto why=run.block(*live);
            if(verify_input>=0) {
                label(p,24,432,280,"触点已恢复，需复核",ink,&hc16);
                key(p,315,408,178,verify_input?"复核 DI2":"复核 DI1",manual_verify,false,sky);
            } else if(why==ManualPulse::reserved) {
                snprintf(s,sizeof s,"%s 通道保护中 · 尚未启动",ports[k]);
                label(p,24,432,363,s,muted,&hc18);
            } else if(why) label(p,24,432,479,why,danger,&hc16);
            key(p,660,18,170,"退出试动",manual_back);
            if(why==ManualPulse::reserved) {
                protection=run.protection(*live);
                wait_label=label(p,422,432,213,"",ink,&hc18,LV_TEXT_ALIGN_RIGHT);
                snprintf(s,sizeof s,"%s 核对试动",ports[k]);
                key(p,655,408,175,s,0,false,muted);
                show_wait();
            } else {
                snprintf(s,sizeof s,"%s 核对试动",ports[k]);
                key(p,655,408,175,s,why?0:manual_preview,!why,muted);
            }
        } else {
            const auto &b=run.reviewed;
            const bool preview=run.state==ManualPulse::review;
            const bool failed=run.state==ManualPulse::cut;
            const bool started=run.start>=0;
            auto summary=box(p,24,94,806,102,button,13);
            label(summary,20,28,223,"端子与设备",muted,&hc16);
            snprintf(s,sizeof s,"%s  %s",ports[k],equipment(b));
            label(summary,20,68,223,s,ink,&hc20);
            label(summary,255,28,200,"接线",muted,&hc16);
            snprintf(s,sizeof s,"GPIO %d · %s",k<4?board::relay_n[k]:board::pwm[k-4],contacts[int(b.contact)]);
            label(summary,255,68,200,s,ink,&hc18);
            label(summary,473,28,313,preview || busy?"模拟输出":"试动设定",muted,&hc16);
            if(k<4) snprintf(s,sizeof s,preview?"继电器吸合 %u 秒":busy?"继电器吸合 · 设定时长 %u 秒":"设定时长 %u 秒",run.seconds);
            else snprintf(s,sizeof s,"占空比 %u%%   ·   设定时长 %u 秒",run.duty,run.seconds);
            label(summary,473,68,313,s,ink,&hc18);
            if(busy) snprintf(s,sizeof s,"模拟运行中    ·    剩余 %u 秒",run.left());
            else if(failed && run.ambiguous) strcpy(s,"已停止  ·  到时与异常先后不明");
            else if(failed) snprintf(s,sizeof s,"%s  ·  %s",started?"试动已中止":"未启动",run.reason?run.reason:"");
            else strcpy(s,preview?"确认本次试动":run.state==ManualPulse::elapsed?"已到时停止":"已手动停止");
            auto status_line=label(p,24,231,preview?360:538,s,failed?danger:busy?sky:ink,&hc20);
            if(busy) remaining_label=status_line;
            if(preview) {
                if(run.seconds==3600) strcpy(s,"1 小时后自动停止");
                else if(run.seconds>=60) snprintf(s,sizeof s,"%u 分 %02u 秒后自动停止",run.seconds/60,run.seconds%60);
                else snprintf(s,sizeof s,"%u 秒后自动停止",run.seconds);
                label(p,409,231,421,s,ink,&hc18,LV_TEXT_ALIGN_RIGHT);
                box(p,24,264,806,1,rule);
                if(run.input(*live)<0) label(p,24,308,780,"未设输入联锁",danger,&hc18);
            } else {
                if(!busy) label(p,failed?570:202,231,260,"模拟输出已关闭",muted,&hc18,failed?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT);
                if(started) {
                    if(busy) {
                        auto bar=box(p,24,258,806,8,rule,4);
                        progress=box(bar,0,0,int(progress_width()),8,sky,4);
                    }
                    if(run.ambiguous) snprintf(s,sizeof s,"最多运行 %u 秒",run.seconds);
                    else if(!busy && !run.duration()) strcpy(s,"本次运行不足 1 秒");
                    else snprintf(s,sizeof s,"本次运行 %u 秒",run.duration());
                    auto elapsed_line=label(p,24,288,330,s,muted,&hc16);
                    if(busy) elapsed_label=elapsed_line;
                    if(busy) {
                        snprintf(s,sizeof s,"%u 秒",run.seconds);
                        label(p,542,288,288,s,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
                    }
                }
                if(run.input(*live)<0 && !failed)
                    label(p,24,351,778,"未设输入联锁",busy?danger:muted,&hc18);
            }
            if(run.state==ManualPulse::review) key(p,24,407,208,"开始模拟",manual_start,true);
            if(busy) {
                // Stop on initial contact. A countdown redraw can otherwise
                // destroy the target between the press and the release.
                auto stop=box(p,259,390,570,48,danger);
                lv_obj_add_flag(stop,LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(stop,action,LV_EVENT_PRESSED,reinterpret_cast<void*>(intptr_t(manual_end)));
                box(stop,228,17,14,14,bg,2);
                label(stop,252,24,100,"立即停止",bg,&hc20,LV_TEXT_ALIGN_CENTER);
            }
            else {
                key(p,660,18,170,"退出试动",manual_back);
                key(p,534,407,296,"返回试动设置",manual_reset);
            }
        }
        int i=run.input(*live);
        if(i>=0) {
            int v=live->levels[i];
            if(run.state==ManualPulse::cut && run.revision!=live->config_revision)
                snprintf(s,sizeof s,"核对时关联 DI%d",i+1);
            else snprintf(s,sizeof s,"DI%d  %s  当前%s",i+1,live->config.input_name[i],v<0?"未知":v?"断开":"闭合");
            if(run.state==ManualPulse::setup) label(p,333,352,304,s,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
            else if(busy) {
                label(p,281,352,297,s,muted,&hc16);
                snprintf(s,sizeof s,"%s或未知时停止",guards[int(run.reviewed.guard)]);
                label(p,580,352,250,s,ink,&hc16,LV_TEXT_ALIGN_RIGHT);
            }
            else {
                label(p,24,run.state==ManualPulse::review?308:355,396,s,muted,&hc16);
                if(run.state==ManualPulse::review) {
                    snprintf(s,sizeof s,"%s或未知时停止",guards[int(run.reviewed.guard)]);
                    label(p,437,308,393,s,ink,&hc16,LV_TEXT_ALIGN_RIGHT);
                }
            }
            if(run.state==ManualPulse::cut && run.reason && !strcmp(run.reason,"输入联锁阻止")) {
                auto g=run.reviewed.guard;
                snprintf(s,sizeof s,live->simulated && simulate_contact?"点「返回试动设置」切换模拟输入，重试前确认 DI%d %s，并重新核对":"重试前确认 DI%d %s，并重新核对",i+1,
                         g==Guard::d1_open || g==Guard::d2_open?"闭合":"断开");
                label(p,24,319,790,s,ink,&hc16);
            }
            if((busy || run.state==ManualPulse::setup) && simulate_contact && live->simulated && live->config.bindings[k].contact!=Contact::nc) {
                snprintf(s,sizeof s,"%s%s DI%d",busy?"模拟故障 · ":"模拟",v<0?"切换":v?"闭合":"断开",i+1);
                key(p,busy?24:660,328,busy?240:169,s,manual_toggle,false,sky);
            }
        }
    }
} output_trial;
