static bool pair_changed(const Display &d) {
    static unsigned prior=~0u;
    const auto &t=d.inputs;
    unsigned next=unsigned(t.step+1)+8*unsigned(t.error)+64*(d.levels[0]+1)+256*(d.levels[1]+1)+1024*unsigned(d.pin_fault);
    bool diff=prior!=next;prior=next;return diff;
}
static void contact_panel(lv_obj_t *root) {
    auto p=modal(root,900,500);
    auto &t=live->inputs;
    label(p,28,40,647,live->simulated?"两路输入核对   /   模拟输入":"两路输入核对   /   实物输出锁定",ink,&hc20);
    key(p,738,16,136,"返回",pair_close,t.step==5);
    bool running=false;
    for(auto &r:live->config.rules) if(r.enabled && !live->decision.stopped) running=true;
    bool inhibit=live->pin_fault || live->config_fault || running;
    auto fault=t.error;
    static const char *issues[]={"","变化顺序不符","两路均偏离初始状态","观察中断","信号持续不稳定","已超时","设备状态变化"};
    static const char *steps[]={"保持两路不动","只改变 DI1 触点","将 DI1 触点复原","只改变 DI2 触点","将 DI2 触点复原","两路均已单独变化并复原"};
    const char *title=inhibit?(running?"请先在自动计划中停止模拟":"设备异常，无法开始"):pair_denied?"未开始，请稍后重试":
        fault?issues[fault]:t.step<0?"先核对 DI1，再核对 DI2":steps[t.step];
    const char *hint=inhibit?"保持实物输出隔离":fault?"检查两路连接，恢复初始状态后重测":
        t.step==5?"已记录接点变化顺序，报警方向需另行核实":
        t.step<0?"仅在断载时核对。每次保持至少半秒，核对不会解除报警。":
        !t.step?"正在记录初始状态":"保持另一路不动，等待提示再继续";
    const char *levels[]={"未稳定","闭合","断开"};
    char action[96]{},remedy[144]{};
    bool retry=t.can_restart(live->levels[0],live->levels[1]);
    bool recovered=fault && t.base>=0 && retry;
    if(!inhibit && !pair_denied) {
        if(t.step==5) {
            if(live->simulated) {
                title="模拟核对完成，两路均已复原";
                hint="实物接线和报警方向尚未验证";
            }
        } else if(fault) {
            if(fault==ContactTest::wrong) {
                int n=t.step<=2?1:2;
                snprintf(action,sizeof action,"应%s DI%d，检测到 DI%d 偏离初始状态",t.step%2?"改变":"复原",n,3-n);
                title=action;
            }
            hint="请重新核对";
            if(recovered) {
                snprintf(remedy,sizeof remedy,"上次核对中止    %s",title);
                hint=remedy;
                title="两路已复原，可重新核对";
            }
            if(!retry) {
                int a=t.base&1,b=t.base>>1;
                if(live->levels[0]!=a && live->levels[1]!=b) hint="请将两路都恢复到初始状态";
                else {
                    int i=live->levels[0]!=a?0:1;
                    snprintf(remedy,sizeof remedy,"请将 DI%d 触点恢复为%s，再重新核对",i+1,levels[1+(i?b:a)]);
                    hint=remedy;
                }
            }
        } else if(t.active() && t.step) {
            int i=(t.step-1)/2;
            int target=((t.base>>i)&1)^(t.step&1);
            snprintf(action,sizeof action,"将 DI%d 触点%s%s",i+1,t.step%2?"切至":"复原到",levels[1+target]);
            title=action;
            hint="保持至少半秒，另一路不动";
        }
    }
    label(p,28,108,837,title,inhibit||pair_denied||(fault&&!recovered)?danger:sky,&hc20);
    label(p,28,148,841,hint,muted,&hc16);
    const char *fields[]={"接点","初始","当前"};
    for(int i=0;i<3;i++) label(p,28+i*214,213,185,fields[i],muted,&hc16);
    for(int i=0;i<2;i++) {
        int y=270+78*i;
        bool target=t.active() && t.step && (t.step-1)/2==i;
        box(p,28,y-36,844,1,rule);
        bool deviated=fault && t.base>=0 && live->levels[i]!=((t.base>>i)&1);
        label(p,28,y,209,i?"DI2 · GPIO 2":"DI1 · GPIO 5",deviated?danger:target?sky:ink);
        label(p,242,y,188,t.base<0?"—":levels[1+((t.base>>i)&1)],muted);
        label(p,456,y,183,levels[live->levels[i]+1],deviated || live->levels[i]<0?danger:ink);
        if(simulate_contact && live->simulated && (deviated || (t.active() && t.step))) {
            bool restore=t.base>=0 && ((t.base>>i)&1)!=live->levels[i];
            const char *cmd=live->levels[i]?(restore?"复原为闭合":"切至闭合"):(restore?"复原为断开":"切至断开");
            if(target && restore==bool(t.step&1)) label(p,700,y,172,"等待稳定",muted,&hc16,LV_TEXT_ALIGN_CENTER);
            else if(live->levels[i]>=0) key(p,700,y-24,172,cmd,test_di1+i,target||deviated,muted);
        }
    }
    const char *stage[]={"改变 DI1","复原 DI1","改变 DI2","复原 DI2"};
    for(int j=0;j<4;j++) {
        bool done=t.step>j+1,selected=!fault && t.step==j+1;
        auto color=done?sky:selected?ink:muted;
        box(p,28+154*j,416,138,5,done||selected?color:rule,2);
        label(p,28+154*j,446,138,stage[j],color,&hc16);
    }
    if(!inhibit && retry && t.step!=5) key(p,700,410,172,t.step<0?"开始核对":"重新核对",pair_begin,true);
}
