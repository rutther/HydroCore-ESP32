enum {time_menu=630,chart_menu,close_menu,live_time,select_span,play_span,export_span,leave_span,show_legend,stat_id=640,preset_id=650,frequency_id=669,full_chart=680,chart_download,playback=690};
static const int64_t spans[]={hour_ms,3*hour_ms,6*hour_ms,12*hour_ms,day_ms,7*day_ms,30*day_ms,90*day_ms,180*day_ms,365*day_ms,1095*day_ms};
static const char *span_names[]={"1 小时","3 小时","6 小时","12 小时","24 小时","7 天","30 天","90 天","180 天","1 年","3 年"};
static const char *mode_names[]={"平均值","最小值","最大值","末值"};
static constexpr int64_t steps[]={0,10000,30000,60000,180000,300000,600000,900000,1800000,hour_ms,day_ms};
static const char *step_names[]={"自动","10 秒","30 秒","1 分钟","3 分钟","5 分钟","10 分钟","15 分钟","30 分钟","1 小时","1 天"};
static constexpr int nsteps=sizeof(steps)/sizeof(steps[0]);
static_assert(frequency_id+nsteps<=full_chart && sizeof(step_names)/sizeof(*step_names)==nsteps);
struct Timeline {
    QueryRequest request;
    Query requested;
    Trend *result;
    int popup,frequency;
    Statistic mode;
    int64_t span,until,queried;
    bool pending,full;
    uint32_t ticket,revision;
    int start_x;
    int64_t cursor;
    bool cursor_labels;
    int64_t next_try;
    Span recheck;
    bool delivered;
    int separation,anchor,track,spread,width;
    axis::Window pinch_origin;
    bool pinching;
    // A negative timestamp is a valid tap on the pre-boot part of the live axis.
    static constexpr int64_t unset=INT64_MIN;
    int64_t probe_ms=unset,probe_span=0;
    bool probing() const {return probe_ms!=unset;}
};
static Timeline timebar{};
static int64_t duration() {
    return timebar.probing()?timebar.probe_span:live_duration();
}
static Projection *projection;
static lv_obj_t *ordinate[3];
static uint32_t line_color(int k) {
    return colors[focus_set.slot(st.visible[k])];
}
static void scale_values(int k,double lo,double hi) {
    if(st.nvisible!=1) return;
    char b[36];
    for(int j=0;j<3;j++) {
        if(hi<lo || (hi==lo && j!=1)) b[0]=0;
        else for(int digits=5;digits>=2;--digits) {
            snprintf(b,sizeof(b),"%.*g",digits,hi-j*(hi-lo)/2);
            if(fits(b,&hc16,86)) break;
        }
        text(ordinate[j],b,line_color(k));
    }
}
static void duration_label(int64_t ms,char *out,size_t n) {
    int secs=int(ms/1000);
    int base=secs>=86400?86400:secs>=3600?3600:secs>=60?60:1;
    snprintf(out,n,"%d %s",secs/base,base==86400?"天":base==3600?"小时":base==60?"分钟":"秒");
}
static lv_obj_t *modal(lv_obj_t *,int,int);
static void query_again() {
    auto &u=timebar;
    u.recheck={};u.delivered=false;
    if(u.pending && u.request) {
        Query stop{};
        stop.ticket=u.ticket+1;
        u.request(stop);
    }
    u.probe_ms=Timeline::unset;u.pinching=false;u.pending=false;u.result=nullptr;u.queried=0;u.cursor=-1;u.next_try=0;
    ++u.ticket;
}
static Key metric_key(int id) {
    const auto &s=live->config.sensors[id/width];
    return {s.address,s.protocol,uint8_t(id%width)};
}
static int series_for(const Query &q,int id) {
    const auto key=metric_key(id);
    for(int i=0;i<q.n;i++) {
        auto &k=q.keys[i];
        if(k.address==key.address && k.protocol==key.protocol && k.metric==key.metric) return i;
    }
    return -1;
}
static bool plotted(const Trend &t) {
    for(int k=0;k<st.nvisible;k++) {
        int i=series_for(t.query,st.visible[k]);
        if(i>=0 && t.high[i]>=t.low[i]) return true;
    }
    return false;
}
static bool has_failures(const Trend &t) {
    for(int k=0;k<st.nvisible;k++) {
        int i=series_for(t.query,st.visible[k]);
        if(i>=0 && t.stats[i].errors) return true;
    }
    return false;
}
// A card can need history without contributing a line, a scale or a statistic to the chart.
static bool covers_dashboard(const Query &q,const int *list,int n) {
    for(int k=0;k<st.nvisible;k++) if(series_for(q,st.visible[k])<0) return false;
    for(int j=st.offset;j<n && j<st.offset+card_rows;j++) if(series_for(q,list[j])<0) return false;
    return true;
}
static void seek() {
    auto &u=timebar;
    if(u.recheck.until_ms || live->reader!=ReadHealth::ready) return;
    if((u.popup && (u.popup!=chart_download || u.result || live->download.paused())) || u.pinching || !u.span || !u.request || !live->storage || !live->network.synced) return;
    int list[slots*width];
    int n=ids(list);
    if(!n) return;
    if(st.offset>=n) st.offset=0;
    if((u.pending || u.result) && !covers_dashboard(u.requested,list,n)) {
        auto cursor=u.cursor;
        if(cursor>=0) u.until=u.requested.range.until_ms-1;
        query_again();
        u.cursor=cursor;
    }
    if((u.cursor>=0 && u.result) || u.pending) return;
    auto now=live->network.utc_ms;
    int64_t step=interval(u.span,steps[u.frequency]);
    auto until=u.until?u.until:now;
    // Closed timestamp at the right edge, including a window that just completed.
    if(u.queried && (u.until || (until>=u.queried && until-u.queried<step))) return;
    if(live->now<u.next_try) return;
    Query q{};
    q.mode=u.mode;q.ticket=++u.ticket;q.step=step;
    q.range={until-u.span+1,until+1};
    for(int k=0;k<st.nvisible;k++) q.keys[q.n++]=metric_key(st.visible[k]);
    // Small installations can flip pages without another SD scan.
    int start=n<=max_series?0:st.offset;
    int end=n<=max_series?n:st.offset+card_rows;
    for(int j=start;j<n && j<end;j++)
        if(selected(list[j])<0) q.keys[q.n++]=metric_key(list[j]);
    u.requested=q;u.revision=live->chart_revision;
    u.pending=u.request(q);u.queried=u.pending?until:0;
    u.next_try=live->now+3000;
}
static void stamp(int64_t ms,int64_t span,char *buf,size_t n) {
    time_t s=time_t((ms+live->zone.delta())/1000);
    struct tm tm{};
#ifdef _WIN32
    gmtime_s(&tm,&s);
#else
    gmtime_r(&s,&tm);
#endif
    strftime(buf,n,span>180*day_ms?"%Y-%m-%d":span>=7*day_ms?"%m-%d":span>=day_ms?"%m-%d %H:%M":span<10*60000?"%H:%M:%S":"%H:%M",&tm);
}
#include "chart_selection.inc"
[[gnu::noinline]] static void chart_touch(lv_event_t *e) {
    auto dev=lv_indev_active();if(!dev) return;
    lv_point_t pt;lv_indev_get_point(dev,&pt);
    auto &u=timebar;
    if(band.active) {band_touch(lv_event_get_code(e),pt.x,pt.y);return;}
    if(lv_event_get_code(e)==LV_EVENT_PRESSED) {u.start_x=pt.x;return;}
    if(u.pinching) return;
    int dx=pt.x-u.start_x;
    if(!st.nvisible) return;
    int width_px=lv_obj_get_width(canvas)-1-2*chart::Bounds::inset;
    const auto now=live->network.utc_ms;
    if(abs(dx)>16) {
        if(!live->storage || !live->network.synced) {
            if(!u.span) {
                st.message=!live->storage?"历史记录需要 SD 卡":"请先校时再查历史";
                st.dirty=true;
            }
            return;
        }
        auto span=u.span?u.span:duration();
        if(span>1095*day_ms) span=1095*day_ms;
        auto prior=u.until?u.until:u.result?u.result->query.range.until_ms-1:now;
        auto end=prior-dx*span/width_px;
        if(end<=span) return;
        if(!u.span) u.frequency=0;
        u.until=end>=now?now:end;
        u.span=span;
        st.message=nullptr;
        query_again();st.dirty=true;
        return;
    }
    if(!u.span) {
        lv_area_t a;lv_obj_get_coords(canvas,&a);
        int x=pt.x-a.x1-6;
        if(x<0) x=0;
        if(x>width_px) x=width_px;
        auto span=duration();
        auto at=live->now-(width_px-x)*span/width_px;
        u.probe_span=span;
        u.probe_ms=u.probing() && llabs(at-u.probe_ms)<=span*16/width_px?Timeline::unset:at;
        st.message=nullptr;st.dirty=true;
        return;
    }
    if(u.result && u.result->ok && u.result->size>0) {
        lv_area_t a;lv_obj_get_coords(canvas,&a);
        if(u.pending || !plotted(*u.result)) return;
        int k=chart::pick(u.span,u.result->query.step,pt.x-a.x1-chart::Bounds::inset,width_px,int(u.cursor),[&](int j){
            if(j>=u.result->size) return false;
            for(int m=0;m<st.nvisible;++m) {
                int i=series_for(u.result->query,st.visible[m]);
                if(i>=0 && isfinite(u.result->values[i][j])) return true;
            }
            return false;
        });
        if(k < -1 || k>=u.result->size) return;
        u.until=u.result->query.range.until_ms-1;
        // A move within an already pinned query changes neither the layout
        // nor the scale. Keep entire line endpoints in the LVGL clip area.
        // Retain a full rebuild on entry, exit or any other layout change.
#if !defined(HC_PROFILE_REBUILD)
        if(!st.dirty && !u.popup && u.cursor>=0 && u.cursor<u.result->size && k>=0) {
            lv_obj_invalidate(canvas);
            u.cursor=k;u.cursor_labels=true;
            return;
        }
#endif
        u.cursor=k;st.dirty=true;
    }
}
#include "range.inc"
#include "chart_export.inc"
static void chart_controls(lv_obj_t *root) {
    auto &u=timebar;
    if(u.popup==show_legend && !u.full && st.nvisible) {
        // Overlay summoned explicitly from the left heading, never a
        // second permanent legend and never an additional history query.
        bool split=st.nvisible>5;
        int w=split?902:634;
        auto p=modal(root,w,split?101+((st.nvisible+1)/2)*82:101+st.nvisible*68);
        label(p,26,40,154,reading_title,ink,&hc20);
        if(u.cursor>=0 && runtime)
            legend_stamp=label(p,164,40,w-336,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        key(p,w-163,15,136,"关闭",close_menu);
        for(int i=0;i<st.nvisible;i++) {
            auto k=metric_key(st.visible[i]);
            int x=split?24+432*(i%2):24,y=split?82+(i/2)*82:82+i*68;
            auto lane=box(p,x,y,split?420:586,split?72:60,panel);
            plate::edge(lane,line_color(i));
            label(lane,19,split?22:30,165,point_title(k.protocol,k.metric),line_color(i));
            char addr[30];snprintf(addr,sizeof addr,"地址 %u",k.address);
            label(lane,split?19:195,split?49:30,165,addr,muted,&hc16);
            overview[i]=label(lane,split?191:356,split?36:30,210,"",ink,&hc20,LV_TEXT_ALIGN_RIGHT);
        }
        return;
    }
    if(u.popup==show_legend) {
        int h=110+((st.nvisible+1)/2)*62;
        auto p=modal(root,730,h);
        label(p,26,39,301,"曲线图例",ink,&hc20);
        key(p,568,15,136,"关闭",close_menu);
        for(int i=0;i<st.nvisible;i++) {
            auto k=metric_key(st.visible[i]);
            auto &m=lookup(k.protocol)->field[k.metric];
            int x=25+344*(i%2),y=107+(i/2)*62;
            box(p,x,y-3,30,6,line_color(i),3);
            label(p,x+43,y,100,point_title(k.protocol,k.metric),ink,&hc18);
            char addr[30];snprintf(addr,sizeof addr,"地址 %u",k.address);
            label(p,x+143,y,93,addr,muted,&hc16);
            label(p,x+236,y,102,m.unit,muted,&hc16);
        }
        return;
    }
    if(u.popup==chart_download) {export_panel(root);return;}
    if(u.popup==show_stats) {stats_panel(root);return;}
    if(u.popup==custom_id) {edit_range(root);return;}
    if(u.popup==time_menu) {
        auto p=modal(root,616,380);
        label(p,24,41,210,"时间范围",ink,&hc20);
        if(live->network.synced && live->storage) key(p,248,16,190,"自定义",custom_id,false,sky);
        key(p,454,16,139,"关闭",close_menu);
        if(!chart_file_ui.editing) key(p,24,87,181,"实时",live_time,!u.span);
        for(int i=0;i<11;i++)
            key(p,24+194*((i+1)%3),87+66*((i+1)/3),181,span_names[i],preset_id+i,u.span==spans[i]);
    } else if(u.popup==chart_menu) {
        auto p=modal(root,600,u.span?442:178);
        label(p,24,40,342,"图表显示",ink,&hc20);
        key(p,443,16,134,"关闭",close_menu);
        if(u.span) {
            char step[28],hint[96];
            duration_label(interval(u.span,steps[u.frequency]),step,sizeof(step));
            snprintf(hint,sizeof(hint),"汇总间隔    %s%s",u.frequency?"":"自动 · ",step);
            label(p,24,97,468,hint,muted,&hc16);
            if(st.nvisible && u.result && u.result->ok) key(p,258,16,171,"区间统计",show_stats,false,sky);
            int allowed[nsteps]{},n=0;
            for(int i=0;i<nsteps;i++)
                if(!i || interval(u.span,steps[i])==steps[i]) allowed[n++]=i;
            // More than 24 hours excludes 10 s. At most ten options fit any span.
            const int columns=n>5?(n+1)/2:n;
            int pitch=562/(columns<3?3:columns);
            for(int j=0;j<n;j++) {
                int i=allowed[j];
                key(p,24+pitch*(j%columns),121+(j/columns)*57,pitch-8,step_names[i],frequency_id+i,u.frequency==i);
            }
            for(int i=0;i<4;i++) key(p,24+140*i,255,132,mode_names[i],stat_id+i,u.mode==Statistic(i));
        } else {
            plate::with_icon(key(p,24,98,173,live->download.paused()?"导出已暂停":"数据导出",chart_download,false,live->download.paused()?danger:sky),plate::export_data);
            plate::with_icon(key(p,211,98,171,"全屏",full_chart),plate::expand);
            plate::with_icon(key(p,396,98,180,"选择时段",time_menu),plate::clock);
            return;
        }
        plate::with_icon(key(p,24,360,173,live->download.paused()?"导出已暂停":"数据导出",chart_download,false,live->download.paused()?danger:sky),plate::export_data);
        plate::with_icon(key(p,211,360,171,u.full?"退出全屏":"全屏",full_chart),plate::expand);
        plate::with_icon(key(p,396,360,180,"回到实时",live_time),plate::clock);
    }
}
static void chart_action(int id) {
    auto &u=timebar;
    auto &e=chart_file_ui;
    if(e.editing && (id==close_menu || id==live_time)) {
        e.editing=false;u.popup=chart_download;return;
    }
    if(e.editing && (id==apply_time || (id>=preset_id && id<preset_id+11))) {
        e.editing=false;
        chart_action(id);
        if(u.popup==custom_id) e.editing=true;
        else {u.popup=chart_download;e.pending=0;e.message=nullptr;}
        return;
    }
    if((id>=custom_id && id<=clear_time) || (id>=range_digit && id<range_digit+10)) {range_event(id);return;}
    if(id==playback) {
        if(u.cursor>=0) {u.cursor=-1;st.dirty=true;return;}
        if(u.span || u.probing()) return;
        id=preset_id;
    }
    if(id==close_menu) {u.popup=0;return;}
    if(id==chart_menu || id==time_menu || id==show_legend) {u.popup=id;return;}
    u.popup=0;
    if(id>=select_span && id<=leave_span) {
        if(((id==play_span || id==export_span) && live->reader!=ReadHealth::ready) ||
           (id==export_span && !live->download.accepts_copy())) {
            st.dirty=true;return;
        }
        if(id==export_span && band.ready) e={};
        if(band_event(id)) export_event(chart_download);
        return;
    }
    if(id==full_chart) {u.full=!u.full;return;}
    if(id==chart_download || (id>=chart_summary && id<=chart_reload)) {u.popup=chart_download;export_event(id);return;}
    if(id==live_time) {u.span=0;u.until=0;u.frequency=0;}
    if(id>=preset_id && id<preset_id+11) {
        u.span=spans[id-preset_id];u.until=0;
        if(u.frequency && steps[u.frequency]!=interval(u.span,steps[u.frequency])) u.frequency=0;
    }
    if(id>=stat_id && id<stat_id+4) {
        u.mode=Statistic(id-stat_id);
        if(!u.pending && u.result && u.result->select(u.mode)) {
            if(projection) projection->w=0;
            return;
        }
    }
    if(id>=frequency_id && id<frequency_id+nsteps) u.frequency=id-frequency_id;
    query_again();
}
[[gnu::noinline]] static void draw_history(lv_layer_t *layer,lv_area_t a) {
    auto &u=timebar;
    if(!st.nvisible || !u.result || !u.result->ok) return;
    auto &t=*u.result;
    lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);
    line.width=2;
    ChartBatch batch{layer};
    constexpr int inset=chart::Bounds::inset;
    int w=a.x2-a.x1-2*inset,h=a.y2-a.y1-2*inset;
    int8_t series[max_lines];
    for(int k=0;k<st.nvisible;k++) series[k]=series_for(t.query,st.visible[k]);
    if(projection) {
        projection->prepare(t,w,h);
        uint16_t keep=0;
        for(int k=0;k<st.nvisible;k++) if(series[k]>=0) keep|=uint16_t(1u<<series[k]);
        projection->show(t,keep);
    }
    int ox=a.x1+inset,oy=a.y1+inset;
    int top=layer->_clip_area.y1-oy-4,bottom=layer->_clip_area.y2-oy+4;
    for(int k=0;k<st.nvisible;k++) {
        int i=series[k];
        if(i<0) continue;
        line.color=lv_color_hex(line_color(k));
        trace_columns(t,i,projection,w,h,top,bottom,
            [&](int x1,int y1,int x2,int y2){
                line.p1.x=ox+x1;line.p1.y=oy+y1;
                line.p2.x=ox+x2;line.p2.y=oy+y2;
                batch.segment(line);
            },[&](int x,int y){
                batch.marker(line.color,ox+x,oy+y);
            });
    }
    if(u.cursor>=0 && u.cursor<t.size) {
        int x=ox+Projection::column(t.query,int(u.cursor),w);
        line.color=lv_color_hex(probe_ink);line.width=2;
        line.p1.x=line.p2.x=x;line.p1.y=a.y1;line.p2.y=a.y2;
        batch.segment(line);
        for(int k=0;k<st.nvisible;k++) {
            int i=series[k];
            if(i<0) continue;
            double v=t.values[i][u.cursor],lo=t.low[i],hi=t.high[i];
            if(!isfinite(v)) continue;
            int y=oy+(hi>lo?int(h*(hi-v)/(hi-lo)):h/2);
            lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.radius=6;
            d.bg_color=lv_color_hex(line_color(k));
            d.border_width=2;d.border_color=lv_color_hex(bg);
            lv_area_t dot{x-6,y-6,x+6,y+6};batch.point(d,dot);
        }
    }
}
// The right label is the interval boundary, not the last sample.
static void cursor_stamp(int64_t ms,const char *fmt,char *dst,size_t cap) {
    time_t s=time_t((ms+live->zone.delta()+500)/1000);
    struct tm tm{};
#ifdef _WIN32
    gmtime_s(&tm,&s);
#else
    gmtime_r(&s,&tm);
#endif
    strftime(dst,cap,fmt,&tm);
}
static void history_labels(bool frozen_status) {
    char buf[120];auto &u=timebar;
    auto *t=u.result;
    if(!t || !t->ok) return;
    for(int j=0;j<4;j++) {
        auto at=t->query.range.from_ms+u.span*j/3;
        if(u.span<day_ms && (u.span%180000 || t->query.range.from_ms%60000>=1000))
            stamp(at,1,buf,sizeof(buf));
        else stamp(at,u.span,buf,sizeof(buf));
        text(ticks[j],buf,muted);
    }
    if(st.nvisible==1) {
        int i=series_for(t->query,st.visible[0]);
        if(i>=0) scale_values(0,t->low[i],t->high[i]);
    }
    if(band.active) return;
    char date[40]{},step[28];
    auto end=t->query.range.until_ms;
    if(u.cursor>=0) {
        auto from=t->query.range.from_ms+u.cursor*t->query.step;
        auto to=end-from<t->query.step?end:from+t->query.step;
        char first[32],last[32];
        bool same=(from+live->zone.delta()+500)/day_ms==(to+live->zone.delta()+500)/day_ms;
        cursor_stamp(from,same?"%Y-%m-%d %H:%M:%S":"%m-%d %H:%M:%S",first,sizeof first);
        cursor_stamp(to,same?"%H:%M:%S":"%m-%d %H:%M:%S",last,sizeof last);
        snprintf(buf,sizeof buf,"%s–%s %s",first,last,zone_name());
        if(!fits(buf,&hc16,270)) {
            cursor_stamp(from,"%m-%d %H:%M:%S",first,sizeof first);
            cursor_stamp(to,"%H:%M:%S",last,sizeof last);
            snprintf(buf,sizeof buf,"%s–%s %s",first,last,zone_name());
        }
    } else {
        stamp(end-1,365*day_ms,date,sizeof(date));
        snprintf(buf,sizeof buf,"%s %s",date,zone_name());
    }
    duration_label(t->query.step,step,sizeof(step));
    text(runtime,buf,muted);
    if(legend_stamp) text(legend_stamp,buf,muted);
    snprintf(buf,sizeof buf,"%s%d 条%s  每点 %s%s",t->estimated?"含推算时间  ":"",
        st.nvisible,st.nvisible>1?" · 独立刻度":"曲线",step,mode_names[int(u.mode)]);
    if(!fits(buf,&hc16,270))
        snprintf(buf,sizeof buf,"%s%s每点 %s%s",t->estimated?"含推算时间  ":"",st.nvisible>1?"独立刻度  ":"",step,mode_names[int(u.mode)]);
    text(chart_detail,buf,t->estimated?danger:muted);
    if(st.message) text(chart_detail,st.message,danger);
    if(live->reader!=ReadHealth::ready) {
        if(!frozen_status) {
            snprintf(buf,sizeof buf,"%s%s%s",t->estimated?"含推算 · ":"",st.nvisible>1?"独立刻度 · ":"",
                     live->reader==ReadHealth::recovering?"自动恢复中":"图表已暂停");
            text(chart_detail,buf,danger);
        }
    }

}
