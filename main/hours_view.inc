// Local minutes are edited as one temporary value. Only Apply changes the plan draft.
enum {hours_open=412,first_hour,first_min,last_hour,last_min,hours_clear,hours_all};
static_assert(hours_all<int(run_id));
static bool time_part(int id) {return id>=first_hour && id<=last_min;}
struct HoursText {
    char s[112]{};
    HoursText(Hours range,Zone zone) {
        if(!range.days) {strcpy(s,"工作时段   不限");return;}
        unsigned begin=zone.local(range.start),end=(begin+range.span)%1440;
        Plan local{};local.minute=range.start;local.weekdays=range.days==127?0:range.days;
        snprintf(s,sizeof(s),"%s  %02u:%02u – %s%02u:%02u",WeekText(local,zone).s,
            begin/60,begin%60,begin+range.span>=1440?"次日 ":"",end/60,end%60);
    }
};
struct HoursPicker {
    unsigned from,to;
    uint8_t days;
    bool remove;
    void begin(Hours h) {
        st.picker=hours_open;remove=false;
        from=h.days?live->zone.local(h.start):480;
        to=h.days?(from+h.span)%1440:1080;
        days=h.days?live->zone.local_days(h.days,h.start):127;
    }
    void part(int field,int value) {
        unsigned &t=field<=first_min?from:to;
        t=field==first_hour || field==last_hour ? value*60+t%60:t/60*60+value;
        st.picker=hours_open;
    }
    void event(int id,Plan &r) {
        if(id==cancel_pick) {st.picker=0;return;}
        if(id==hours_clear) {remove=!remove;return;}
        if(id==hours_all) {remove=false;days=127;}
        if(id>=weekday_id && id<weekday_id+7) {
            auto next=days^(1<<(id-weekday_id));
            if(next) days=uint8_t(next);
            else st.message="至少选择一个开始日";
        }
        if(time_part(id)) {st.picker=id;st.number_text[0]=0;}
        if(id==accept_pick) {
            if(remove) {r.hours={};st.picker=0;return;}
            auto start=uint16_t(live->zone.universal(from));
            r.hours={start,uint16_t(to>from?to-from:1440+to-from),live->zone.utc_days(days,start)};
            st.picker=0;
        }
    }
    void draw(lv_obj_t *root) const {
        auto p=modal(root,826,438);
        label(p,25,38,300,"工作时段",ink,&hc20);
        label(p,455,38,346,zone_name(),muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        box(p,25,70,776,1,rule);
        if(remove) {
            label(p,25,155,765,"不限工作时段",ink,&hc20);
            label(p,25,220,765,"每天全天均可触发。点应用后仍需保存计划。",muted);
        } else {
        Plan selected{};
        selected.weekdays=days==127?0:days;
        char summary[64];
        snprintf(summary,sizeof summary,"开始日    %s%s",__builtin_popcount(days)==1?"仅":"",WeekText(selected,Zone{}).s);
        label(p,25,106,575,summary,ink);
        for(int j=0;j<7;j++) key(p,25+j*112,138,104,week_labels[j],weekday_id+j,days&(1<<j));
        key(p,675,81,126,"全选",hours_all,false,sky);
        const unsigned pieces[]={from/60,from%60,to/60,to%60};
        for(int j=0;j<4;j++) {
            char b[16];snprintf(b,sizeof b,"%02u %s",pieces[j],j%2?"分":"时");
            key(p,j<2?115+127*j:555+127*(j-2),222,118,b,first_hour+j,false,sky);
        }
        label(p,25,246,88,"开始",muted);
        label(p,432,246,123,to<=from?"次日截止":"截止",muted);
        const auto span=60u*(to>from?to-from:1440+to-from);
        const auto &r=st.draft.rules[st.item];
        const auto estimate=first_cycle_seconds(st.draft,r);
        const bool short_time=estimate && estimate>=span;
        char note[156];
        snprintf(note,sizeof note,"时段 %s    /    %s %s",RestText(span).s,
                 r.trigger==Trigger::interval?"等待和执行":"采样和执行预计至少需",RestText(estimate).s);
        if(estimate) label(p,25,298,770,note,short_time?danger:ink,&hc16);
        bool invalid=r.mask && r.interval_s+r.sustain_s+Schedule(st.draft,r).total>=span;
        label(p,25,331,766,st.message?st.message:invalid?"请延长时段，须长于等待和整组执行的总时长":
            short_time?"按当前采样周期可能来不及完成，请延长时段或调整采样计划":
            from==to?"起止相同，持续 24 小时。截止时整组停止。":
            "剩余时段不够整组执行时不启动。截止时整组停止。",st.message || short_time || invalid?danger:muted,&hc16);
        }
        key(p,25,366,172,remove?"继续设时段":"设为不限时段",hours_clear,false,sky);
        if(!remove) label(p,211,390,260,"应用后仍需保存计划",muted,&hc16);
        key(p,478,366,150,"放弃修改",cancel_pick);
        key(p,641,366,160,"应用",accept_pick,true);
    }
};
static HoursPicker hours_picker{};
