// Draw small marks as native font glyphs. Nothing decorates the root;
// owned LVGL children release their hooks when the page is replaced.
#include "panel_symbols.inc"
namespace plate {

static void symbol(lv_layer_t *layer,Symbol id,int x,int y,uint32_t color) {
    // A one-glyph label uses exactly the same top-left origin as the CJK
    // text. Immutable strings remain valid during two-worker dispatch.
    static constexpr char sig[][2]={"A","B","C","D","E","F","G","H","I","J","K","L","M","N","O","P"};
    static_assert(sizeof(sig)/sizeof(sig[0])==count);
    lv_draw_label_dsc_t pen;
    lv_draw_label_dsc_init(&pen);
    pen.font=&font;
    pen.color=lv_color_hex(color);
    pen.text=sig[id];
    lv_area_t at{x,y,x+23,y+23};
    lv_draw_label(layer,&pen,&at);
}
static void fill(lv_layer_t *layer,int x,int y,int w,int h,uint32_t c) {
    lv_area_t area{x,y,x+w-1,y+h-1};
    lv_draw_fill_dsc_t d;
    lv_draw_fill_dsc_init(&d);
    d.color=lv_color_hex(c);
    lv_draw_fill(layer,&d,&area);
}
static void nav_mark(lv_event_t *e) {
    auto obj=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_area_t r;
    lv_obj_get_coords(obj,&r);
    int i=int(reinterpret_cast<intptr_t>(lv_obj_get_user_data(obj)))-nav;
    auto layer=lv_event_get_layer(e);
    symbol(layer,i==5?gear:Symbol(i),r.x1+(i==0 || i==5?45:27),r.y1+13,i==st.tab?sky:0xdddddd);
    if(i==st.tab) {
        fill(layer,r.x1,r.y1,5,50,sky);
    } else if(i>0 && i!=st.tab+1) fill(layer,r.x1,r.y1+15,1,20,0x525252);
    // No page controls depend on the dock. Drain only its last visible
    // draw hook, so the tab glyphs cannot coexist with the whole next page.
    if(i==5) finish_backdrop(e);
}
// Shared immutable navigation styles replace the local property lists and
// their repeated reallocations on every screen. Only X varies between keys.
template<bool Active,bool Night>
static const lv_style_t *dock_face() {
    constexpr uint8_t surface=Night?0x31:0xff;
    constexpr uint8_t fg=Active?(Night?0xf5:0x19):0xdf;
    static const lv_style_const_prop_t props[]={
        LV_STYLE_CONST_BG_OPA(Active?LV_OPA_COVER:LV_OPA_TRANSP),
        LV_STYLE_CONST_BG_COLOR(LV_COLOR_MAKE(surface,surface,surface)),
        LV_STYLE_CONST_WIDTH(161), LV_STYLE_CONST_HEIGHT(50), LV_STYLE_CONST_Y(543),
        LV_STYLE_CONST_PAD_TOP(15), LV_STYLE_CONST_PAD_BOTTOM(14),
        LV_STYLE_CONST_PAD_LEFT(36), LV_STYLE_CONST_PAD_RIGHT(2),
        LV_STYLE_CONST_TEXT_FONT(&hc18), LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
        LV_STYLE_CONST_TEXT_COLOR(LV_COLOR_MAKE(fg,fg,fg)), LV_STYLE_CONST_PROPS_END
    };
    static LV_STYLE_CONST_INIT(face,props);
    return &face;
}
static void navigation(lv_obj_t *root) {
    static const lv_style_const_prop_t down[]={
        LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
        LV_STYLE_CONST_BG_COLOR(LV_COLOR_MAKE(0x47,0x47,0x47)), LV_STYLE_CONST_PROPS_END
    };
    static LV_STYLE_CONST_INIT(pressed,down);
    const auto current=st.night?dock_face<true,true>():dock_face<true,false>();
    for(int i=0;i<6;i++) {
        const bool on=st.tab==i;
        auto obj=key_label(root,nav+i,on?current:dock_face<false,false>());
        lv_obj_set_x(obj,10+i*168);
        lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(obj,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_style(obj,on?(st.night?&light_feedback:&dark_feedback):&pressed,LV_STATE_PRESSED);
        lv_label_set_long_mode(obj,LV_LABEL_LONG_CLIP);
        lv_label_set_text_static(obj,tabs[i]);
        lv_obj_add_event_cb(obj,nav_mark,LV_EVENT_DRAW_MAIN_END,nullptr);
    }
}
// Small route marks appear only when selected traces are off this page.
// Each bit refers to the palette, not to a value or to an input channel.
static void expand_values(lv_event_t *e) {
    lv_area_t a;lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&a);
    lv_draw_label_dsc_t d;lv_draw_label_dsc_init(&d);
    d.font=&lv_font_montserrat_16;d.text=LV_SYMBOL_DOWN;d.color=lv_color_hex(sky);
    lv_area_t pt{a.x2-20,a.y1+15,a.x2-2,a.y1+37};
    lv_draw_label(lv_event_get_layer(e),&d,&pt);
}
static void route_mark(lv_event_t *e) {
    auto obj=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    auto mask=uintptr_t(lv_event_get_user_data(e));
    lv_area_t r;lv_obj_get_coords(obj,&r);
    const int count=__builtin_popcount(unsigned(mask));
    const int w=44/count;
    int x=r.x1+(52-w*count)/2;
    for(unsigned k=0;mask;k++,mask>>=1) if(mask&1) {
        fill(lv_event_get_layer(e),x,r.y2-4,w-1,4,colors[k]);
        x+=w;
    }
}
static void route(lv_obj_t *key,unsigned mask) {
    if(mask)lv_obj_add_event_cb(key,route_mark,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(uintptr_t(mask)));
}
static void slat(lv_event_t *e) {
    lv_area_t r;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&r);
    auto layer=lv_event_get_layer(e);
    auto c=uint32_t(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    fill(layer,r.x1,r.y1,5,r.y2-r.y1+1,c);
}
static void edge(lv_obj_t *obj,uint32_t c) {
    lv_obj_add_event_cb(obj,slat,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(uintptr_t(c)));
}
static void channel(lv_event_t *e) {
    lv_area_t r;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&r);
    auto layer=lv_event_get_layer(e);
    auto c=uint32_t(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    fill(layer,r.x1,r.y1,5,77,c);
    fill(layer,r.x1+5,r.y2-3,27,4,c);
}
static void track(lv_obj_t *obj,uint32_t c) {
    lv_obj_add_event_cb(obj,channel,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(uintptr_t(c)));
}
static void icon(lv_event_t *e) {
    lv_area_t r;
    auto obj=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_obj_get_coords(obj,&r);
    auto id=Symbol(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    const auto &c=lv_obj_get_style_text_color(obj,LV_PART_MAIN);
    symbol(lv_event_get_layer(e),id,r.x1+17,(r.y1+r.y2+1)/2-12,lv_color_to_u32(c)&0xffffff);
}
static void with_icon(lv_obj_t *obj,Symbol id) {
    lv_obj_set_style_pad_left(obj,36,0);
    lv_obj_add_event_cb(obj,icon,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(uintptr_t(id)));
}
static void terminal(lv_event_t *e) {
    auto obj=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    int i=int(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    if(!live || live->pin_sample.current(live->now)<0 || live->levels[i]<0 ||
       !fits(lv_label_get_text(obj),&hc20,212))return;
    lv_area_t r;lv_obj_get_coords(obj,&r);
    auto l=lv_event_get_layer(e);
    symbol(l,live->levels[i]?contact:closed,r.x2-31,r.y1,ink);
}
static void guides(lv_event_t *e) {
    auto l=lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&a);
    fill(l,a.x1,a.y1,1,462,rule);
    if(!st.section && !st.mode) {
        // Draw separators and interface glyphs on the existing rail, outside
        // the button hit boxes. Only configuration data belongs in the rows.
        for(int k=0;k<3;k++) {
            const int y=121+k*107;
            fill(l,230,y-5,766,1,rule);
            symbol(l,k==0?port:k==1?contact:pwm,242,y+35,muted);
        }
        fill(l,230,437,766,1,rule);
    }
    if(st.section==3 && !st.mode) {
        for(int i=0;i<5;i++)fill(l,a.x1+14,a.y1+149+i*55,765,i==3?2:1,i==3?muted:rule);
    }
    if(st.section==2 && st.mode==1 && !live->config_fault) {
        fill(l,a.x1+14,a.y1+53,765,1,rule);
        fill(l,a.x1+14,a.y1+186,765,1,rule);
    }
}
}
