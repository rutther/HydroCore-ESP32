enum { timing_open=8800,timing_relative,timing_wall,timing_cancel,timing_save };
static struct {
    SaveTiming submit;
    bool open,draft,pending,error;
} grid_ui{};
static void timing_button(lv_obj_t *root) {
    auto &t=live->timing;
    const bool bad=t.state==TimingState::failed || t.state==TimingState::damaged;
    auto b=box(root,340,62,218,48,button,11,timing_open);
    if(t.wall && !t.active && !bad) {
        label(b,12,13,175,"全机入库 · 暂按周期",sky,&hc16);
        label(b,12,34,175,"校时后自动对齐",muted,&hc16);
    } else label(b,12,24,182,bad?"全机入库 · 未确认":t.wall?"全机入库 · 时钟对齐":"全机入库 · 计划起算",bad?danger:sky,&hc16);
    for(int j=0;j<6;j++) box(b,190+j*2,21+(j<3?j:5-j)*2,3,3,ink,1);
}
static void timing_sheet(lv_obj_t *root) {
    auto p=modal(root,664,408);
    auto &t=live->timing;
    const bool repair=t.state==TimingState::failed || t.state==TimingState::damaged;
    label(p,26,36,306,"全机入库计时",ink,&hc20);
    label(p,340,36,298,"示例  ·  每 10 秒入库",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    for(int k=0;k<2;++k) {
        bool picked=grid_ui.draft==bool(k);
        auto row=box(p,24,62+k*109,616,98,button,12,grid_ui.pending?0:k?timing_wall:timing_relative);
        auto color=picked?sky:muted;
        auto dot=box(row,16,36,26,26,color,13);
        box(dot,3,3,20,20,button,10);
        if(picked) box(dot,7,7,12,12,color,6);
        const char *state=k==int(t.active)?"当前生效":
            picked && (grid_ui.draft!=t.wall || repair)?"待保存":k && t.wall?"待校时":"";
        label(row,56,*state?35:49,135,k?"按 UTC 对齐":"从计划生效起",picked?sky:ink);
        if(*state) label(row,56,65,135,state,picked && !grid_ui.error?sky:ink,&hc16);
        box(row,228,46,k?264:330,2,muted);
        for(int j=0;j<3;j++) {
            int x=228+165*j-(k && j?66:0);
            label(row,x-46,20,92,j?"入库":"起点",muted,&hc16,LV_TEXT_ALIGN_CENTER);
            box(row,x-5,41,12,12,j?color:ink,6);
            label(row,x-48,74,96,j==0?"14:03:04":k?(j==1?"14:03:10":"14:03:20"):(j==1?"14:03:14":"14:03:24"),
                  j?color:ink,&hc16,LV_TEXT_ALIGN_CENTER);
        }
    }
    bool ready=!grid_ui.pending && (grid_ui.draft!=t.wall || repair);
    bool unsynced=!live->network.synced || live->network.expired;
    const char *message=grid_ui.error?(t.active?"保存未确认，当前按时钟对齐，重启前请重试":"保存未确认，当前按计划计时，重启前请重试"):
        t.state==TimingState::damaged?"设置损坏，当前按计划计时":
        grid_ui.draft && unsynced?"暂按周期入库，在「设置 / 现场时间」校时后自动对齐":
        ready?"切换生效时立即结算本段已有读数":
        grid_ui.draft?"各仪表按 UTC 时间对齐":"各仪表从计划生效时开始计时";
    label(p,28,296,610,message,grid_ui.error || t.state==TimingState::damaged?danger:muted,&hc16);
    key(p,306,334,134,repair?"关闭":"取消",grid_ui.pending?0:timing_cancel);
    key(p,492,334,148,grid_ui.pending?"保存中":(grid_ui.error && grid_ui.draft==t.wanted)?"重试保存":"保存",ready?timing_save:0,ready,muted);
}
static void timing_action(int id) {
    if(grid_ui.pending) return;
    auto &t=live->timing;
    if(id==timing_open) {
        grid_ui.open=true;grid_ui.error=t.state==TimingState::failed;
        grid_ui.draft=grid_ui.error?t.wanted:t.wall;
    } else if(id==timing_cancel) grid_ui.open=false;
    else if(id==timing_relative || id==timing_wall) grid_ui.draft=id==timing_wall;
    else if(id==timing_save) {
        grid_ui.pending=grid_ui.submit && grid_ui.submit(grid_ui.draft);
        grid_ui.error=!grid_ui.pending;
    }
}
