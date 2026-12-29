// A read-only clock over saved actions. Only manual_end can stop a running trial.
enum {recipe_open=2360,recipe_close,recipe_commands,recipe_groups,recipe_back,recipe_newer,
      recipe_older,recipe_run,recipe_di1,recipe_di2,recipe_choose=2370};
struct RecipeView {
    bool open=false,groups=false;
    int page=0;
    SavedTrial job{};
    struct Widgets {
        lv_obj_t *headline=nullptr,*status=nullptr,*progress=nullptr;
        lv_obj_t *name[channels]{},*mark[channels]{},*value[channels]{};
    } widgets;
    int8_t final_level=-1;
    void freeze_input() {
        final_level=-1;
        for(int n=0;n<job.count;++n) if(job.steps[n].cmd.target==job.failed_port+1) {
            int di=guarded_tank(job.steps[n].binding.guard);
            if(di>=0 && job.revision==live->config_revision) final_level=live->levels[di];
            break;
        }
    }
    void advance(bool stop=false) {
        if(job.state!=SavedTrial::running && job.state!=SavedTrial::review) return;
        bool was_running=job.state==SavedTrial::running;
        job.tick(*live,stop);
        if(job.state==SavedTrial::cut && (was_running || job.start<0)) freeze_input();
        if(!was_running || job.state==SavedTrial::running) return;
        TrialBook::Receipt r{};
        r.began=job.start;r.seconds=job.total;r.ms=job.duration_ms();r.cause=job.reason;
        r.result=job.state==SavedTrial::elapsed?ManualPulse::elapsed:
                 job.state==SavedTrial::stopped?ManualPulse::stopped:ManualPulse::cut;
        r.ambiguous=job.ambiguous;r.final_input=-1;
        if(job.group) {
            r.plan=job.source+1;r.steps=job.count;
            int interrupted=job.interrupted_step();
            if(interrupted>=0) {r.step=interrupted+1;r.action=job.steps[interrupted].index+1;}
            memcpy(r.title,job.title,sizeof r.title);
        } else r.action=job.source+1;
        r.channel=job.group?job.failed_port:job.steps[0].cmd.target-1;
        for(int n=0;n<job.count;n++) {
            const auto &s=job.steps[n];
            if(s.cmd.target!=r.channel+1) continue;
            r.binding=s.binding;r.duty=s.cmd.duty;
            int di=guarded_tank(s.binding.guard);
            if(di>=0 && job.revision==live->config_revision) r.final_input=live->levels[di];
            break;
        }
        panel_history->trials.append(r);
    }
    void update(bool stop) {
        auto state=job.state;
        unsigned prev=job.duration_ms()/1000;
        advance(stop);
        if(job.state!=state) st.dirty=true;
        else if(job.state==SavedTrial::running && prev!=job.duration_ms()/1000 && !st.dirty) refresh_running();
    }
    int ids(int *list) const {
        int n=0;
        for(int i=0;i<(groups?plans:actions);i++) {
            if(groups?live->config.rules[i].mask:live->config.commands[i].target) list[n++]=i;
        }
        return n;
    }
    bool uses(int di) const {
        for(int n=0;n<job.count;n++) if(guarded_tank(job.steps[n].binding.guard)==di) return true;
        return false;
    }
    void event(int id) {
        if(!open) {
            if(id==recipe_open) {*this={};open=true;}
            return;
        }
        if(job.state==SavedTrial::running) {
            advance();
            int di=id-recipe_di1;
            if(job.state==SavedTrial::running && di>=0 && di<2 && uses(di) && live->simulated && simulate_contact)
                simulate_contact(di);
            return;
        }
        if(id==recipe_close) {*this={};return;}
        if(id==recipe_back) {job={};return;}
        if(job.state!=SavedTrial::idle) {
            if(id==recipe_run && !job.begin(*live) && job.state==SavedTrial::cut) freeze_input();
            return;
        }
        if(id==recipe_commands || id==recipe_groups) {groups=id==recipe_groups;page=0;return;}
        int list[actions];int count=ids(list);
        if(id==recipe_newer && page>0) --page;
        if(id==recipe_older && (page+1)*4<count) ++page;
        if(id>=recipe_choose && id<recipe_choose+actions) {
            int index=id-recipe_choose;
            if(job.load(*live,groups,index)) advance();
        }
    }
    void picker(lv_obj_t *p) {
        key(p,20,15,152,"单项动作",recipe_commands,!groups);
        key(p,182,15,180,"计划整组试动",recipe_groups,groups);
        label(p,388,39,360,"仅模拟  ·  实物输出锁定",muted,&hc16);
        key(p,800,15,136,"返回",recipe_close);
        int list[actions];int count=ids(list);
        if(count<=4) page=0;
        if(!count) {
            label(p,24,220,908,groups?"还没有保存自动计划":"还没有保存动作",ink,&hc20,LV_TEXT_ALIGN_CENTER);
            label(p,24,264,908,groups?"在「自动计划」中编排动作":"在「动作配置」中添加动作",muted,&hc18,LV_TEXT_ALIGN_CENTER);
            return;
        }
        label(p,22,100,862,groups?"只模拟输出步骤，不判断触发条件或时段":"按保存的端子、时长和输出设置试动",muted,&hc16);
        for(int n=0;n<4 && page*4+n<count;n++) {
            int i=list[page*4+n],y=126+75*n;
            char s[120];
            box(p,22,y,912,1,rule);
            if(groups) {
                auto &r=live->config.rules[i];
                Schedule steps(live->config,r);
                snprintf(s,sizeof s,"计划 %02d",i+1);
                label(p,22,y+36,115,s,ink,&hc18);
                label(p,146,y+36,184,r.name[0]?r.name:r.trigger==Trigger::daily?"定时":r.trigger==Trigger::interval?"间隔":"条件",ink,&hc18);
                snprintf(s,sizeof s,"%d 步  ·  %s",steps.count,steps.count==1?"单项":r.sequence?"顺序":"同时");
                label(p,350,y+36,207,s,muted,&hc18);
                snprintf(s,sizeof s,"共 %u 秒",steps.total);
            } else {
                auto &a=live->config.commands[i];
                auto &b=live->config.bindings[a.target-1];
                snprintf(s,sizeof s,"动作 %02d",i+1);
                label(p,22,y+36,115,s,ink,&hc18);
                snprintf(s,sizeof s,"%s  %s",ports[a.target-1],equipment(b));
                label(p,146,y+36,206,s,ink,&hc18);
                if(a.patterned()) snprintf(s,sizeof s,"开 %u / 停 %u 秒",a.on_s,a.off_s);
                else if(a.target>4) snprintf(s,sizeof s,"占空比 %u%%",a.duty);
                else snprintf(s,sizeof s,"%s",contacts[int(b.contact)]);
                label(p,362,y+36,209,s,muted,&hc18);
                snprintf(s,sizeof s,"%u 秒",a.seconds);
            }
            label(p,582,y+36,180,s,ink,&hc18);
            key(p,778,y+12,156,"核对步骤",recipe_choose+i,false,sky);
        }
        if(count>4) {
            key(p,339,451,126,LV_SYMBOL_UP,page?recipe_newer:0,false,page?ink:0x777777,&lv_font_montserrat_16);
            key(p,479,451,126,LV_SYMBOL_DOWN,!page?recipe_older:0,false,!page?ink:0x777777,&lv_font_montserrat_16);
            label(p,24,475,298,page?"第 2 / 2 页":"第 1 / 2 页",muted,&hc16);
        }
    }
    static void pressed(lv_obj_t *p,int x,int y,int w,int id,const char *name,uint32_t fg) {
        auto b=box(p,x,y,w,48,button,11);
        lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(b,lv_color_hex(rule),LV_STATE_PRESSED);
        lv_obj_add_event_cb(b,action,LV_EVENT_PRESSED,reinterpret_cast<void*>(intptr_t(id)));
        label(b,0,24,w,name,fg,&hc18,LV_TEXT_ALIGN_CENTER);
    }
    static void duration(char *out,unsigned ms) {
        if(ms>0 && ms<1000) strcpy(out,"不足 1 秒");
        else snprintf(out,32,"%u 秒",ms/1000);
    }
    unsigned tail() const {
        unsigned end=0;
        for(int n=0;n<job.count;n++) if(job.steps[n].end()>end) end=job.steps[n].end();
        return job.total-end;
    }
    const char *phase(const SavedTrial::Frame &f) const {
        if(f.working) return "模拟中";
        if(f.resting) return "间歇停顿";
        if(!f.done) return "开始前等待";
        if(f.done==(1u<<job.count)-1) return "结束后等待";
        return "步骤间等待";
    }
    static const char *progress_state(const SavedTrial::Frame &f,int n) {
        return (f.working&(1<<n))?"开启":(f.resting&(1<<n))?"间歇停顿":(f.done&(1<<n))?"已完成":"等待";
    }
    void refresh_running() {
        const auto f=job.frame();
        const auto ms=job.duration_ms();
        char s[120];
        snprintf(s,sizeof s,"%s  ·  已过 %u 秒  ·  剩余 %u 秒",phase(f),ms/1000,job.total-ms/1000);
        text(widgets.headline,s,ink);
        if(job.count==1) {
            char elapsed[32];duration(elapsed,job.steps[0].active_ms(ms));
            snprintf(s,sizeof s,"%s   ·   累计开启 %s",f.working?"模拟开启":"模拟关闭",elapsed);
            text(widgets.status,s,f.working?sky:ink);
            if(widgets.progress) lv_obj_set_width(widgets.progress,int(864ULL*ms/(1000ULL*job.total)));
        } else for(int n=0;n<job.count;n++) {
            const bool on=(f.working&(1u<<n))!=0;
            const auto guard=job.steps[n].binding.guard;
            if(guarded_tank(guard)>=0) snprintf(s,sizeof s,"%s · %s停",progress_state(f,n),guards[int(guard)]);
            else snprintf(s,sizeof s,"%s",progress_state(f,n));
            text(widgets.value[n],s,on?sky:ink);
            if(widgets.mark[n]) lv_obj_set_style_bg_color(widgets.mark[n],lv_color_hex(on?sky:panel),0);
            if(widgets.name[n]) lv_obj_set_style_text_color(widgets.name[n],lv_color_hex(on?sky:ink),0);
        }
    }
    void failure(char *s,size_t size) const {
        const char *prefix=job.start<0?"未启动":job.ambiguous?"到时与异常先后不明":job.group?"整组模拟已中止":"模拟中止";
        if(job.failed_port<0) {snprintf(s,size,"%s  ·  %s",prefix,job.reason);return;}
        int di=-1;
        for(int n=0;n<job.count;n++) if(job.steps[n].cmd.target==job.failed_port+1)
            di=guarded_tank(job.steps[n].binding.guard);
        if(di>=0 && !strcmp(job.reason,"输入曾不稳定"))
            snprintf(s,size,"%s  ·  %s  ·  DI%d 曾不稳定",prefix,ports[job.failed_port],di+1);
        else if(di>=0 && (!strcmp(job.reason,"输入联锁阻止") || !strcmp(job.reason,"输入已变化")))
            snprintf(s,size,"%s  ·  %s  %s  ·  DI%d %s",prefix,ports[job.failed_port],job.reason,di+1,
                final_level<0?"未知":final_level?"断开":"闭合");
        else snprintf(s,size,"%s  ·  %s  %s",prefix,ports[job.failed_port],job.reason);
    }
    void single(lv_obj_t *p,const SavedTrial::Frame &f,unsigned ms) {
        const auto &step=job.steps[0];
        const auto &a=step.cmd;
        const auto &b=step.binding;
        char s[128],elapsed[32];
        auto card=box(p,22,149,912,232,button,14);
        snprintf(s,sizeof s,"%s   %s",ports[a.target-1],equipment(b));
        label(card,24,40,362,s,ink,&hc20);
        snprintf(s,sizeof s,"GPIO %d   ·   %s",a.target>4?board::pwm[a.target-5]:board::relay_n[a.target-1],contacts[int(b.contact)]);
        label(card,24,87,357,s,muted,&hc18);
        int di=guarded_tank(b.guard);
        if(di<0) strcpy(s,"未设输入联锁");
        else snprintf(s,sizeof s,"%s时阻止",guards[int(b.guard)]);
        label(card,24,137,365,s,ink,&hc18);
        box(card,383,24,1,143,rule);
        if(a.patterned()) snprintf(s,sizeof s,"开 %u 秒 / 停 %u 秒",a.on_s,a.off_s);
        else if(a.target>4) snprintf(s,sizeof s,"占空比 %u%%",a.duty);
        else strcpy(s,"持续开启");
        label(card,411,40,472,s,ink,&hc20);
        if(a.patterned()) snprintf(s,sizeof s,"设定 %u 秒   ·   预计开启 %u 秒",a.seconds,a.active_seconds());
        else snprintf(s,sizeof s,"设定 %u 秒",a.seconds);
        label(card,411,87,472,s,muted,&hc18);
        if(job.start<0) {
            if(b.contact==Contact::nc) strcpy(s,"常闭接线不允许试动");
            else if(job.group) snprintf(s,sizeof s,"开始前等 %u 秒   ·   结束后等 %u 秒",step.offset,tail());
            else if(di>=0) snprintf(s,sizeof s,"DI%d 当前%s",di+1,live->levels[di]<0?"未知":live->levels[di]?"断开":"闭合");
            else strcpy(s,"");
        } else if(job.ambiguous) strcpy(s,"开启时间未确认");
        else {
            duration(elapsed,step.active_ms(ms));
            snprintf(s,sizeof s,"%s   ·   累计开启 %s",f.working?"模拟开启":"模拟关闭",elapsed);
        }
        widgets.status=label(card,411,137,472,s,f.working?sky:ink,&hc18);
        if(job.start>=0 && !job.ambiguous) {
            box(card,24,190,864,6,rule,3);
            int width=int(864ULL*ms/(1000ULL*job.total));
            widgets.progress=box(card,24,190,width,6,sky,3);
        }
        job.viewed(0);
    }
    void draw(lv_obj_t *root) {
        auto p=modal(root,956,522);
        if(job.state==SavedTrial::idle) {picker(p);return;}
        bool active=job.state==SavedTrial::running;
        bool review=job.state==SavedTrial::review;
        bool failed=job.state==SavedTrial::cut;
        char s[128];
        snprintf(s,sizeof s,"%s %02d   %s",job.group?"计划":"动作",job.source+1,job.title);
        label(p,22,39,319,s,ink,&hc20);
        snprintf(s,sizeof s,"%s模拟  ·  共 %u 秒",job.count==1?"单项":job.serial?"顺序":"同时",job.total);
        label(p,344,39,290,s,sky,&hc18);
        label(p,670,39,264,"实物输出锁定",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        box(p,22,70,912,1,rule);
        auto ms=job.duration_ms();
        auto f=job.frame();
        if(active) *s=0;
        else if(review) strcpy(s,job.group?"仅试动作，不判断触发条件或时段":"核对试动步骤");
        else if(failed) failure(s,sizeof s);
        else {
            char time[32];duration(time,ms);
            snprintf(s,sizeof s,"%s  ·  运行 %s",job.state==SavedTrial::elapsed?"到时停止":"手动停止",time);
        }
        widgets.headline=label(p,22,101,active?536:review?458:908,s,failed?danger:ink,&hc20);
        if(job.count==1) single(p,f,ms);
        else multi(p,f,ms);
        box(p,22,435,912,1,rule);
        if(active) {
            refresh_running();
            if(live->simulated && simulate_contact) for(int di=0;di<2;di++) if(uses(di)) {
                snprintf(s,sizeof s,"模拟 DI%d %s",di+1,live->levels[di]?"闭合":"断开");
                pressed(p,uses(1) && !di?566:756,77,178,recipe_di1+di,s,sky);
            }
            pressed(p,262,451,432,manual_end,"立即停止",danger);
        } else {
            key(p,727,451,207,"返回列表",recipe_back);
            if(review && job.reviewed()) key(p,22,451,217,"开始模拟",recipe_run,true);
            else if(job.start>=0) {
                strcpy(s,job.group?"本组模拟输出已全部关闭":"模拟输出已关闭");
                if(failed && !job.ambiguous) {
                    char elapsed[32];duration(elapsed,ms);
                    snprintf(s+strlen(s),sizeof s-strlen(s),"   ·   运行 %s",elapsed);
                }
                label(p,22,475,680,s,muted,&hc18);
            }
        }
    }
    void multi(lv_obj_t *p,const SavedTrial::Frame &f,unsigned ms) {
        bool active=job.state==SavedTrial::running;
        bool review=job.state==SavedTrial::review;
        char s[128];
        if(review && (job.steps[0].offset || tail())) {
            snprintf(s,sizeof s,"开始前等 %u 秒  ·  结束后等 %u 秒",job.steps[0].offset,tail());
            label(p,509,101,425,s,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
        label(p,22,144,110,"步 / 动作",muted,&hc16);
        label(p,133,144,185,"设备与端子",muted,&hc16);
        label(p,335,144,170,"计划起止",muted,&hc16);
        label(p,516,144,196,"设定输出",muted,&hc16);
        label(p,728,144,204,review || job.start<0?"阻止条件":active?"当前状态":"实际累计开启",muted,&hc16);
        for(int n=0;n<job.count;n++) {
            const auto &step=job.steps[n];auto &a=step.cmd;
            int y=189+n*42;
            const int interrupted=job.interrupted_step();
            bool on=(f.working&(1u<<n))!=0;
            bool failed=job.failed_port==a.target-1 && (interrupted<0 || n==interrupted);
            if(active || failed) widgets.mark[n]=box(p,8,y-12,4,24,failed?danger:on?sky:panel,2);
            snprintf(s,sizeof s,"%d  /  %02d",n+1,step.index+1);label(p,22,y,92,s,ink,&hc18);
            snprintf(s,sizeof s,"%s  %s",ports[a.target-1],equipment(step.binding));
            widgets.name[n]=label(p,133,y,202,s,failed?danger:on?sky:ink,&hc18);
            snprintf(s,sizeof s,"%u–%u 秒",step.offset,step.end());label(p,335,y,181,s,ink,&hc18);
            if(a.patterned()) snprintf(s,sizeof s,"开 %u / 停 %u 秒",a.on_s,a.off_s);
            else if(a.target>4) snprintf(s,sizeof s,"占空比 %u%%",a.duty);
            else snprintf(s,sizeof s,"%s  ·  持续开 %u 秒",step.binding.contact==Contact::no?"常开":"常闭",a.seconds);
            label(p,516,y,207,s,ink,&hc16);
            if(review || job.start<0) {
                auto &b=step.binding;
                strcpy(s,b.contact==Contact::nc?"禁止试动":b.guard==Guard::none?"未设联锁":guards[int(b.guard)]);
            } else if(active) strcpy(s,progress_state(f,n));
            else if(job.ambiguous) strcpy(s,"未确认");
            else duration(s,step.active_ms(ms));
            widgets.value[n]=label(p,728,y,204,s,on?sky:ink,active?&hc16:&hc18);
            job.viewed(n);
        }
    }
};
