enum {test_open=log_stop+1,test_done,test_di1,test_di2,pair_open,pair_begin,pin_retry,pin_resume,pair_close};
static void pin_link(lv_obj_t *root) {
    key(root,815,57,179,live->pin_fault?"查看联锁":"检查与恢复",test_open,false,sky);
}
static ContactRequest input_request;
static bool pair_view,pair_denied;
static bool checking;
static bool prior_stop(const Display &d) {
    return !d.pin_fault && d.hold.reason==Pause::pins;
}
static bool retry_pin_stop(const Display &d) {
    return d.hold.write==PauseWrite::failed && d.hold.requested==Pause::pins &&
           (d.pin_fault || prior_stop(d));
}
static bool allow_resume(const Display &d) {
    return prior_stop(d) && !retry_pin_stop(d) && !d.config_fault && d.pin_sample.current(d.now)==0 &&
           d.hold.write!=PauseWrite::pending;
}
static lv_obj_t *pin_message,*enable_status,*lock_reason,*prior_warning;
static SimContact simulate_contact;
#include "contact_view.inc"
static uint32_t baseline[2];
static lv_obj_t *di_status[2],*di_count[2],*permission[channels];
static void check_event(int id) {
    if(id==test_open) {
        checking=true;
        for(int i=0;i<2;i++) baseline[i]=live->changes[i];
    } else if(id==pin_resume) {
        if(checking && st.tab==4 && allow_resume(*live)) ask_resume();
    } else if(id==pin_retry) {
        if(retry_pin_stop(*live)) halt_engine({*live,Pause::pins});
    } else if(id==pair_open) {pair_view=true;pair_denied=false;}
    else if(id==pair_begin && input_request) pair_denied=!input_request(true);
    else if(id==pair_close && input_request) {input_request(false);pair_view=false;}
    else if(id==test_done) checking=false;
    else if(simulate_contact && live->simulated) simulate_contact(id-test_di1);
}
static void linked_ports(lv_obj_t *parent,int di,int x,int y,int w,bool prefix=false) {
    char buf[68]{};
    for(int i=0;i<channels;i++) {
        const auto &b=live->config.bindings[i];
        if(b.guard<=Guard::none || int(b.guard>=Guard::d2_open)!=di) continue;
        if(buf[0]) strcat(buf," ");
        strcat(buf,ports[i]);
    }
    char line[112]{};
    if(buf[0]) snprintf(line,sizeof(line),"%s%s",prefix?"关联输出　":"",buf);
    label(parent,x,y,w,buf[0]?line:"未关联输出",buf[0]?sky:muted,&hc16);
}
static void interlock_panel(lv_obj_t *root) {
    if(pair_view) {contact_panel(root);return;}
    auto p=modal(root,968,552);
    label(p,22,live->simulated?26:39,133,"联锁检查",ink,&hc20);
    if(live->simulated) label(p,22,54,132,"离线模拟",sky,&hc16);
    pin_message=label(p,166,26,453,"",sky,&hc16);
    lock_reason=label(p,166,54,453,"",muted,&hc16);
    prior_warning=label(p,288,54,320,"",danger,&hc16);
    if(retry_pin_stop(*live))
        key(p,634,15,152,"重试保存",pin_retry,false,sky);
    else if(st.tab==4 && prior_stop(*live)) {
        bool enabled=allow_resume(*live);
        key(p,634,15,152,live->hold.write==PauseWrite::pending?"正在保存":live->review_object?"查看核对项":"恢复模拟",enabled?pin_resume:0,false,enabled?sky:muted);
    } else if(input_request && !live->pin_fault) key(p,634,15,152,"分路核对",pair_open,false,sky);
    key(p,804,15,142,"关闭",test_done);
    for(int i=0;i<2;i++) {
        auto row=box(p,22+i*470,80,454,104,button,13);
        label(row,18,21,288,i?"DI2 · GPIO 2":"DI1 · GPIO 5",muted,&hc16);
        linked_ports(row,i,18,84,420,true);
        di_status[i]=label(row,18,53,152,"",ink,&hc20);
        di_count[i]=label(row,151,53,175,"",muted,&hc16);
        if(simulate_contact && live->simulated && !live->pin_fault) key(row,328,28,112,"模拟切换",test_di1+i,false,sky);
    }
    label(p,30,211,410,"总使能 EN · GPIO 36",ink,&hc18);
    enable_status=label(p,433,211,505,"",muted,&hc16);
    const int cols[]={30,251,433,680};
    const char *head[]={"输出端子","负载","阻止条件","当前判断"};
    for(int j=0;j<4;j++) label(p,cols[j],255,184,head[j],muted,&hc16);
    box(p,24,274,920,1,0xafb8c0);
    for(int i=0;i<channels;i++) {
        auto &b=live->config.bindings[i];
        bool bound=b.load!=Load::unused;
        int y=299+i*44;
        char port[34];
        snprintf(port,sizeof(port),"%s · GPIO %d",ports[i],i<4?board::relay_n[i]:board::pwm[i-4]);
        label(p,cols[0],y,206,port,bound?ink:muted,&hc18);
        label(p,cols[1],y,172,equipment(b),bound?ink:muted,b.name[0]?&hc20:&hc18);
        char condition[58];
        if(bound && b.guard>Guard::none) snprintf(condition,sizeof condition,"若 %s则阻止",guards[int(b.guard)]);
        else strcpy(condition,bound?guards[int(b.guard)]:"—");
        label(p,cols[2],y,216,condition,bound?ink:muted,&hc18);
        permission[i]=label(p,cols[3],y,256,"",ink,&hc18);
    }
}
static void update_check() {
    if(!checking || pair_view) return;
    int current=live->pin_sample.current(live->now);
    bool unknown=current<0;
    text(enable_status,unknown?"读回未知":(current&1)?"电平异常 · 模拟已停止":
        (live->pin_fault&1)?"已恢复高电平 · 仍锁定":
        (live->hold.previous_pins&1)?"重启前异常 · 现高电平正常 · 禁用":live->simulated?"模拟 · 禁用":"禁用 · 高电平",
        unknown || (current&1)?danger:muted);
    bool prior=prior_stop(*live);
    char pins[96]{};
    strcpy(pins,prior?(live->hold.previous_pins?"重启前异常 ·":"重启前异常 · 端子未知"):"曾异常 ·");
    const char *names[]={" EN"," K1"," K2"," K3"," K4"," PWM1"," PWM2"};
    auto mask=prior?live->hold.previous_pins:live->pin_fault;
    for(int i=0;i<7;i++) if(mask&(1<<i)) strcat(pins,names[i]);
    text(pin_message,(prior || live->pin_fault)?pins:live->simulated?"模拟输入 · 实物输出锁定":"现场输入 · 实物输出锁定",live->pin_fault?ink:sky);
    const auto reason=live->hold.write==PauseWrite::failed?"本次锁定 · 停止记录未确认":
        live->hold.write==PauseWrite::pending?"本次锁定 · 正在保存停止状态":
        "本次开机锁定 · 检修重启后需手动恢复计划";
    const char *history=retry_pin_stop(*live)?"停止记录未确认 · 请重试":live->hold.write==PauseWrite::failed?"保存未确认 · 模拟仍停止，请重试":
        unknown?"读回超时 · 模拟仍停止":live->config_fault?"配置异常 · 模拟仍停止":
        nullptr;
    const bool normal=prior && !history;
    text(prior_warning,normal?"模拟已停止":"",danger);
    text(lock_reason,live->pin_fault?reason:normal?"当前电平正常":prior?history:unknown?"读回超时":"仅检查信号，不代表负载状态",
        normal?ink:live->pin_fault || prior || unknown?danger:muted);
    for(int i=0;i<2;i++) {
        int v=live->levels[i];
        text(di_status[i],unknown?"读回未知":v<0?"信号未稳定":v?"断开":"闭合",v<0?danger:ink);
        char count[52];
        snprintf(count,sizeof(count),"变化 %lu 次",(unsigned long)(live->changes[i]-baseline[i]));
        text(di_count[i],count,muted);
    }
    const char *result[]={"—","配置不完整","阻止 · 常闭配置","阻止 · 信号未稳定","联锁阻止","条件通过 · 输出锁定","未设联锁"};
    for(int k=0;k<channels;k++) {
        if(unknown) {text(permission[k],"读回未知",danger);continue;}
        if(live->pin_fault) {
            bool bad=live->pin_fault&(2u<<k);
            text(permission[k],(current&(2u<<k))?"引脚电平异常":bad?"电平已恢复 · 仍锁定":live->config.bindings[k].load==Load::unused?"无电平偏差":"模拟已停止",(current&(2u<<k))?danger:muted);
            continue;
        }
        if(prior) {
            text(permission[k],mask&(2u<<k)?"重启前异常 · 现正常":"电平正常",mask&(2u<<k)?sky:muted);
            continue;
        }
        int i=guarded_tank(live->config.bindings[k].guard);
        if(i>=0 && live->tanks[i].pending() && live->config.bindings[k].contact!=Contact::nc) {
            text(permission[k],i?"DI2 待复核":"DI1 待复核",danger);continue;
        }
        auto gate=check_guard(live->config.bindings[k],live->levels);
        auto guard=live->config.bindings[k].guard;
        text(permission[k],gate==Interlock::blocked?(guard>=Guard::d2_open?"DI2 联锁阻止":"DI1 联锁阻止"):result[int(gate)],gate==Interlock::pass?sky:
            gate==Interlock::unbound || gate==Interlock::bypassed?muted:danger);
    }
}
