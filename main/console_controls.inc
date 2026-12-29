// Included by control_view.inc. The marks describe the saved object or
// current choice, never the state of a physical pin.
namespace panel_io {
// Original 24 px equipment silhouettes. Quarter-pixel units, four samples
// per pixel. All rasterization happens at compile time in flash data.
enum Mark : unsigned {socket, pump, valve, motor, lamp, other, empty_day, steady, mark_count};
static_assert(unsigned(Load::pump)==pump && unsigned(Load::valve)==valve &&
              unsigned(Load::motor)==motor && unsigned(Load::lamp)==lamp &&
              unsigned(Load::other)==other);
constexpr bool shape(unsigned id,int x,int y) {
    const int d=x>48?x-48:48-x;
    const int h=y>58?y-58:58-y;
    switch(id) {
    case socket:
        return (x>=8 && x<88 && y>=22 && y<74 && d+h<74 &&
                !(x>=16 && x<80 && y>=30 && y<66)) ||
               (y>=42 && y<54 && (d<6 || (d>=16 && d<26)));
    case pump: {
        const int rr=(x-41)*(x-41)+(y-47)*(y-47);
        return (rr<=1089 && rr>=144) || (x>=40 && x<88 && y>=14 && y<30) ||
               (x>=80 && x<90 && y>=8 && y<36) || (x>=12 && x<70 && y>=78 && y<86);
    }
    case valve:
        return (d<39 && h*3<=d*2) || (d<6 && y>=14 && y<64) ||
               (d<22 && y>=12 && y<22) || (d>=34 && d<43 && h<27);
    case motor:
        return (x>=16 && x<78 && y>=26 && y<72 && !(x>=28 && x<66 &&
                ((y>=36 && y<42) || (y>=54 && y<60)))) ||
               (x>=6 && x<12 && y>=32 && y<66) || (x>=78 && x<92 && y>=42 && y<56) ||
               (x>=30 && x<56 && y>=14 && y<24) || (x>=18 && x<74 && y>=76 && y<84);
    case lamp: {
        const int rr=d*d+(y-34)*(y-34);
        return (rr<=729 && rr>=256) || (d<14 && y>=50 && y<64) ||
               (d<14 && y>=69 && y<77) || (d<9 && y>=81 && y<88);
    }
    case other:
        return (d<33 && y>=18 && y<=76 && !(d<23 && y>=28 && y<66)) ||
               (d>=33 && d<42 && y>=42 && y<52) || (d<8 && y>=39 && y<55);
    case empty_day:
        return (d<37 && y>=16 && y<84 && !(d<29 && y>=35 && y<76)) ||
               (d>=13 && d<23 && y>=6 && y<20);
    case steady:
        return (x>=6 && x<90 && y>=32 && y<42) || (x>=6 && x<16 && y>=42 && y<69);
    default: return false;
    }
}
struct Print {
    uint8_t cells[288*mark_count]{};
    constexpr Print() {
        for(unsigned id=0;id<mark_count;id++) for(int y=0;y<24;y++) for(int x=0;x<24;x++) {
            int a=x*4,b=y*4;
            int n=shape(id,a+1,b+1)+shape(id,a+3,b+1)+shape(id,a+1,b+3)+shape(id,a+3,b+3);
            cells[id*288+y*12+x/2]|=uint8_t(((n*15+2)/4)<<(x%2?0:4));
        }
    }
};
alignas(4) static constexpr Print print{};
static constexpr lv_font_fmt_txt_cmap_t map[]={
    {0x41,mark_count,1,nullptr,nullptr,0,LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY}
};
static constexpr lv_font_fmt_txt_dsc_t type=[]() constexpr {
    lv_font_fmt_txt_dsc_t f{};
    f.glyph_bitmap=print.cells;f.glyph_dsc=plate::metrics;
    f.cmaps=map;f.cmap_num=1;f.bpp=4;
    return f;
}();
static constexpr lv_font_t glyphs=[]() constexpr {
    lv_font_t f=plate::font;
    f.dsc=&type;
    return f;
}();
static void mark(lv_layer_t *layer,unsigned id,int x,int y,uint32_t color) {
    static constexpr char names[][2]={"A","B","C","D","E","F","G","H"};
    static_assert(sizeof(names)/sizeof(names[0])==mark_count);
    if(id>=mark_count) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=&glyphs;d.color=lv_color_hex(color);d.text=names[id];
    lv_area_t rect{x,y,x+23,y+23};
    lv_draw_label(layer,&d,&rect);
}
static void *arg(unsigned value) {return reinterpret_cast<void*>(uintptr_t(value));}
static unsigned value_of(lv_event_t *e) {return unsigned(uintptr_t(lv_event_get_user_data(e)));}
static lv_area_t bounds(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&a);
    return a;
}
static void load_icon(lv_event_t *e) {
    const auto a=bounds(e);
    auto key_obj=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    const auto c=lv_obj_get_style_text_color(key_obj,LV_PART_MAIN);
    mark(lv_event_get_layer(e),value_of(e),a.x1+12,a.y1+12,lv_color_to_u32(c)&0xffffff);
}
static void device(lv_obj_t *k,unsigned id) {
    lv_obj_set_style_pad_left(k,36,0);
    lv_obj_add_event_cb(k,load_icon,LV_EVENT_DRAW_MAIN_END,arg(id));
}
static void id_panel(lv_event_t *e) {
    const auto a=bounds(e);
    auto layer=lv_event_get_layer(e);
    unsigned id=value_of(e);
    plate::fill(layer,a.x1,a.y1,48,78,id?ink:button);
    mark(layer,id,a.x1+12,a.y1+45,id?bg:muted);
}
static void terminals(lv_event_t *e) {
    const auto a=bounds(e);
    auto layer=lv_event_get_layer(e);
    const auto code=value_of(e);
    if(code==mark_count) plate::symbol(layer,plate::pwm,a.x1+5,a.y1+12,muted);
    else mark(layer,code,a.x1+5,a.y1+12,code==socket?muted:bg);
}
static void terminal(lv_obj_t *root,int i,int y,Load load) {
    const bool wired=load!=Load::unused;
    const auto f=i<4?&hc20:&hc16;
    auto o=label(root,228,y,88,ports[i],wired?bg:ink,f);
    lv_obj_set_y(o,y-24);
    lv_obj_set_height(o,48);
    lv_obj_set_style_pad_top(o,24-int(f->line_height)/2,0);
    lv_obj_set_style_pad_left(o,32,0);
    lv_obj_set_style_bg_color(o,lv_color_hex(wired?ink:button),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    const unsigned code=!wired && i>=4?unsigned(mark_count):unsigned(load);
    lv_obj_add_event_cb(o,terminals,LV_EVENT_DRAW_MAIN_END,arg(code));
}
static void trigger(lv_event_t *e) {
    const auto a=bounds(e);
    auto layer=lv_event_get_layer(e);
    auto kind=Trigger(value_of(e));
    plate::fill(layer,a.x1,a.y1,126,51,kind==Trigger::unused?button:(st.night?0x333333:0xe5e5e5));
    if(kind==Trigger::unused) mark(layer,empty_day,a.x1+1,a.y1+13,muted);
    else plate::symbol(layer,kind==Trigger::daily?plate::calendar:
                            kind==Trigger::interval?plate::clock:plate::scope,a.x1+1,a.y1+13,ink);
}
static void title(lv_event_t *e) {
    const auto a=bounds(e);
    plate::symbol(lv_event_get_layer(e),plate::Symbol(value_of(e)),a.x1+2,(a.y1+a.y2+1)/2-12,ink);
}
static lv_obj_t *caption_at(lv_obj_t *root,int x,int y,int w,const char *s,plate::Symbol symbol,
                            const lv_font_t *font=&hc18) {
    auto o=label(root,x,y,w,s,ink,font);
    lv_obj_set_style_pad_left(o,32,0);
    lv_obj_add_event_cb(o,title,LV_EVENT_DRAW_MAIN_END,arg(unsigned(symbol)));
    return o;
}
} // namespace panel_io
