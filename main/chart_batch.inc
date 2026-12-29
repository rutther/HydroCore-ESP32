extern "C" void hc_curve_line(lv_draw_task_t *, const lv_draw_line_dsc_t *);
// Only called from LV_EVENT_DRAW_MAIN on the chart. Use the tile's clip
// rectangle, not the shared backing strip. Never shorten a visible segment.
struct ChartBatch {
    lv_layer_t *layer;
    unsigned queued=0;
    static bool on_display(lv_layer_t *candidate) {
        auto *disp=lv_refr_get_disp_refreshing();
        if(!disp || candidate->parent)return false;
        for(auto *l=disp->layer_head;l;l=l->next)
            if(l==candidate)return true;
        return false;
    }
    const bool managed=on_display(layer);
    bool intersects(int x1,int y1,int x2,int y2) const {
        const auto &c=layer->_clip_area;
        return x2>=c.x1 && x1<=c.x2 && y2>=c.y1 && y1<=c.y2;
    }
    void account(unsigned cost) {
#if LV_USE_OS != LV_OS_NONE
        queued+=cost;
        if(queued<16 || !managed || layer->parent) return;
        queued=0;
        // Same wait/dispatch sequence as LVGL's flush of a completed tile.
        // This is a submission interval, not a limit on other widgets.
        while(layer->draw_task_head) {
            lv_draw_dispatch_wait_for_request();
            lv_draw_dispatch();
        }
#else
        (void)cost;
#endif
    }
    // Study only. The Windows and P4 experiments use a pinned all-software
    // display. Do not bypass task submission for other configurations.
    static bool eligible(lv_layer_t *candidate) {
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR == 5 && LVGL_VERSION_PATCH == 0 && \
    LV_USE_DRAW_SW && LV_DRAW_SW_DRAW_UNIT_CNT == 2 && !LV_DRAW_TRANSFORM_USE_MATRIX && \
    !LV_USE_PARALLEL_DRAW_DEBUG && LV_USE_OS != LV_OS_NONE && !LV_USE_DRAW_PPA
        auto *display=lv_refr_get_disp_refreshing();
        return display && !candidate->parent && candidate->color_format==LV_COLOR_FORMAT_RGB565 &&
               candidate->draw_buf && candidate->draw_buf->data &&
               (lv_display_get_render_mode(display)==LV_DISPLAY_RENDER_MODE_PARTIAL ||
                (lv_display_get_render_mode(display)==LV_DISPLAY_RENDER_MODE_DIRECT &&
                 !lv_display_is_double_buffered(display) &&
                 candidate->draw_buf->header.stride==2048 && candidate->draw_buf->header.h==600 &&
                 candidate->draw_buf->header.w==1024 && candidate->draw_buf->data_size==1228800)) &&
               candidate->draw_buf==lv_display_get_buf_active(display) &&
               !lv_draw_sw_get_blend_handler(LV_COLOR_FORMAT_RGB565);
#else
        (void)candidate;return false;
#endif
    }
    const bool direct=managed && eligible(layer);
    [[gnu::noinline]] void paint(lv_draw_line_dsc_t &pen) {
        lv_draw_task_t t{};
        t.type=LV_DRAW_TASK_TYPE_LINE;
        t.clip_area=layer->_clip_area;
        t.opa=layer->opa;
        t.draw_dsc=&pen;
        t.target_layer=layer;
        pen.base.layer=layer;
        hc_curve_line(&t,&pen);
        pen.base.layer=nullptr;
    }


    void segment(lv_draw_line_dsc_t &line) {
        const auto &c=layer->_clip_area;
        const auto &p=line.p1,&q=line.p2;
        // LVGL 9.5.0 copies this clip into the software line task. Its
        // first intersection test rejects both axes outside half-width.
        // Never truncate a stroke that might cross a tile boundary.
        int margin=4;
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR == 5 && LVGL_VERSION_PATCH == 0 && \
    LV_USE_DRAW_SW && !LV_DRAW_TRANSFORM_USE_MATRIX && !LV_USE_PARALLEL_DRAW_DEBUG && !LV_USE_DRAW_PPA
        if(line.width==2 && !line.points && !layer->parent) margin=1;
#endif
        if((p.x<c.x1-margin && q.x<c.x1-margin) || (p.x>c.x2+margin && q.x>c.x2+margin) ||
           (p.y<c.y1-margin && q.y<c.y1-margin) || (p.y>c.y2+margin && q.y>c.y2+margin))return;
        if(direct && !line.base.obj && !line.base.layer && !line.base.drop_shadow_opa &&
           !line.points && line.width==2 && !line.dash_width && !line.round_start && !line.round_end &&
           line.opa==LV_OPA_COVER) {
            if(layer->draw_task_head) account(16);
            if(!layer->draw_task_head){
                paint(line);
                return;
            }
        }
        lv_draw_line(layer,&line);
        account(1);
    }
    // The graph uses solid, unbordered rules and end markers. Keep the
    // LVGL 9.5 software clip, radius masks and blending. Drain outstanding
    // jobs before using the tile. All other displays retain task dispatch.
    [[gnu::noinline]] void fill(lv_color_t color,const lv_area_t &rect,int radius=0) {
        if(!intersects(rect.x1,rect.y1,rect.x2,rect.y2))return;
        lv_draw_fill_dsc_t pen;
        lv_draw_fill_dsc_init(&pen);
        pen.color=color;
        pen.radius=radius;
        if(direct && layer->opa==LV_OPA_COVER) {
            if(layer->draw_task_head) account(16);
            if(!layer->draw_task_head) {
                lv_draw_task_t tile{};
                tile.type=LV_DRAW_TASK_TYPE_FILL;
                tile.clip_area=layer->_clip_area;
                tile.opa=layer->opa;
                tile.draw_dsc=&pen;
                tile.target_layer=layer;
                pen.base.layer=layer;
                lv_draw_sw_fill(&tile,&pen,&rect);
                return;
            }
        }
        lv_draw_fill(layer,&pen,&rect);
        account(1);
    }
    void marker(lv_color_t color,int x,int y) {
        fill(color,{x-3,y-3,x+3,y+3},4);
    }
    void point(lv_draw_rect_dsc_t &dot,const lv_area_t &a) {
        if(!intersects(a.x1,a.y1,a.x2,a.y2))return;
        lv_draw_rect(layer,&dot,&a);
        account(dot.border_width?2:1);
    }
};
