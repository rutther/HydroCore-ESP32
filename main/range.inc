enum {custom_id=682,from_time,to_time,erase_time,apply_time,show_stats,flip_stats,clear_time,range_digit=700};
struct UserRange {
    char value[2][25];
    bool replace;
    int field,offset;
    const char *message;
};
static UserRange selected_range{};
static void iso_time(char (&value)[17],int64_t when) {
    time_t s=time_t((when+live->zone.delta())/1000);
    struct tm t{};
#ifdef _WIN32
    gmtime_s(&t,&s);
#else
    gmtime_r(&s,&t);
#endif
    strftime(value,sizeof(value),"%Y-%m-%d %H:%M",&t);
}
static void exact_time(char (&buf)[25],int64_t ms) {
    char date[17];iso_time(date,ms);
    snprintf(buf,sizeof buf,"%s:%02u.%03u",date,unsigned(ms/1000%60),unsigned(ms%1000));
}
// Accept minute or second input. Preserve the exact millisecond bounds on reopen.
static bool parse_bound(const char *s,int64_t &value) {
    size_t n=strlen(s);
    if(n!=16 && n!=19 && n!=23) return false;
    char minute[17]{};memcpy(minute,s,16);
    if(!minute_utc(minute,value)) return false;
    if(n==16) return true;
    if(s[16]!=':' || s[17]<'0' || s[17]>'5' || s[18]<'0' || s[18]>'9') return false;
    value+=1000*(10*(s[17]-'0')+s[18]-'0');
    if(n==19) return true;
    if(s[19]!='.') return false;
    for(int i=20,k=100;i<23;i++,k/=10) {
        if(s[i]<'0' || s[i]>'9') return false;
        value+=k*(s[i]-'0');
    }
    return true;
}
static void edit_range(lv_obj_t *root) {
    auto p=modal(root,802,410);
    auto &r=selected_range;
    char title[65];snprintf(title,sizeof(title),"自定义范围  ·  %s",zone_name());
    label(p,23,37,358,title,ink,&hc20);
    for(int i=0;i<2;i++) {
        label(p,23,93+i*104,366,i?"结束时间（不含）":"开始时间",muted,&hc16);
        key(p,23,113+i*104,360,r.value[i][0]?r.value[i]:"YYYY-MM-DD HH:MM:SS",from_time+i,r.field==i);
    }
    if(r.message) label(p,23,299,377,r.message,danger,&hc16);
    key(p,23,337,139,"取消",close_menu);
    key(p,178,337,205,"应用时段",apply_time,true);
    box(p,407,24,1,360,rule);
    for(int i=0;i<9;i++) {
        char c[2]={char('1'+i),0};
        key(p,434+117*(i%3),47+67*(i/3),108,c,range_digit+i+1);
    }
    key(p,434,248,108,"清空",clear_time);
    key(p,551,248,108,"0",range_digit);
    key(p,668,248,108,"退格",erase_time);
    label(p,435,359,340,"秒数可省略",muted,&hc16,LV_TEXT_ALIGN_CENTER);
}
static void stats_panel(lv_obj_t *root) {
    auto p=modal(root,970,505);
    auto t=timebar.result;
    label(p,23,36,148,"区间统计",ink,&hc20);
    key(p,813,13,134,"关闭",close_menu);
    if(!t || !t->ok) {label(p,23,110,648,"暂无统计数据",muted);return;}
    char a[25],b[25],buf[158];
    exact_time(a,t->query.range.from_ms);exact_time(b,t->query.range.until_ms);
    snprintf(buf,sizeof(buf),"%s 至 %s  %s（不含结束）",a,b,zone_name());
    label(p,173,36,632,buf,muted,&hc16);
    const char *header[]={"有效样本","最小值","平均值","最大值","采集错误"};
    label(p,23,94,225,"测点 / 地址",muted,&hc16);
    for(int j=0;j<5;j++) label(p,241+141*j,94,138,header[j],muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    int offset=selected_range.offset;
    for(int k=0;k<5 && offset+k<st.nvisible;k++) {
        int i=series_for(t->query,st.visible[k+offset]);
        if(i<0) continue;
        auto &s=t->stats[i];auto &key=t->query.keys[i];auto &f=lookup(key.protocol)->field[key.metric];
        int y=148+k*59;
        snprintf(buf,sizeof(buf),"%s / %u  %s",f.title,key.address,f.unit);
        label(p,23,y,225,buf,line_color(k+offset),&hc16);
        for(int j=0;j<5;j++) {
            if(j==0 || j==4) snprintf(buf,sizeof(buf),"%llu",(unsigned long long)(j?s.errors:s.count));
            else if(s.count) snprintf(buf,sizeof(buf),"%.6g",j==1?double(s.minimum):j==2?s.sum/s.count:double(s.maximum));
            else strcpy(buf,"—");
            label(p,241+141*j,y,138,buf,j==4 && s.errors?danger:ink,&hc16,LV_TEXT_ALIGN_RIGHT);
        }
    }
    if(t->estimated || t->report.corrupt || t->report.undated) {
        buf[0]=0;
        if(t->report.corrupt) snprintf(buf,sizeof(buf),"未读出 %lu    ",(unsigned long)t->report.corrupt);
        if(t->report.undated) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"未校时 %lu    ",(unsigned long)t->report.undated);
        if(t->estimated) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"%lu 条采样记录使用推算时间",(unsigned long)t->estimated);
        label(p,23,456,639,buf,t->report.corrupt || t->estimated?danger:muted,&hc16);
    }
    if(st.nvisible>5) key(p,785,432,162,offset?"上一页":"下一页",flip_stats);
}
static void range_event(int id) {
    auto &r=selected_range;
    auto &u=timebar;
    r.message=nullptr;
    if(id==show_stats) {r.offset=0;u.popup=show_stats;return;}
    if(id==flip_stats) {r.offset=r.offset?0:5;return;}
    if(id==custom_id) {
        u.popup=id;r={};
        auto end=u.recheck.until_ms?u.recheck.until_ms:u.result && u.result->ok?u.result->query.range.until_ms:
                 u.until?u.until+1:live->network.utc_ms+1;
        exact_time(r.value[0],end-(u.span?u.span:hour_ms));
        exact_time(r.value[1],end);
        r.replace=true;
        return;
    }
    if(id==from_time || id==to_time) {r.field=id-from_time;r.replace=true;return;}
    if(id==apply_time) {
        r.replace=true;
        int64_t start,end;
        if(!parse_bound(r.value[0],start) || !parse_bound(r.value[1],end)) {r.message="请检查日期和时间";return;}
        start-=live->zone.delta();end-=live->zone.delta();
        if(start>end) {r.message="结束时间早于开始时间";return;}
        auto now=live->network.utc_ms;
        if(end>now+1) {r.message="结束时间晚于设备时钟";return;}
        --end; // Internal chart stores the inclusive right edge.
        if(end-start+1<20000) {r.message="请至少选择 20 秒";return;}
        if(end-start+1>1095*day_ms) {r.message="所选范围超过 1095 天";return;}
        u.span=end-start+1;u.until=end;u.popup=0;
        if(u.frequency && interval(u.span,steps[u.frequency])!=steps[u.frequency]) u.frequency=0;
        query_again();return;
    }
    char *text=r.value[r.field];
    int n=int(strlen(text));
    if(id==clear_time) n=0;
    else if(id==erase_time) {
        if(n) --n;
        if(n && strchr("- :.",text[n-1])) --n;
    } else if(id>=range_digit && id<range_digit+10) {
        if(r.replace || n==23) n=0;
        if(n==10) text[n++]=' ';
        if(n==13 || n==16) text[n++]=':';
        if(n==19) text[n++]='.';
        if(n==4 || n==7) text[n++]='-';
        text[n++]=char('0'+id-range_digit);
    }
    r.replace=false;text[n]=0;
}
