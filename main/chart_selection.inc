// Entering selection is explicit. A normal one-finger drag remains pan.
struct SelectionBand {
    bool active,down,travelled,ready,short_run;
    int anchor,pixel,first,last,handle,opposite;
    int64_t original_end,original_span;int original_frequency;
    int64_t span,until,cursor;
    int frequency;
    Statistic mode;
    Span range;
};
static SelectionBand band{},export_origin{},drag_origin{};
static FileState band_job_state;
static bool band_finishing;
static bool pending_receipt();
static void exact_time(char (&buf)[25],int64_t ms);
static void band_header(lv_obj_t *root) {
    key(root,870,4,134,"取消选区",leave_span);
    if(live->simulated) label(root,20,28,95,"离线模拟",sky,&hc16);
    if(!band.ready || !timebar.result || !timebar.result->ok) {
        label(root,132,28,669,band.short_run?"请至少选中两个时段":"在图内横向拖选，至少两个时段",band.short_run?danger:ink,&hc18);
        return;
    }
    char a[25],b[25],line[126];
    exact_time(a,band.range.from_ms);exact_time(b,band.range.until_ms);
    bool same=!strncmp(a,b,10);
    snprintf(line,sizeof line,"%s   至   %s",a,same?b+11:b);
    label(root,110,17,468,line,ink,&hc16);
    int seconds=int((band.range.until_ms-band.range.from_ms)/1000);
    char length[48];
    if(seconds<60) snprintf(length,sizeof length,"%d秒",seconds);
    else if(seconds>=86400) snprintf(length,sizeof length,"%d天 %d时 %d分",seconds/86400,seconds/3600%24,seconds/60%60);
    else if(seconds>=3600) snprintf(length,sizeof length,"%d时 %d分 %d秒",seconds/3600,seconds/60%60,seconds%60);
    else snprintf(length,sizeof length,"%d分 %d秒",seconds/60,seconds%60);
    snprintf(line,sizeof line,"%s    ·    已选 %s    ·    每条曲线 %d 段",zone_name(),length,band.last-band.first+1);
    label(root,110,39,460,line,muted,&hc16);
    if(live->reader!=ReadHealth::ready) {
        if(live->download.paused()) {
            label(root,578,28,144,live->reader==ReadHealth::unresolved?"读取暂停":"读取恢复中",danger,&hc16,LV_TEXT_ALIGN_CENTER);
            key(root,727,4,135,"导出暂停详情",chart_download,false,sky);
        } else label(root,585,28,277,read_issue(),live->reader==ReadHealth::unresolved?danger:muted,&hc16,LV_TEXT_ALIGN_CENTER);
        return;
    }
    key(root,585,4,135,"放大选区",play_span);
    if(live->download.state==FileState::writing && !live->download.finishing) label(root,728,28,131,"导出中",muted,&hc16,LV_TEXT_ALIGN_CENTER);
    else if(live->download.paused()) key(root,727,4,135,"查看暂停原因",chart_download,false,sky);
    else if(live->download.state==FileState::writing || pending_receipt())
        key(root,727,4,135,live->download.state==FileState::writing?"核验进度":"查看结果",chart_download,false,sky);
    else key(root,727,4,135,"导出选区",export_span,true);
}
static int band_x(int64_t ms,int width) {
    auto &q=timebar.result->query;
    return int((ms-q.range.from_ms)*width/timebar.span);
}
static void band_touch(lv_event_code_t code,int x,int y) {
    auto &u=timebar;
    if(u.pending || !u.result || !u.result->ok || (!plotted(*u.result) && !has_failures(*u.result)) || u.pinching) return;
    lv_area_t a;lv_obj_get_coords(canvas,&a);
    int w=a.x2-a.x1-2*chart::Bounds::inset;
    auto &q=u.result->query;
    x-=a.x1+chart::Bounds::inset;
    if(x<0) x=0;
    if(x>w) x=w;
    if(code==LV_EVENT_PRESSED) {
        drag_origin=band;
        band.anchor=x;band.down=true;band.travelled=false;band.handle=0;
        if(band.ready) {
            int start=band_x(band.range.from_ms,w),end=band_x(band.range.until_ms,w);
            int left=abs(x-start),right=abs(x-end);
            int dy=y-(a.y1+a.y2)/2;
            if(left<=24 || right<=24 || (abs(dy)<=64 && (left<=36 || right<=36))) {
                bool staggered=end-start<44;
                if(staggered && abs(dy+37)<=24 && left<=36) band.handle=-1;
                else if(staggered && abs(dy-37)<=24 && right<=36) band.handle=1;
                else band.handle=left<right?-1:1;
                band.opposite=band.handle<0?band.last:band.first;
            }
        }
        return;
    }
    if(!band.down) return;
    if(abs(x-band.anchor)>=2) band.travelled=true;
    if(band.travelled) {
        int lo=x<band.anchor?x:band.anchor,hi=x<band.anchor?band.anchor:x;
        int i=chart::edge(u.span,q.step,band.handle?x:lo,w,false);
        int j=chart::edge(u.span,q.step,band.handle?x:hi,w,true);
        if(i<0 || j<0) {band.down=false;return;}
        if(band.handle) {
            // The handle is on a bin boundary. Keep the grab offset and
            // snap the displacement, not the finger, to the nearest edge.
            auto delta=int64_t(x-band.anchor)*u.span;
            auto pitch=q.step*w;
            int units=int((delta>=0?delta+pitch/2:delta-pitch/2)/pitch);
            int original=band.handle<0?drag_origin.first:drag_origin.last;
            int target=original+units;
            if(target<0) target=0;
            if(target>=u.result->size) target=u.result->size-1;
            if(band.handle<0) {
                i=target<band.opposite?target:band.opposite-1;
                j=band.opposite;
            } else {
                i=band.opposite;
                j=target>band.opposite?target:band.opposite+1;
            }
        }
        band.first=i;band.last=j;
        auto end=q.range.from_ms+(band.last+1)*q.step;
        band.range={q.range.from_ms+band.first*q.step,end<q.range.until_ms?end:q.range.until_ms};
        band.short_run=band.first==band.last;
        band.ready=!band.short_run;
        if(x!=band.pixel || code==LV_EVENT_RELEASED) lv_obj_invalidate(canvas);
        band.pixel=x;
    }
    if(code==LV_EVENT_RELEASED) {
        band.down=false;
        if(band.travelled) st.dirty=true;
    }
}
[[gnu::noinline]] static void draw_band(lv_layer_t *layer,lv_area_t a) {
    if(!timebar.result || (!band.ready && !(band.travelled && band.down))) return;
    int w=a.x2-a.x1-2*chart::Bounds::inset;
    auto px=[&](int64_t ms){return a.x1+chart::Bounds::inset+band_x(ms,w);};
    int first=px(band.range.from_ms),last=px(band.range.until_ms);
    lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);
    auto rect=[&](int x,int right,int top,int bottom) {
        if(right<x) return;
        lv_area_t r{x,top,right,bottom};lv_draw_rect(layer,&d,&r);
    };
    d.bg_color=lv_color_hex(bg);d.bg_opa=LV_OPA_70;
    rect(a.x1,first-1,a.y1,a.y2);rect(last+1,a.x2,a.y1,a.y2);
    d.bg_color=lv_color_hex(band.short_run?danger:ink);d.bg_opa=LV_OPA_COVER;
    for(int i=0;i<2;i++) {
        int x=i?last:first;
        int mid=(a.y1+a.y2)/2;
        rect(x-1,x+1,a.y1,a.y2);
        d.radius=6;
        int center=last-first>=44?mid:mid+(i?37:-37);
        rect(x-6,x+6,center-24,center+24);
        if(last-first<44) {
            int tag=i?x+4:x-33;
            if(tag<a.x1 || tag+29>a.x2) tag=i?x-33:x+4;
            rect(tag,tag+29,center-15,center+15);
            lv_draw_label_dsc_t l;lv_draw_label_dsc_init(&l);
            l.font=&hc16;l.text=i?"止":"起";l.color=lv_color_hex(bg);l.align=LV_TEXT_ALIGN_CENTER;
            lv_area_t location{tag,center-hc16.line_height/2,tag+29,center+15};
            lv_draw_label(layer,&l,&location);
        }
        d.radius=0;
    }
}
static bool band_event(int id) {
    auto &u=timebar;
    if(id==select_span && !band.active && u.full && st.nvisible && live->storage && live->network.synced) {
        band={};band.active=true;band.span=u.span;band.until=u.until;
        band.cursor=u.cursor;band.mode=u.mode;band.frequency=u.frequency;
        if(!u.span) {
            auto span=duration();query_again();u.span=span<60000?60000:span;
            u.until=live->network.utc_ms;u.frequency=0;u.mode=Statistic::mean;
        } else {
            u.cursor=-1;
            u.until=u.result?u.result->query.range.until_ms-1:u.until?u.until:live->network.utc_ms;
        }
        return false;
    }
    if(!band.active) return false;
    if(id==leave_span) {
        if(!band.span) query_again();
        u.span=band.span;u.until=band.until;u.cursor=band.cursor;u.mode=band.mode;u.frequency=band.frequency;
        band={};return false;
    }
    if(!band.ready || !u.result || !u.result->ok || !live->storage || !live->network.synced) return false;
    auto step=u.result->query.step;
    if(id==export_span) {
        export_origin=band;
        export_origin.original_span=u.span;export_origin.original_end=u.result->query.range.until_ms-1;
        export_origin.original_frequency=u.frequency;
    }
    u.span=band.range.until_ms-band.range.from_ms;u.until=band.range.until_ms-1;
    u.frequency=0;
    for(int i=1;i<nsteps;i++) if(steps[i]==step && interval(u.span,step)==step) u.frequency=i;
    band={};query_again();
    return id==export_span;
}
