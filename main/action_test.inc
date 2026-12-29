enum { try_action=950, try_close=960, try_unknown, try_closed, try_open, try_start, try_second, try_end, try_stop, try_phase };
static ActionTest exercise;
static void try_event(int id) {
    if(id>=try_action && id<try_action+actions) {
        if(st.tab==3 && !st.mode && exercise.index<0 && !st.origin)
            exercise.select(live->config,id-try_action);
        return;
    }
    if(exercise.index<0) return;
    if(id==try_close) exercise={};
    if(id>=try_unknown && id<=try_open) exercise.level(id-try_closed);
    if(id==try_start) exercise.start();
    if(id==try_second) exercise.advance(1);
    if(id==try_phase && exercise.command.patterned()) {
        const auto &a=exercise.command;
        exercise.advance(a.next_edge(exercise.elapsed)-exercise.elapsed);
    }
    if(id==try_end) exercise.advance(exercise.command.seconds);
    if(id==try_stop) exercise.stop();
}
static void action_drill(lv_obj_t *root) {
    const auto &a=exercise;
    bool running=a.stage==ActionTest::running;
    auto p=modal(root,764,470);
    char buf[120];
    int k=a.command.target-1;
    snprintf(buf,sizeof(buf),"动作 %02d   /   %s  %s",a.index+1,ports[k],equipment(a.binding));
    label(p,26,42,384,buf,ink,&hc20);
    label(p,390,42,180,"模拟 · 不驱动设备",sky,&hc16);
    if(a.binding.contact==Contact::nc) {
        key(p,583,12,155,"返回",try_close);
        box(p,26,84,712,1,rule);
        label(p,26,143,693,"常闭接线已锁定",danger,&hc20);
        label(p,26,204,693,"只保存动作参数，禁止启动。请核对接线与执行器绑定。");
        label(p,26,250,693,"未驱动继电器不代表负载已断电。",ink);
        snprintf(buf,sizeof(buf),"登记时长   %u 秒       触点   NC",a.command.seconds);
        label(p,26,361,695,buf,muted);
        return;
    }
    key(p,583,12,155,running?"停止并退出":"退出试验",try_close);
    box(p,26,84,712,1,rule);
    if(a.command.patterned())
        snprintf(buf,sizeof buf,"常开接线    开 %u 秒 / 停 %u 秒    ·    共 %u 次，累计开启 %u 秒",a.command.on_s,
                 a.command.off_s,a.command.starts(),a.command.active_seconds());
    else if(k<4) snprintf(buf,sizeof(buf),"%s     设定吸合 %u 秒",contacts[int(a.binding.contact)],a.command.seconds);
    else snprintf(buf,sizeof(buf),"PWM     设定 %u%%    /    %u 秒",a.command.duty,a.command.seconds);
    label(p,26,117,710,buf,muted);
    int di=a.input();
    if(di>=0) {
        snprintf(buf,sizeof(buf),"模拟 DI%d  ·  未知或%s阻止",di+1,
            a.binding.guard==Guard::d1_open || a.binding.guard==Guard::d2_open?"断开":"闭合");
        label(p,26,189,226,buf,ink,&hc16);
        const char *levels[]={"未知","闭合","断开"};
        for(int j=0;j<3;j++) key(p,256+128*j,165,120,levels[j],try_unknown+j,a.levels[di]==j-1);
    } else label(p,26,175,710,"未设置输入联锁",muted);
    bool recovered=a.stage==ActionTest::cut && a.allowed();
    const char *stage=recovered?"联锁已恢复":a.stage==ActionTest::cut?"联锁中止":
        a.stage==ActionTest::ended?"模拟完成":a.stage==ActionTest::stopped?"已手动停止":
        running?"手动推进":a.allowed()?"等待开始":"联锁阻止";
    if(running && a.command.patterned())
        snprintf(buf,sizeof buf,"第 %u 次    /    %s",a.elapsed/a.command.cycle()+1,a.duty()?"模拟吸合":"间歇停顿 · 无输出");
    else if(a.duty() && k>=4) snprintf(buf,sizeof(buf),"%s    /    占空比 %u%%",stage,a.duty());
    else snprintf(buf,sizeof(buf),"%s    /    %s",stage,a.duty()?"模拟吸合":"无输出");
    label(p,26,278,444,buf,!a.allowed()?danger:running?sky:ink,&hc20);
    snprintf(buf,sizeof(buf),"%u 秒  /  %u 秒",recovered?0:a.elapsed,a.command.seconds);
    label(p,478,278,259,buf,ink,&hc18,LV_TEXT_ALIGN_RIGHT);
    box(p,26,314,712,8,rule);
    if(a.elapsed && !recovered) {
        int w=712*a.elapsed/a.command.seconds;
        box(p,26,314,w?w:1,8,a.stage==ActionTest::cut?danger:sky);
    }
    if(running) {
        bool fast=a.elapsed+1<a.command.seconds;
        key(p,26,404,fast?142:316,fast?"推进 1 秒":"完成最后 1 秒",try_second);
        if(fast) key(p,180,404,162,"推进到结束",try_end);
        if(a.command.patterned()) {
            auto next=a.command.next_edge(a.elapsed)-a.elapsed;
            unsigned left=a.command.seconds-a.elapsed;
            snprintf(buf,sizeof buf,"%u 秒后%s",next>=left?left:next,next>=left?"结束":a.duty()?"进入停顿":"再次开启");
            label(p,26,361,450,buf,muted);
            if(next<left) key(p,534,337,204,"下一阶段",try_phase,false,sky);
        }
        auto stop=box(p,366,404,148,48,st.night?0x491923:0xffdce2,11,try_stop);
        label(stop,0,24,148,"停止模拟",ink,&hc18,LV_TEXT_ALIGN_CENTER);
        label(p,468,239,269,"模拟执行中",sky,&hc16,LV_TEXT_ALIGN_RIGHT);
    } else if(a.allowed()) {
        if(recovered) {
            snprintf(buf,sizeof(buf),"上次在第 %u 秒联锁中止",a.elapsed);
            label(p,26,428,454,buf,muted);
        }
        key(p,534,404,204,a.stage==ActionTest::idle?"开始模拟":"从头模拟",try_start,true);
    }
    else if(di>=0) {
        snprintf(buf,sizeof(buf),"将模拟 DI%d 设为%s后可开始",di+1,
            a.binding.guard==Guard::d1_open || a.binding.guard==Guard::d2_open?"闭合":"断开");
        label(p,26,428,705,buf,muted);
    }
}
