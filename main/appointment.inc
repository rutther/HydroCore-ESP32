// The date selector operates on site days. The stored day always remains UTC.
static tm site_date(int day) {
    time_t s=time_t(day)*86400;
    struct tm t{};
#ifdef _WIN32
    gmtime_s(&t,&s);
#else
    gmtime_r(&s,&t);
#endif
    return t;
}
static int site_day(const Plan &r,Zone z) {
    return int(r.once_day)+z.day_shift(r.minute);
}
static int first_of_month(int day) {return day+1-site_date(day).tm_mday;}
static int month_shift(int day,int n) {
    day=first_of_month(day);
    for(;n>0;--n) day=first_of_month(day+31);
    for(;n<0;++n) day=first_of_month(day-1);
    return day;
}
static bool invalid_time(const Plan &r) {
    auto &net=live->network;
    return r.once_day && (!net.synced || net.expired || !CalendarGuard::valid(r.appointment())
        || r.appointment()<=net.utc_ms/60000);
}
static int open_month;
static void appointment_picker(lv_obj_t *root) {
    auto m=modal(root,710,520);
    auto &r=st.draft.rules[st.item];
    tm first=site_date(open_month);
    char title[72];
    snprintf(title,sizeof(title),"选择日期   /   %s",zone_name());
    label(m,22,35,286,title,ink,&hc20);
    auto d=site_date(site_day(r,live->zone));
    char original[16]{};strftime(original,sizeof original,"%Y-%m-%d",&d);
    snprintf(title,sizeof title,"已选  %s",original);
    label(m,310,35,231,title,muted,&hc16);
    key(m,560,12,129,"取消",cancel_pick);
    strftime(title,sizeof(title),"%Y - %m",&first);
    label(m,260,101,190,title,ink,&hc20,LV_TEXT_ALIGN_CENTER);
    auto &net=live->network;
    int today=net.synced && !net.expired?int((net.utc_ms+live->zone.delta())/day_ms):19722;
    int current=first_of_month(today);
    if(first.tm_year>123 && month_shift(open_month,-12)>=current) key(m,22,77,109,"上年",date_prev,false,muted);
    if(open_month>current) key(m,139,77,110,"上月",less_pick,false,sky);
    if(first.tm_year<199 || (first.tm_year==199 && (first.tm_mon<11 || live->zone.minutes>0))) key(m,461,77,110,"下月",more_pick,false,sky);
    if(first.tm_year<199) key(m,579,77,110,"下年",date_next,false,muted);
    for(int j=0;j<7;j++) label(m,23+96*j,157,87,week_labels[j],muted,&hc16,LV_TEXT_ALIGN_CENTER);
    int count=month_shift(open_month,1)-open_month;
    for(int i=0;i<count;i++) {
        int cell=(first.tm_wday+6)%7+i;
        char day[16];snprintf(day,sizeof day,"%d",i+1);
        int x=23+96*(cell%7),y=183+54*(cell/7);
        auto when=1440LL*(open_month+i)+live->zone.local(r.minute)-live->zone.minutes;
        if(open_month+i>=today && CalendarGuard::valid(when)) {
            key(m,x,y,87,day,metric_id+i,site_day(r,live->zone)==open_month+i);
            if(open_month+i==today) box(m,x+30,y+40,27,3,sky,1);
        }
        else label(m,x,y+24,87,day,0x858585,&hc16,LV_TEXT_ALIGN_CENTER);
    }
}
static void appointment_event(int id,Plan &r) {
    if(id==cancel_pick) {st.picker=0;return;}
    if(id>=metric_id && id<metric_id+31) {
        int day=open_month+id-metric_id;
        if(day>=month_shift(open_month,1)) return;
        r.once_day=uint32_t(day-live->zone.day_shift(r.minute));
        st.picker=0;
        return;
    }
    int n=id==date_prev?-12:id==date_next?12:id==less_pick?-1:id==more_pick?1:0;
    auto next=month_shift(open_month,n);
    auto t=site_date(next);
    if(t.tm_year>=123 && t.tm_year<=200) open_month=next;
}
