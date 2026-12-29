#include "app.hpp"
#include "catalog.hpp"
#include "catalog_refresh.hpp"
#include "action_test.hpp"
#include "manual.hpp"
#include "saved_trial.hpp"
#include "rehearsal.hpp"
#include "emblem.hpp"
#include "installation.hpp"
#include "journal.hpp"
#include "projection.hpp"
#include "chart_input.hpp"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "psram.hpp"
#include <new>
#endif
#include "board.hpp"
#include "lvgl.h"
#include "src/core/lv_obj_class_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/sw/lv_draw_sw.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

LV_FONT_DECLARE(hc16);
LV_FONT_DECLARE(hc18);
LV_FONT_DECLARE(hc20);
namespace hc {
namespace {
const char *tabs[]={"仪表","设备接入","设备调试","动作配置","自动计划","设置"};
const char *sections[]={"控制板","传感器接入","采样计划","执行器接入"};
enum { nav=10, side=20, add=30, back, save, remove_item, remove_confirm, connect, prev, next,
       reduce, increase, faster, slower, shorter, longer, baud_minus, baud_plus, fit_period,
       number=48, digit=150, clear=160, accept, dismiss, confirm_speed, discard, resume, review_bus, disarm_bus,
       restore_speed=169, meter_plan, protocol=60, param=70, edit=80, toggle=100 };
struct State {
    int tab,section,mode,index,offset;
    bool dirty,submitting,needs_model,from_scan,adjusted;
    bool read_seen,night;
    uint32_t seen_version;
    bool recovering;
    // Draft only, within the former alignment gap. Bits 0..1 track the
    // original condition + 1, bits 2 and 3 mark values needing input.
    uint8_t limits[criteria];
    // Address change feedback only. These are never used to drive a plan.
    uint8_t uncertain_plan,prior_address,intended_address;
    static_assert(criteria<=3);
    int keypad,pending,saved;
    int item,criterion,picker,first,origin;
    char number_text[16];
    unsigned input;
    bool typed;
    Config draft;
    const char *message;
    int visible[max_lines], nvisible;
    int8_t palette[slots*width]; // -1 or one of ten curve slots
    char saved_text[140];
    uint32_t bus_revision,old_baud;
    unsigned bus_mask,paused_by_bus,paused_by_period,period_edit;
    uint32_t period_revision;
    uint32_t restore_baud;
    bool bus_retry,period_retry,keep_lines;
    char period_error[124];
};
static State st{};
// Resolve the active palette when building the page. Both sets of constants
// stay in flash. No per-pixel conversion, second object tree or framebuffer.
struct Tone {
    uint32_t day,night;
    operator uint32_t() const {return st.night?night:day;}
};
constexpr Tone bg{0xffffff,0x000000},panel{0xf4f4f4,0x181818},button{0xe9e9e9,0x282828};
constexpr Tone ink{0x191919,0xf5f5f5},muted{0x535353,0xbebebe},rule{0xd4d4d4,0x383838};
constexpr Tone sky{0x00559b,0x63c8ff},danger{0xb81132,0xff7483},probe_ink{0x303b45,0xebebeb};
constexpr Tone colors[]={
    {0x004de0,0x52b9ff},{0xc90b51,0xff75ab},{0xb04400,0xff9153},{0x007a85,0x31e1ec},{0x181818,0xffffff},
    {0x306e98,0x8eacff},{0x99254a,0xf8b3d3},{0x435b65,0x9cd3ce},{0x9d5333,0xffc6af},{0x666666,0xb9b9b9},
    // Only for a preview outside a full set. Never an eleventh visible series.
    {0x29439e,0x478aff}
};
static_assert(sizeof(colors)/sizeof(colors[0])==max_lines+1);
constexpr uint32_t card_text=0xffffff,card_alarm=0xff897f;
constexpr Tone header_face{0x191919,0x262626},header_text{0xffffff,0xf5f5f5};
constexpr Tone side_face{0x191919,0x303030},side_text{0xffffff,0xf5f5f5};
constexpr Tone inactive{0x757575,0x949494};
// These copies belong to the LVGL thread for its entire lifetime. Neither the
// control loop nor a DMA peripheral reads them. Keep them out of internal BSS.
struct PanelHistory {
    Rehearsal lab;
    DecisionLog frozen;
    TrialBook trials;
};
#ifdef ESP_PLATFORM
static PanelHistory *panel_history;
#else
static PanelHistory local_history{};
static PanelHistory *const panel_history=&local_history;
#endif
static Submit submit_bank;
static bool submit_config(const Config &cfg) {return submit_bank && submit_bank(cfg,Submission::edit);}
static Halt halt_engine;
static NetworkRequest request_wifi;
static CopyRequest request_copy;
static const Display *live;
static SaveZone save_zone;
static const char *zone_name() {
    static char name[12];
    live->zone.format(name);return name;
}
static unsigned local_minute(unsigned utc) {return live->zone.local(utc);}
static uint32_t epoch;
static lv_obj_t *canvas,*status,*runtime,*status_counts,*archive_values[4],*archive_warning;
static lv_obj_t *values[5],*inputs[2],*ticks[4];
static lv_obj_t *overview[max_lines];
static const char *reading_title;
static int64_t last_draw;
static lv_obj_t *states[slots],*quality_counts[slots];
static int value_ids[5];
static lv_obj_t *chart_detail,*chart_span,*legend_stamp;
static void action(lv_event_t *event);
static void readout_event(lv_event_t *event);
// Share immutable style data. Coordinates and per-key overrides stay local.
static const lv_style_const_prop_t press_dark[]={
    LV_STYLE_CONST_BG_COLOR(LV_COLOR_MAKE(0xad,0xda,0xf9)), LV_STYLE_CONST_PROPS_END
};
static const lv_style_const_prop_t press_light[]={
    LV_STYLE_CONST_BG_COLOR(LV_COLOR_MAKE(0x00,0x3e,0x72)), LV_STYLE_CONST_PROPS_END
};
static LV_STYLE_CONST_INIT(dark_feedback,press_dark);
static LV_STYLE_CONST_INIT(light_feedback,press_light);
template<bool Night> static const lv_style_t *key_face() {
    constexpr uint8_t surface=Night?button.night&255:button.day&255;
    constexpr uint8_t text=Night?ink.night&255:ink.day&255;
    static const lv_style_const_prop_t plain_key[]={
        LV_STYLE_CONST_BG_OPA(LV_OPA_COVER),
        LV_STYLE_CONST_BG_COLOR(LV_COLOR_MAKE(surface,surface,surface)),
        LV_STYLE_CONST_RADIUS(0), LV_STYLE_CONST_HEIGHT(48),
        LV_STYLE_CONST_PAD_LEFT(2),LV_STYLE_CONST_PAD_RIGHT(2),
        LV_STYLE_CONST_PAD_TOP(14),LV_STYLE_CONST_PAD_BOTTOM(13),
        LV_STYLE_CONST_TEXT_FONT(&hc18),
        LV_STYLE_CONST_TEXT_COLOR(LV_COLOR_MAKE(text,text,text)),
        LV_STYLE_CONST_TEXT_ALIGN(LV_TEXT_ALIGN_CENTER),
        LV_STYLE_CONST_PROPS_END
    };
    static LV_STYLE_CONST_INIT(style,plain_key);
    return &style;
}
static void tap_style(lv_obj_t *obj,int id,bool light) {
    lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
    if(id) {
        lv_obj_add_flag(obj,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_style(obj,light!=st.night?&light_feedback:&dark_feedback,LV_STATE_PRESSED);
    } else lv_obj_remove_flag(obj,LV_OBJ_FLAG_CLICKABLE);
}
static lv_obj_t *surface(lv_obj_t *obj,int x,int y,int w,int h,uint32_t fill,int radius,int id) {
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj,x,y);lv_obj_set_size(obj,w,h);
    lv_obj_set_style_bg_opa(obj,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(obj,lv_color_hex(fill),0);
    if(radius && (w==h || radius<=6)) lv_obj_set_style_radius(obj,radius,0);
    tap_style(obj,id,fill==ink || fill==sky);
    if(id>=toggle && id<toggle+slots*width)
        lv_obj_set_style_bg_color(obj,lv_color_hex(fill==0xe9e9e9?0xdbdbdb:0x424242),LV_STATE_PRESSED);
    if(id) {
        void *arg=reinterpret_cast<void*>(intptr_t(id));
        if(id>=toggle && id<toggle+slots*width) {
            lv_obj_add_flag(obj,LV_OBJ_FLAG_PRESS_LOCK);
            lv_obj_set_ext_click_area(obj,3);
            lv_obj_add_event_cb(obj,readout_event,LV_EVENT_ALL,arg);
        } else lv_obj_add_event_cb(obj,action,LV_EVENT_CLICKED,arg);
    }
    return obj;
}
static lv_obj_t *box(lv_obj_t *parent,int x,int y,int w,int h,uint32_t fill,int radius=0,int id=0) {
    return surface(lv_obj_create(parent),x,y,w,h,fill,radius,id);
}
// Common table cells share the font, ink, alignment and height. Keep the
// position and subsequent per-label changes local, including alarm colours.
template<const lv_font_t *Font,int Height,uint8_t Gray,lv_text_align_t Align=LV_TEXT_ALIGN_LEFT>
static const lv_style_t *cell_text() {
    if(Font->line_height!=Height) return nullptr;
    static const lv_style_const_prop_t props[]={
        LV_STYLE_CONST_TEXT_FONT(Font),
        LV_STYLE_CONST_TEXT_COLOR(LV_COLOR_MAKE(Gray,Gray,Gray)),
        LV_STYLE_CONST_TEXT_ALIGN(Align),
        LV_STYLE_CONST_HEIGHT(Height),
        LV_STYLE_CONST_PROPS_END
    };
    static LV_STYLE_CONST_INIT(style,props);
    return &style;
}
template<const lv_font_t *Font,int Height>
static const lv_style_t *ink_style(uint32_t c) {
    if(c==ink) return st.night?cell_text<Font,Height,ink.night&255>():cell_text<Font,Height,ink.day&255>();
    if(c==muted) return st.night?cell_text<Font,Height,muted.night&255>():cell_text<Font,Height,muted.day&255>();
    if(c==card_text) return cell_text<Font,Height,255>();
    return nullptr;
}
static const lv_style_t *caption(const lv_font_t *font,uint32_t color) {
    if(font==&hc16) return ink_style<&hc16,19>(color);
    if(font==&hc18) return ink_style<&hc18,21>(color);
    return nullptr;
}
// Only a string owned by the immutable program image may be borrowed.
// The PSRAM heap, live readings and even const stack arrays need a copy.
// These labels always use CLIP. Never borrow text for an in-place edit.
#if defined(ESP_PLATFORM)
// Exclude the app descriptor and the writable-flagged init array.
extern "C" const char _flash_rodata_start[],__preinit_array_start[];
static bool hc_static_text(const char *s) {
    const auto address=reinterpret_cast<uintptr_t>(s);
    return address>=reinterpret_cast<uintptr_t>(_flash_rodata_start) &&
           address<reinterpret_cast<uintptr_t>(__preinit_array_start);
}
#elif defined(_WIN32)
extern "C" bool hc_static_text(const char *s);
#else
static bool hc_static_text(const char *) {return false;}
#endif
static void bind_caption(lv_obj_t *obj,const char *s) {
    if(!LV_USE_ARABIC_PERSIAN_CHARS && hc_static_text(s)) lv_label_set_text_static(obj,s);
    else lv_label_set_text(obj,s);
}
static lv_obj_t *label(lv_obj_t *parent,int x,int y,int w,const char *s,uint32_t color,
                       const lv_font_t *font,lv_text_align_t align) {
    auto o=lv_label_create(parent);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
    auto style=align==LV_TEXT_ALIGN_LEFT?caption(font,color):nullptr;
    if(!style && color==ink && font==&hc18) {
        if(align==LV_TEXT_ALIGN_CENTER) style=st.night?
            cell_text<&hc18,21,ink.night&255,LV_TEXT_ALIGN_CENTER>():
            cell_text<&hc18,21,ink.day&255,LV_TEXT_ALIGN_CENTER>();
        else if(align==LV_TEXT_ALIGN_RIGHT) style=st.night?
            cell_text<&hc18,21,ink.night&255,LV_TEXT_ALIGN_RIGHT>():
            cell_text<&hc18,21,ink.day&255,LV_TEXT_ALIGN_RIGHT>();
    }
    if(style) {
        lv_obj_add_style(o,style,0);
        lv_obj_set_width(o,w);
    } else {
        lv_obj_set_style_text_font(o,font,0);
        lv_obj_set_style_text_color(o,lv_color_hex(color),0);
        lv_obj_set_style_text_align(o,align,0);
        lv_obj_set_size(o,w,font->line_height);
    }
    lv_label_set_long_mode(o,LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(o,x,y-int(font->line_height)/2);
    bind_caption(o,s);
    return o;
}
// On P4 share the common font/alignment setup instead of materializing
// these arguments in every form. Keep the text and layout path identical.
#if defined(ESP_PLATFORM)
[[gnu::noinline]]
#endif
static lv_obj_t *label(lv_obj_t *parent,int x,int y,int w,const char *s,uint32_t color=ink) {
    return label(parent,x,y,w,s,color,&hc18,LV_TEXT_ALIGN_LEFT);
}
#if defined(ESP_PLATFORM)
[[gnu::noinline]]
#endif
static lv_obj_t *label(lv_obj_t *parent,int x,int y,int w,const char *s,uint32_t color,const lv_font_t *font) {
    return label(parent,x,y,w,s,color,font,LV_TEXT_ALIGN_LEFT);
}
static void key_extent(lv_event_t *e) {
    // The old parent clipped the inset label at the edge of the button.
    // Keep actual decoration extents, not the extra quarter-line LVGL
    // reserves around standalone labels for overhanging italic glyphs.
    auto key=static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    *static_cast<int32_t *>(lv_event_get_param(e))=lv_obj_calculate_ext_draw_size(key,LV_PART_MAIN);
}
// Shared handler for ordinary text keys. Keep one native object
// per key, including the label's normal draw path and pressed feedback.
static void dispatch_id(lv_event_t *event,int id);
static void keyboard_checkpoint(lv_event_t *e);
static void finish_backdrop(lv_event_t *e);
static void text_key_event(const lv_obj_class_t *type,lv_event_t *e) {
    if(lv_obj_event_base(type,e)!=LV_RESULT_OK) return;
    const auto code=lv_event_get_code(e);
    if(code==LV_EVENT_REFR_EXT_DRAW_SIZE) { key_extent(e);return; }
    if(code==LV_EVENT_DRAW_MAIN_BEGIN) { keyboard_checkpoint(e);return; }
    if(code!=LV_EVENT_CLICKED) return;
    auto obj=static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    const auto id=int(reinterpret_cast<intptr_t>(lv_obj_get_user_data(obj)));
    if(id) dispatch_id(e,id);
}
static constexpr lv_obj_class_t text_key_type=[]() constexpr {
    lv_obj_class_t t{};
    t.base_class=&lv_label_class;
    t.event_cb=text_key_event;
    t.name="hc_text_key";
    t.width_def=LV_SIZE_CONTENT;
    t.height_def=LV_SIZE_CONTENT;
    return t;
}();
static lv_obj_t *key_label(lv_obj_t *p,int id,const lv_style_t *base=nullptr) {
    auto obj=lv_obj_class_create_obj(&text_key_type,p);
    lv_obj_class_init_obj(obj);
    lv_obj_set_user_data(obj,reinterpret_cast<void*>(intptr_t(id)));
    lv_obj_remove_style_all(obj);
    lv_obj_add_style(obj,base?base:(st.night?key_face<true>():key_face<false>()),0);
    return obj;
}

static lv_obj_t *key_body(lv_obj_t *p,int x,int y,int w,int id,bool selected,uint32_t fg,const lv_font_t *font) {
    auto b=key_label(p,id);
    lv_obj_set_pos(b,x,y);lv_obj_set_width(b,w);
    tap_style(b,id,selected);
    if(selected) lv_obj_set_style_bg_color(b,lv_color_hex(sky),0);
    if(selected || fg!=ink) lv_obj_set_style_text_color(b,lv_color_hex(selected?bg:fg),0);
    if(font!=&hc18) lv_obj_set_style_text_font(b,font,0);
    if(font->line_height!=21) {
        int top=24-int(font->line_height)/2;
        lv_obj_set_style_pad_top(b,top,0);
        lv_obj_set_style_pad_bottom(b,48-top-font->line_height,0);
    }
    lv_label_set_long_mode(b,LV_LABEL_LONG_CLIP);
    return b;
}
#if defined(ESP_PLATFORM)
// Keep the common button setup out of the hundreds of individual callers.
[[gnu::noinline]]
#endif
static lv_obj_t *key(lv_obj_t *p,int x,int y,int w,const char *name,int id,bool selected,uint32_t fg,const lv_font_t *font) {
    auto b=key_body(p,x,y,w,id,selected,fg,font);
    bind_caption(b,name);
    return b;
}
// Share default font and theme arguments across the panel buttons.
#if defined(ESP_PLATFORM)
[[gnu::noinline]]
#endif
static lv_obj_t *key(lv_obj_t *p,int x,int y,int w,const char *name,int id,bool selected,uint32_t fg) {
    return key(p,x,y,w,name,id,selected,fg,&hc18);
}
#if defined(ESP_PLATFORM)
[[gnu::noinline]]
#endif
static lv_obj_t *key(lv_obj_t *p,int x,int y,int w,const char *name,int id,bool selected=false) {
    return key(p,x,y,w,name,id,selected,ink,&hc18);
}
static bool fits(const char *s,const lv_font_t *font,int width_px);
#include "plate.inc"
static void text(lv_obj_t *o,const char *s,uint32_t c) {
    if(!o) return;
    if(strcmp(lv_label_get_text(o),s)) bind_caption(o,s);
    if(!lv_color_eq(lv_obj_get_style_text_color(o,LV_PART_MAIN),lv_color_hex(c)))
        lv_obj_set_style_text_color(o,lv_color_hex(c),0);
}
static int ids(int *list) {
    int n=0;
    for(int j=0;j<width;j++) for(int i=0;i<slots;i++) {
        auto &s=live->config.sensors[i];
        if(lookup(s.protocol) && (s.selected & (1<<j))) list[n++]=i*width+j;
    }
    return n;
}
static int selected(int id) {
    return chart::index(st.visible,st.nvisible,id);
}
static void assign_color(int id) {
    bool taken[10]{};
    for(int k=0;k<st.nvisible;k++) taken[st.palette[st.visible[k]]]=true;
    auto &c=st.palette[id];
    if(c<0 || taken[c]) for(int j=0;j<10;j++) if(!taken[j]) {c=j;break;}
}
// Only the plot changes. Sidebar and archive data still cover all channels.
struct FocusSet {
    int16_t id=-1;
    uint8_t count=0,preview=0;
    static_assert(slots*width<=256 && max_lines<=10);
    unsigned slot(int point) const {
        return id==point ? preview : st.palette[point];
    }
    // Never borrow a saved series' color to inspect an unselected point.
    // If every normal color is reserved, the extra shade is view-only.
    uint8_t choose(int point) const {
        unsigned used=0;
        for(int j=0;j<count;++j) {
            if(ids[j]==point) return palette[j];
            used|=1u<<palette[j];
        }
        int current=st.palette[point];
        if(current>=0 && !(used & (1u<<current)))return current;
        for(int i=0;i<max_lines;i++) if(!(used & (1u<<i)))return i;
        return max_lines;
    }
    uint8_t ids[max_lines]{};
    uint8_t palette[max_lines]{};
    uint32_t revision=0;
    void isolate(int point) {
        if(id==point && revision==live->config_revision) {
            st.nvisible=count;
            for(int j=0;j<count;j++) {
                st.visible[j]=ids[j];
                st.palette[ids[j]]=palette[j];
            }
            id=-1;return;
        }
        if(id<0 || revision!=live->config_revision) {
            revision=live->config_revision;count=st.nvisible;
            for(int j=0;j<count;j++) {
                ids[j]=st.visible[j];palette[j]=st.palette[st.visible[j]];
            }
        }
        id=point;
        preview=choose(point);
        st.nvisible=0;
        if(preview<max_lines) st.palette[point]=preview;
        else assign_color(point);
        st.visible[0]=point;st.nvisible=1;
    }
};
static FocusSet focus_set;
static constexpr int restore_focus=599;
static void reset_selection() {
    focus_set.id=-1;
    st.nvisible=0;
    for(int i=0;i<slots;i++) {
        auto &s=live->config.sensors[i];
        if(!lookup(s.protocol)) continue;
        for(int j=0;j<width;j++) if(s.selected & (1<<j)) {
            assign_color(i*width+j);
            chart::toggle(st.visible,st.nvisible,max_lines,i*width+j);
            break;
        }
    }
}
static int64_t live_duration() {
    int64_t span=60000;
    for(int k=0;k<st.nvisible;k++) {
        int id=st.visible[k];
        const auto t=live->traces[id/width][id%width];
        // Packet delays must not widen a full trace and move a pinned reading right.
        int64_t window=int64_t(t.used)*live->config.sensors[id/width].period_s*1000;
        if(window>span) span=window;
    }
    return ((span+29999)/30000)*30000;
}
// Preserve units, signs and nonzero readings in measurement cards. Only change display precision.
static bool fits(const char *s,const lv_font_t *font,int width_px) {
    lv_point_t size{};
    lv_text_get_size(&size,s,font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    return size.x<=width_px;
}
static void reading(char *out,size_t cap,double v,const char *unit,bool corrosion) {
    const auto font=&hc20;
    constexpr int px=185;
    double magnitude=fabs(v);
    if(magnitude<100000 && (!magnitude || magnitude>=(corrosion?.00001:.001))) {
        snprintf(out,cap,corrosion?"%.5f %s":"%.3f %s",v,unit);
        if(fits(out,font,px)) return;
    }
    for(int digits=6;digits>=2;--digits) {
        snprintf(out,cap,"%.*g %s",digits,v,unit);
        if(fits(out,font,px)) return;
    }
}
static void previous_copy(char (&line)[164],const CopyStatus &f) {
    if(!f.prior_uncertain && f.state!=FileState::unconfirmed) return;
    snprintf(line,sizeof line,"%s %08lX 未确认，请勿使用或删除",
             f.check_original(live->storage)?"原卡文件":"原编号",(unsigned long)f.uncertain_id);
}
static void exact_time(char (&buf)[25],int64_t ms);
static const char *read_issue() {
    return live->reader==ReadHealth::unresolved?"历史读取暂停，请联系维护人员":"历史读取中断，正在自动恢复";
}
static void paused_copy(lv_obj_t *parent,int x,int y,int w,const CopyStatus &f) {
    char msg[168],from[25]="不限",until[25]="不限";
    const bool old=f.check_original(live->storage);
    const bool compact=w<700;
    const bool waiting=!f.earlier && !f.close_fault && f.directory==ReadHealth::recovering && live->storage;
    const char *title=f.earlier?"两次导出未确认，本机导出暂停":
        waiting?"请勿拔卡，正在恢复本机导出":f.directory==ReadHealth::unresolved?"本机导出暂停，请联系维护人员":
        f.directory==ReadHealth::recovering?"存储不可用，本机导出暂停":"文件关闭失败，本机导出暂停";
    label(parent,x,y,w,title,waiting?sky:danger,&hc20);
    y+=compact?33:37;
    label(parent,x,y,w,old && !f.earlier?"请勿使用或删除原卡上同编号文件和目录":"请勿使用或删除下列编号的文件和目录",waiting?danger:ink,&hc18);
    auto pending_file=[&](bool original,unsigned long id,const char *what){
        snprintf(msg,sizeof msg,"%s  %08lX",original?"原卡文件":"文件编号",id);
        y+=compact?27:31;
        label(parent,x,y,190,msg,ink,&hc18);
        label(parent,x+196,y,w-196,what,ink,&hc18);
    };
    pending_file(old,f.uncertain_id,f.content==Contents::archive?"上次原始数据导出未确认":"上次图表导出未确认");
    if(f.earlier) pending_file(!live->storage || f.earlier_epoch!=Journal::epoch(),f.earlier_id,"此前未确认");
    y+=compact?27:30;
    if(f.range.from_ms) exact_time(from,f.range.from_ms);
    if(f.range.until_ms) exact_time(until,f.range.until_ms);
    int indent=0;
    if(!f.range.from_ms && !f.range.until_ms) strcpy(msg,"上次范围  ·  全部日期，含未校时记录");
    else if(compact) {
        indent=172;
        snprintf(msg,sizeof msg,"上次范围  ·  %s",zone_name());
        label(parent,x,y,indent-4,msg,muted,&hc16);
        snprintf(msg,sizeof msg,"从  %s",from);
        label(parent,x+indent,y,w-indent,msg,muted,&hc16);
        y+=23;
        snprintf(msg,sizeof msg,"至  %s%s",until,f.range.until_ms?"（不含）":"");
    } else snprintf(msg,sizeof msg,"上次范围  ·  %s   %s 至 %s%s",zone_name(),from,until,f.range.until_ms?"（不含）":"");
    label(parent,x+indent,y,w-indent,msg,muted,&hc16);
    label(parent,x,y+(compact?31:37),w,waiting?"可离开本页，恢复后请另存":f.directory==ReadHealth::unresolved?"请勿拔卡，请记录文件编号":"请联系维护人员检查存储卡",waiting?ink:muted,&hc18);
}
// Only the active page owns this meter. Update the fill without rebuilding
// the chart or replacing neighbouring touch targets.
static lv_obj_t *check_fill;
static lv_obj_t *check_meter(lv_obj_t *parent,int x,int y,const char *title) {
    label(parent,x,y,182,title,ink,&hc20);
    label(parent,x+186,y,272,live->simulated?"模拟导出  ·  可离开本页":"请勿拔卡  ·  可离开本页",muted,&hc18,LV_TEXT_ALIGN_RIGHT);
    auto track=box(parent,x,y+28,458,8,rule,4);
    check_fill=box(track,0,0,0,8,sky,4);
    return label(parent,x,y+65,458,"",sky,&hc18);
}
#include "chart_batch.inc"
static const char *point_title(Protocol protocol,int field) {
    if(protocol==Protocol::ec && field==2) return "电导温度";
    if(protocol==Protocol::ph && field==1) return "pH 仪温度";
    return lookup(protocol)->field[field].title;
}
#include "history_view.inc"
// Live, replay and range selection use large LVGL descriptors.
// Give each its own frame so the event callback can't reserve all three.
[[gnu::noinline]] static void draw_live(lv_layer_t *layer,const lv_area_t &area) {
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width=2;
    ChartBatch batch{layer};
    const int w=area.x2-area.x1-12,h=area.y2-area.y1-16;
    // Use one time origin for full and partial repaints between samples.
    const int64_t now=last_draw;
    const auto span=duration();
    const axis::LiveAxis xaxis(w,span);
    if(timebar.probing() && timebar.probe_ms<=now && now-timebar.probe_ms<=span) {
        line.color=lv_color_hex(probe_ink);
        line.p1.x=line.p2.x=area.x1+6+w-xaxis.offset(now-timebar.probe_ms);
        line.p1.y=area.y1;line.p2.y=area.y2;
        batch.segment(line);
    }
    for(int k=0;k<st.nvisible;k++) {
        int id=st.visible[k];
        const auto t=live->traces[id/width][id%width];
        line.color=lv_color_hex(line_color(k));
        if(live->samples[id/width].status==Status::suspended)
            line.color=lv_color_mix(line.color,lv_color_hex(bg),165);
        double low=INFINITY,high=-INFINITY;
        for(int i=0;i<t.used;i++) {
            auto p=t.at(i);
            if(!p.valid || p.ms<now-span) continue;
            if(p.value<low) low=p.value;
            if(p.value>high) high=p.value;
        }
        int px=0,py=0;
        bool last=false;
        int64_t prev_ms=0;
        for(int i=0;i<t.used;i++) {
            auto p=t.at(i);
            if(!p.valid || p.ms<now-span) {last=false; continue;}
            int x=area.x1+6+w-xaxis.offset(now-p.ms);
            int y=area.y1+8+(high>low?int(h*(high-p.value)/(high-low)):h/2);
            if(last && p.ms-prev_ms<=2000LL*live->config.sensors[id/width].period_s) {
                line.p1.x=px;line.p1.y=py;line.p2.x=x;line.p2.y=y;
                batch.segment(line);
            }
            if(!last || i==t.used-1 || !t.at(i+1).valid) {
                batch.marker(line.color,x,y);
            }
            px=x;py=y;last=true;prev_ms=p.ms;
        }
        if(timebar.probing()) {
            auto chosen=live->live_at(id/width,id%width,timebar.probe_ms);
            if(!chosen.valid || chosen.ms<now-span) continue;
            int x=area.x1+6+w-xaxis.offset(now-chosen.ms);
            int y=area.y1+8+(high>low?int(h*(high-chosen.value)/(high-low)):h/2);
            lv_draw_rect_dsc_t dot;lv_draw_rect_dsc_init(&dot);
            dot.radius=6;dot.bg_color=line.color;
            dot.border_width=2;dot.border_color=lv_color_hex(bg);
            lv_area_t mark{x-6,y-6,x+6,y+6};
            batch.point(dot,mark);
        }
    }
}
// Geometry follows the plot including both border pixels. The old rules
// stop one pixel before the right border, which the vertical rule owns.
[[gnu::noinline]] static void plot_grid(lv_layer_t *layer,const lv_area_t &a) {
    const int w=a.x2-a.x1,h=a.y2-a.y1;
    ChartBatch batch{layer};
    const auto c=lv_color_hex(rule);
    for(int j=0;j<=4;++j) {
        int y=a.y1+h*j/4;
        batch.fill(c,{a.x1,y,a.x2-1,y});
    }
    for(int j=0;j<=6;++j) {
        int x=a.x1+w*j/6;
        batch.fill(c,{x,a.y1,x,a.y2});
    }
}
static void chart_event(lv_event_t *e) {
    auto code=lv_event_get_code(e);
    if(code!=LV_EVENT_DRAW_MAIN) {
        if(st.nvisible && (code==LV_EVENT_PRESSED || code==LV_EVENT_RELEASED ||
                           (band.active && code==LV_EVENT_PRESSING))) chart_touch(e);
        return;
    }
    lv_area_t area;
    lv_obj_get_coords(canvas,&area);
    auto layer=lv_event_get_layer(e);
    plot_grid(layer,area);
    if(!st.nvisible) return;
    if(timebar.span) {draw_history(layer,area);if(band.active) draw_band(layer,area);return;}
    draw_live(layer,area);
}
static void no_sensor(lv_obj_t *root,int left) {
    int mid=(left+1024)/2;
    label(root,left,232,1024-left,"暂无 RS485 仪表",ink,&hc20,LV_TEXT_ALIGN_CENTER);
    label(root,left,271,1024-left,"接入仪表后即可查看读数与曲线",muted,&hc16,LV_TEXT_ALIGN_CENTER);
    key(root,mid-92,309,184,"接入传感器",connect,true);
}
static void range_label(int64_t view_ms) {
    char flex[44]="时间范围";
    if(view_ms) {
        auto mins=(view_ms+30000)/60000;
        if(view_ms<60000) snprintf(flex,sizeof flex,"%lld 秒",(long long)(view_ms/1000));
        else if(mins>=1440 && mins%1440==0) snprintf(flex,sizeof flex,"%lld 天",(long long)(mins/1440));
        else if(mins>=1440) snprintf(flex,sizeof flex,"%.1f 天",double(view_ms)/day_ms);
        else if(view_ms>=hour_ms && view_ms%60000) {
            auto sec=int(view_ms/1000);
            snprintf(flex,sizeof flex,"%02d:%02d:%02d",sec/3600,sec/60%60,sec%60);
        }
        else if(mins>=60 && mins%60) snprintf(flex,sizeof flex,"%lld时%02lld分",(long long)(mins/60),(long long)(mins%60));
        else if(mins>=60) snprintf(flex,sizeof flex,"%lld 小时",(long long)(mins/60));
        else if(view_ms%60000 && view_ms<3600000)
            snprintf(flex,sizeof flex,"%lld分%02lld秒",(long long)(view_ms/60000),(long long)(view_ms/1000%60));
        else snprintf(flex,sizeof flex,"%lld 分钟",(long long)mins);
    }
    const char *name=flex;
    for(int i=0;i<11;i++) if(spans[i]==view_ms) name=span_names[i];
    text(chart_span,name,sky);
}
// Share both existing fonts. Large tabular figures and compact unit text
// share a baseline, with no extra label or bitmap per reading.
static const lv_font_t *instrument_font() {
    static lv_font_t f{};
    if(!f.get_glyph_dsc) {
        lv_font_t copy=lv_font_montserrat_28;
        copy.fallback=&hc16;
        copy.get_glyph_dsc=[](const lv_font_t *font,lv_font_glyph_dsc_t *d,uint32_t c,uint32_t next) {
            if((c<'0'||c>'9')&&c!='-'&&c!='.')return false;
            return lv_font_montserrat_28.get_glyph_dsc(font,d,c,next);
        };
        f=copy;
    }
    return &f;
}
static void reading_text(lv_obj_t *obj,const char *s,uint32_t c,bool pale) {
    if(strcmp(lv_label_get_text(obj),s)) {
        auto font=instrument_font();
        int spacing=0;
        if(!fits(s,font,170)) {
            // Tighten just the long readouts before reducing the figures.
            lv_point_t size{};
            lv_text_get_size(&size,s,font,-1,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
            if(size.x<=174)spacing=-1;
            else font=fits(s,&hc20,170)?&hc20:&hc18;
        }
        if(lv_obj_get_style_text_letter_space(obj,LV_PART_MAIN)!=spacing)
            lv_obj_set_style_text_letter_space(obj,spacing,0);
        if(lv_obj_get_style_text_font(obj,LV_PART_MAIN)!=font) {
            lv_obj_set_style_text_font(obj,font,0);
            lv_obj_set_style_pad_top(obj,(33-font->line_height)/2,0);
        }
    }
    text(obj,s,pale?c:c==ink?card_text:c==danger?card_alarm:0xd4d4d4);
}
// Only instantiate the controls here. Plotting, live refresh and touch
// processing keep their speed-oriented build profile.
HC7_COMPACT static void dashboard(lv_obj_t *root) {
    int list[slots*width]{};
    int n=ids(list);
    if(!n) {timebar.full=false;no_sensor(root,0);return;}
    if(st.offset>=n) st.offset=0;
    auto &u=timebar;
    bool full=u.full;
    bool point=u.cursor>=0 || u.probing();
    bool replay=u.span || point;
    bool all_off=true;
    for(int i=0;i<n;i++) if(live->samples[list[i]/width].status!=Status::suspended) all_off=false;
    if(!full) {
        static const char *period_titles[]={"全段均值","全段最小值","全段最大值","全段末值"};
        static const char *bucket_titles[]={"选点均值","选点最小值","选点最大值","选点末值"};
        const char *heading=u.cursor>=0?bucket_titles[int(u.mode)]:u.probing()?"回放时刻值":
            u.span?period_titles[int(u.mode)]:all_off?"全部停采":live->simulated?"当前模拟值":"当前实测";
        reading_title=heading;
        if(n>5 && st.nvisible) {
            int elsewhere=st.nvisible;
            for(int j=st.offset;j<n && j<st.offset+5;++j) elsewhere-=selected(list[j])>=0;
            char menu[72];
            snprintf(menu,sizeof menu,elsewhere?"%s\n图例 本页%d条":"%s\n图例 共%d条",heading,st.nvisible-elsewhere);
            auto k=key(root,12,56,129,menu,show_legend,false,ink,&hc16);
            lv_obj_set_style_pad_top(k,4,0);
            lv_obj_set_style_pad_bottom(k,3,0);
            lv_obj_set_style_pad_right(k,20,0);
            lv_obj_set_style_text_line_space(k,2,0);
            lv_obj_add_event_cb(k,plate::expand_values,LV_EVENT_DRAW_MAIN_END,nullptr);
        } else label(root,18,80,124,heading,ink,&hc20);
        if(n>5) {
            bool more=st.offset+5<n;
            unsigned above=0,below=0;
            for(int j=0;j<n;j++) if(j<st.offset || j>=st.offset+5) {
                int point=list[j];
                if(selected(point)>=0)(j<st.offset?above:below)|=1u<<focus_set.slot(point);
            }
            auto page=[&](int x,const char *arrow,int id,unsigned mask) {
                char line[24];
                if(mask) snprintf(line,sizeof line,"%s\n%d条",arrow,__builtin_popcount(mask));
                auto b=key(root,x,56,52,mask?line:arrow,id,false,id?ink:inactive,mask?&hc16:&hc18);
                if(mask) {
                    lv_obj_set_style_pad_top(b,2,0);
                    lv_obj_set_style_pad_bottom(b,6,0);
                    plate::route(b,mask);
                }
            };
            page(145,"▲",st.offset?prev:0,above);
            page(203,"▼",more?next:0,below);
        }
        for(int i=0;i<5 && st.offset+i<n;i++) {
            int id=list[st.offset+i], k=selected(id);
            int index=id/width;
            auto &s=live->config.sensors[index];
            uint32_t c=k<0?muted:colors[focus_set.slot(id)];
            bool pale=!st.night;
            auto card=box(root,12,110+i*84,248,77,pale?0xe9e9e9:k<0?0x101010:0x212121,0,toggle+id);
            if(k>=0)plate::track(card,c);
            constexpr int row_y=21;
            const char *title=point_title(s.protocol,id%width);
            label(card,16,row_y,96,title,pale?ink:card_text,&hc18);
            char address[24];
            snprintf(address,sizeof(address),"地址 %u",s.address);
            label(card,109,row_y,72,address,pale?muted:0xcdcdcd,&hc16,LV_TEXT_ALIGN_RIGHT);
            // Use the symbol label itself as the solid circular indicator.
            // Its entire parent remains the only selection target.
            const uint32_t circle=k<0?(pale?0x505050:0x555555):c;
            const uint32_t tick=k<0?card_text:st.night?0x151515:card_text;
            auto mark=label(card,202,38,34,k<0?LV_SYMBOL_PLUS:LV_SYMBOL_OK,tick,&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
            lv_obj_set_y(mark,21);lv_obj_set_height(mark,34);
            lv_obj_set_style_pad_top(mark,17-lv_font_montserrat_16.line_height/2,0);
            lv_obj_set_style_radius(mark,17,0);
            lv_obj_set_style_bg_color(mark,lv_color_hex(circle),0);
            lv_obj_set_style_bg_opa(mark,LV_OPA_COVER,0);
            // Keep the original 195 × 33 transfer footprint. The numeric
            // font occupies 30 px; limit its generic italic overhang.
            auto value=values[i]=label(card,11,55,195,"",ink,instrument_font());
            lv_obj_add_event_cb(value,key_extent,LV_EVENT_REFR_EXT_DRAW_SIZE,nullptr);
            lv_obj_set_size(value,195,33);
            lv_obj_set_y(value,39);
            lv_obj_set_style_pad_left(value,5,0);
            lv_obj_set_style_pad_top(value,1,0);
            lv_obj_refresh_ext_draw_size(value);
            value_ids[i]=id;
        }
    }
    const auto frame=chart::bounds(full,false);
    int left=frame.x, span_px=frame.right-left, top=frame.y-32;
    if(full && band.active) band_header(root);
    else {
        int mode_w=full?64:78;
        auto mode=box(root,left,top-24,2*mode_w+2,48,panel,0);
        auto option=[&](int x,const char *name,bool active,int action) {
            bool clear=action==playback && u.cursor>=0;
            auto b=box(mode,x,0,mode_w,48,active?sky:button,0,active && !clear?0:action);
            label(b,0,24,mode_w,name,active?bg:muted,&hc18,LV_TEXT_ALIGN_CENTER);
        };
        option(0,all_off?"停采":"实时",!replay,live_time);
        option(mode_w+2,u.cursor>=0?"回全段":"回放",replay,playback);
        auto range=box(root,full?157:left+169,top-24,140,48,button,11,time_menu);
        chart_span=label(range,3,24,106,"",sky,&hc18,LV_TEXT_ALIGN_CENTER);
        range_label(u.span?u.span:st.nvisible?duration():0);
        label(range,107,24,28,LV_SYMBOL_DOWN,sky,&lv_font_montserrat_16,LV_TEXT_ALIGN_CENTER);
        auto tools=key(root,full?890:896,top-24,full?114:108,full?"退出全屏":"操作",full?full_chart:chart_menu);
        if(!full)plate::with_icon(tools,plate::adjust);
        if(full) {
            if(live->simulated) label(root,304,top,71,"离线模拟",sky,&hc16);
            if(st.nvisible && live->storage && live->network.synced)
                key(root,380,top-24,96,"选择区间",select_span,false,sky);
            if(st.nvisible) {
                key(root,482,top-24,58,"图例",show_legend);
                key(root,546,top-24,58,live->download.paused()?"故障":"导出",chart_download,false,live->download.paused()?danger:ink);
            }
        }
        int start=full?608:left+316;
        int room=(full?882:884)-start;
        bool two=u.span || u.probing();
        runtime=label(root,start,two?top-11:top,room,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        if(two) chart_detail=label(root,start,top+11,room,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    int y=frame.y,end=frame.bottom,h=end-y;
    if(st.nvisible==1) {
        for(int j=0;j<3;j++) ordinate[j]=label(root,left-5,y+10+(h-20)*j/2,87,"",ink,&hc16,LV_TEXT_ALIGN_RIGHT);
        if(!full && focus_set.id>=0 && focus_set.revision==live->config_revision)
            key(root,left,y+h/4-24,84,"恢复选线",restore_focus,false,sky,&hc16);
        left=chart::bounds(full,true).x;span_px=frame.right-left;
    }
    canvas=box(root,left,y,span_px+1,h+1,0);
    lv_obj_set_style_bg_opa(canvas,LV_OPA_TRANSP,0);
    lv_obj_add_event_cb(canvas,chart_event,LV_EVENT_ALL,nullptr);
    if(st.nvisible==0) label(root,353,305,580,"请选择左侧测点",muted,&hc18,LV_TEXT_ALIGN_CENTER);
    for(int j=0;j<3;j++) ticks[j]=label(root,left+j*span_px/3-(j?90:0),end+20,180,"",muted,&hc16,j?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT);
    ticks[3]=label(root,840,end+20,164,u.span?"":"现在",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    if(u.span) {
        const char *msg=live->medium==Media::isolated?"SD 卡已隔离，请联系维护人员":!live->storage?"存储不可用":!live->network.synced?"请到设置中的「现场时间」校时":live->reader!=ReadHealth::ready && (!u.result || !u.result->ok)?read_issue():!u.result?"正在读取历史记录":
                        !u.result->ok?"读取失败":!plotted(*u.result)?(has_failures(*u.result)?"仅有采集错误，可导出入库记录":"该时段没有记录"):nullptr;
        if(msg && st.nvisible) {
            label(canvas,0,h/2-21,span_px,msg,live->reader==ReadHealth::unresolved?danger:muted,&hc20,LV_TEXT_ALIGN_CENTER);
            if(!band.active) key(canvas,span_px/2-82,h/2+10,164,"回到实时",live_time,false,sky);
        }
    }
    if(st.nvisible) lv_obj_add_flag(canvas,LV_OBJ_FLAG_CLICKABLE);
    if(u.popup) chart_controls(root);
}
static void rail(lv_obj_t *root) {
    auto div=box(root,214,60,796,466,bg);
    lv_obj_set_style_bg_opa(div,LV_OPA_TRANSP,0);
    lv_obj_add_event_cb(div,plate::guides,LV_EVENT_DRAW_MAIN_END,nullptr);
    for(int k=0;k<4;k++) {
        // A step number is the clickable surface. Its caption is the only
        // child and passes taps through. The position stays fixed on entry.
        static const char *const ordinal[]={"01","02","03","04"};
        bool on=st.section==k;
        auto b=label(root,12,96+k*67,190,ordinal[k],on?0x78ccff:muted,&hc16);
        lv_obj_set_y(b,68+k*67);lv_obj_set_height(b,56);
        lv_obj_set_style_pad_left(b,14,0);
        const int top=28-hc16.line_height/2;
        lv_obj_set_style_pad_top(b,top,0);
        lv_obj_set_style_bg_color(b,lv_color_hex(on?side_face:panel),0);
        lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
        tap_style(b,side+k,on && !st.night);
        lv_obj_add_event_cb(b,action,LV_EVENT_CLICKED,reinterpret_cast<void*>(intptr_t(side+k)));
        if(on)plate::edge(b,sky);
        label(b,39,28-top,130,sections[k],on?side_text:ink);
    }
}
static int count_bus();
// Bound the XIP footprint of forms. One-shot dispatch and rebuild have
// their own size attributes. Keep the graph and refresh loop at normal speed.
#if defined(ESP_PLATFORM) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("Os")
#endif
static void board_page(lv_obj_t *root) {
    const auto &cfg=live->config;
    int bound=0;
    for(const auto &b:cfg.bindings) if(b.load!=Load::unused) ++bound;
    char serial[80],meters[56],outputs[56],pins[64],contacts[40];
    snprintf(contacts,sizeof contacts,"已配置 %d / 2",int(cfg.tank[0]!=LowLevel::unused)+int(cfg.tank[1]!=LowLevel::unused));
    snprintf(serial,sizeof serial,"J5 / J6  共用 RS485   ·   %lu bps",static_cast<unsigned long>(cfg.baud));
    snprintf(pins,sizeof pins,"发送 GPIO %d     接收 GPIO %d",board::tx,board::rx);
    snprintf(meters,sizeof meters,"已配置 %d 台",count_bus());
    snprintf(outputs,sizeof outputs,"已绑定 %d / %d",bound,channels);
    label(root,238,87,260,"B22 外设板",ink,&hc20);
    label(root,564,87,432,"微雪 ESP32-P4 · 7B     /     1024 × 600",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    auto row=[&](int k,const char *title,const char *detail,const char *state,const char *verb,int id) {
        const int y=121+k*107;
        label(root,287,y+32,303,title,ink,&hc20);
        label(root,287,y+63,303,detail,muted,&hc16);
        label(root,594,y+47,185,state,ink,&hc18);
        key(root,782,y+23,214,verb,id,false,sky);
    };
    row(0,"仪表接口",serial,meters,"管理仪表",connect);
    row(1,"开关量输入","J7  DI1 / DI2  干接点",contacts,"设置输入",1100);
    row(2,"输出通道","4 路开关 · 2 路 PWM",outputs,"配置输出",side+3);
    label(root,242,482,340,"RS485    UART1    8N1",ink,&hc18);
    label(root,607,482,380,pins,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
}
static const uint32_t speeds[]={1200,2400,4800,9600,19200,38400,57600,115200};
static const char *numbers(char (&s)[40],unsigned mask);
#include "probe_view.inc"
#include "protocol_book.inc"
#include "archive_timing_view.inc"
static void volume(lv_obj_t *root,const Config &cfg) {
    uint32_t bytes=daily_bytes(cfg);
    if(!bytes) return;
    char buf[80];
    if(live->medium==Media::isolated) {
        label(root,560,87,433,"记录写入已停止，请联系维护人员",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        return;
    }
    const auto basis=bytes!=daily_bytes(live->config)?"保存后全机预计":"全机预计入库";
    snprintf(buf,sizeof(buf),"%s   %.2f %s / 天",basis,bytes/(bytes>=1000000?1000000.:1000.),bytes>=1000000?"MB":"kB");
    auto cap=headroom(cfg,live->medium,live->health.disk_total,live->health.disk_used);
    if(cap.warn()) snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"    余量不足 %d 天",cap.days+1);
    label(root,560,87,433,buf,cap.warn()?danger:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
}
static void sensors(lv_obj_t *root,bool plan) {
    if(plan && !live->config_fault) volume(root,live->config);
    if(plan && !live->config_fault) timing_button(root);
    label(root,240,87,plan?110:390,plan?"采样计划":"RS485 仪表",ink,&hc20);
    if(!plan) key(root,430,62,180,"开关量 DI1 / DI2",1100,false,sky);
    if(!plan && !live->config_fault) key(root,628,62,171,"查找地址",scan_start,false,sky);
    if(!plan && !live->config_fault) key(root,817,62,176,"添加仪表",add,true);
    int n=0;
    for(auto &s:live->config.sensors) if(lookup(s.protocol)) ++n;
    if(!n) {
        if(plan) no_sensor(root,215);
        else {
            label(root,240,175,600,"当前总线还没有仪表",ink);
            label(root,240,216,735,"J5 与 J6 共用总线，每台仪表需要不同的地址。",muted,&hc16);
        }
        if(st.message) label(root,240,503,450,st.message,sky,&hc16);
        return;
    }
    box(root,228,126,765,40,header_face);
    label(root,242,146,180,"仪表",header_text,&hc16);
    if(plan) {
        label(root,580,146,88,"入库",header_text,&hc16);
        label(root,681,146,75,"参数",header_text,&hc16);
    }
    label(root,plan?379:419,146,86,"地址",header_text,&hc16);
    label(root,plan?467:524,146,108,plan?"采样":"共用波特率",header_text,&hc16);
    label(root,plan?757:669,146,105,"通信状态",header_text,&hc16);
    int row=0;
    for(int i=0;i<slots;i++) {
        auto &s=live->config.sensors[i];
        auto m=lookup(s.protocol);
        if(!m) continue;
        if(row++<st.offset || row>st.offset+5) continue;
        int y=181+(row-st.offset-1)*59;
        char buf[32];
        bool just=st.saved==i+1;
        if(just && plan) box(root,229,y-4,627,52,panel,8);
        else if((row-st.offset)%2)box(root,228,y-2,627,48,panel);
        if(just) box(root,229,y+3,4,40,sky,2);
        label(root,242,y+22,160,m->name,just?sky:ink);
        snprintf(buf,sizeof(buf),"%u",s.address);
        label(root,plan?385:425,y+22,76,buf);
        if(plan) snprintf(buf,sizeof(buf),"%u 秒",s.period_s);
        else snprintf(buf,sizeof(buf),"%lu",static_cast<unsigned long>(live->config.baud));
        label(root,plan?467:524,y+22,108,buf);
        if(plan) {
            snprintf(buf,sizeof(buf),"%u 秒",s.persist_s);
            label(root,580,y+22,97,buf);
            snprintf(buf,sizeof(buf),"%u / %u",unsigned(__builtin_popcount(s.selected)),m->count);
            label(root,681,y+22,73,buf);
            states[i]=label(root,757,y+22,103,"",ink,&hc16);
        } else states[i]=label(root,669,y+22,150,"");
        key(root,864,y-2,129,live->config_fault?"查看":plan?"编辑计划":"编辑",edit+i,false,sky);
    }
    if(st.offset) key(root,714,478,130,"上一页",prev);
    if(st.offset+5<n) key(root,862,478,131,"下一页",next);
    if(plan && st.paused_by_period && !live->config_fault && !st.pending) {
        char hint[128],ids[40];
        snprintf(hint,sizeof hint,"计划 %s 仍停用",numbers(ids,st.paused_by_period));
        if(st.message) label(root,240,482,280,st.message,ink,&hc16);
        label(root,240,st.message?511:502,274,hint,danger,&hc16);
        key(root,522,478,169,"查看停用计划",nav+4,false,sky);
    } else if(!plan &&
       !live->config_fault && (st.restore_baud || st.paused_by_bus) && !st.pending) {
        char hint[128],ids[40];
        if(st.restore_baud) {
            snprintf(hint,sizeof hint,"改回 %lu bps",(unsigned long)st.restore_baud);
            key(root,520,478,180,hint,restore_speed,false,sky);
        } else key(root,520,478,180,"查看停用计划",nav+4,false,sky);
        if(st.paused_by_bus) snprintf(hint,sizeof hint,"计划 %s 仍停用",numbers(ids,st.paused_by_bus));
        else strcpy(hint,"请逐台检查通信");
        if(st.message) label(root,240,486,275,st.message,sky,&hc16);
        label(root,240,st.message?513:502,275,hint,muted,&hc16);
    } else if(st.message) label(root,240,503,450,st.message,sky,&hc16);
}

static void counter(lv_obj_t *p,int x,int y,const char *title,unsigned val,int dec,int inc) {
    char v[18];snprintf(v,sizeof(v),"%u",val);
    label(p,x,y,280,title,muted,&hc16);
    bool low=val<=(dec==baud_minus?1200u:1u);
    bool high=val>=(dec==reduce?247u:dec==slower?3600u:dec==shorter?36000u:115200u);
    key(p,x,y+24,60,"−",low?0:dec,false,low?inactive:ink);
    int kind=dec==reduce?0:dec==slower?1:dec==shorter?2:3;
    auto b=box(p,x+66,y+24,128,48,ink,0,number+kind);
    label(b,0,24,128,v,bg,&hc20,LV_TEXT_ALIGN_CENTER);
    key(p,x+200,y+24,60,"+",high?0:inc,false,high?inactive:ink);
}
static int count_bus() {
    int n=0;
    for(auto &s:live->config.sensors) if(lookup(s.protocol)) ++n;
    return n;
}
// Only the four margins are visible. Read final coordinates at draw time:
// keyboard and plan dialogs may change their vertical position after creation.
static void dim_margins(lv_event_t *event) {
    auto b=static_cast<lv_obj_t*>(lv_event_get_current_target(event));
    auto layer=lv_event_get_layer(event);
    lv_draw_fill_dsc_t d;lv_draw_fill_dsc_init(&d);
    d.opa=LV_OPA_70;d.color=lv_color_hex(0);
    lv_area_t outer,at;
    lv_obj_get_coords(b,&outer);
    auto panel=lv_obj_get_child(b,0);
    if(!panel || lv_obj_has_flag(panel,LV_OBJ_FLAG_HIDDEN) ||
       lv_obj_get_style_bg_opa(panel,LV_PART_MAIN)!=LV_OPA_COVER) {
        lv_draw_fill(layer,&d,&outer);return;
    }
    lv_obj_get_coords(panel,&at);
    auto dim=[&](int x,int y,int x2,int y2) {
        if(x>x2 || y>y2)return;
        const lv_area_t rect{x,y,x2,y2};
        lv_draw_fill(layer,&d,&rect);
    };
    dim(outer.x1,outer.y1,outer.x2,at.y1-1);
    dim(outer.x1,at.y2+1,outer.x2,outer.y2);
    dim(outer.x1,at.y1,at.x1-1,at.y2);
    dim(at.x2+1,at.y1,outer.x2,at.y2);
    // Complete the obscured page before queuing the dialog's glyphs.
    finish_backdrop(event);
}
static lv_obj_t *modal(lv_obj_t *root,int w,int h) {
    auto b=box(root,0,0,1024,600,ink);
    lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(b,LV_OPA_TRANSP,0);
    lv_obj_add_event_cb(b,dim_margins,LV_EVENT_DRAW_MAIN,nullptr);
    auto p=box(b,(1024-w)/2,(600-h)/2,w,h,st.night?0x131313:0xffffff);
    return p;
}
static void keypad(lv_obj_t *root) {
    if(st.keypad==4) {
        auto p=modal(root,518,270);
        label(p,24,39,465,"总线波特率  /  bps",ink,&hc20);
        for(int i=0;i<8;i++) {
            char buf[24];snprintf(buf,sizeof(buf),"%lu",static_cast<unsigned long>(speeds[i]));
            key(p,24+120*(i%4),79+60*(i/4),110,buf,digit+i,st.draft.baud==speeds[i]);
        }
        key(p,384,201,110,"取消",dismiss);
        return;
    }
    auto p=modal(root,368,452);
    const char *names[]={"仪表地址","采样周期（秒）","入库周期（秒）"};
    label(p,22,33,228,names[st.keypad-1],ink,&hc20);
    key(p,250,12,96,"取消",dismiss);
    char buf[30];snprintf(buf,sizeof(buf),"%u",st.input);
    label(p,24,97,306,st.typed?buf:"",sky,&hc20,LV_TEXT_ALIGN_RIGHT);
    box(p,24,121,320,2,sky);
    for(int k=0;k<9;k++) {
        snprintf(buf,sizeof(buf),"%d",k+1);
        key(p,22+111*(k%3),136+59*(k/3),101,buf,digit+k+1);
    }
    key(p,22,313,101,"清空",clear);
    key(p,133,313,101,"0",digit);
    key(p,244,313,101,"确定",accept,true);
    label(p,22,404,324,st.message?st.message:st.keypad==1?"1–247":st.keypad==2?"1–3600 秒":"1–36000 秒",st.message?danger:muted,&hc16);
}
static bool suggestion(Sensor &proposal) {
    auto err=validate(st.draft);
    if(err!=Error::overloaded && err!=Error::bad_window) return false;
    uint16_t min=minimum_period(st.draft,st.index);
    if(!min) return false;
    const auto &original=st.draft.sensors[st.index];
    proposal=original;
    if(proposal.period_s<min) proposal.period_s=min;
    if(proposal.persist_s<proposal.period_s) proposal.persist_s=proposal.period_s;
    Config candidate=st.draft;
    candidate.sensors[st.index]=proposal;
    return validate(candidate)==Error::ok;
}
static bool bus_interruption(unsigned except) {
    for(int i=0;i<plans;i++) if(!(except&(1u<<i)) && live->config.rules[i].enabled) return true;
    return false;
}
static void bus_dependencies(lv_obj_t *root) {
    char text[128];
    unsigned mask=st.bus_mask;
    label(root,240,83,717,"共用串口的自动计划",ink,&hc20);
    snprintf(text,sizeof text,"地址 %u 与下列计划共用 J5 / J6 串口   ·   %lu 改为 %lu bps 前需停用",
             st.draft.sensors[st.index].address,
             (unsigned long)live->config.baud,(unsigned long)st.draft.baud);
    label(root,240,126,753,text,sky,&hc18);
    label(root,240,172,300,"已启用计划",muted,&hc16);
    label(root,545,172,237,"仪表地址",muted,&hc16);
    label(root,814,172,183,"动作编号",muted,&hc16);
    box(root,240,191,753,1,rule);
    int y=212;
    for(int i=0;i<plans;i++) if(mask&(1u<<i)) {
        const auto &r=live->config.rules[i];
        snprintf(text,sizeof text,"计划 %02d    %s",i+1,r.name);
        label(root,240,y,285,text);
        text[0]=0;
        for(int j=0;j<r.count;j++) {
            bool unique=true;
            for(int k=0;k<j;k++) if(r.when[k].address==r.when[j].address) unique=false;
            if(unique) snprintf(text+strlen(text),sizeof(text)-strlen(text),"%s%u",*text?" / ":"",r.when[j].address);
        }
        label(root,545,y,239,text);
        text[0]=0;
        for(int j=0;j<actions;j++) if(r.mask&(1u<<j))
            snprintf(text+strlen(text),sizeof(text)-strlen(text),"%s%d",*text?"   ":"",j+1);
        label(root,814,y,183,text,ink,&hc16);
        y+=32;
    }
    if(!st.message) label(root,240,407,753,"停用立即生效。仪表修改保留在草稿中，通信恢复后须手动启用计划。",muted,&hc16);
    if(st.message) label(root,240,439,753,st.message,danger,&hc16);
    else if(bus_interruption(mask)) label(root,240,439,753,"其他计划保持启用，但本轮动作会中断，间隔重新计时",danger,&hc16);
    snprintf(text,sizeof text,"确认停用 %u 项计划",unsigned(__builtin_popcount(mask)));
    key(root,240,466,238,st.submitting?"正在停用":st.bus_retry?"重试停用":text,st.submitting?0:disarm_bus,false,danger);
    key(root,654,466,161,"返回编辑",st.submitting?0:back);
}
static void period_effects(lv_obj_t *root,unsigned excluded,bool review);
static void period_rows(lv_obj_t *root);
static lv_obj_t *period_status;
static void refresh_period_status();
static void period_dependencies(lv_obj_t *root) {
    const auto &sensor=st.draft.sensors[st.index];
    const unsigned old=live->config.sensors[st.index].period_s, next=sensor.period_s;
    char b[144];
    snprintf(b,sizeof b,"%s   地址 %u    /    受影响的自动计划",lookup(sensor.protocol)->name,sensor.address);
    label(root,240,85,753,b,ink,&hc20);
    snprintf(b,sizeof b,"采样周期   %u 秒 → %u 秒",old,next);
    label(root,240,131,345,b,sky,&hc18);
    snprintf(b,sizeof b,"读数有效期   %u 秒 → %u 秒",2*old,2*next);
    label(root,605,131,388,b,sky,&hc18,LV_TEXT_ALIGN_RIGHT);
    period_rows(root);
    period_effects(root,st.bus_mask,true);
    label(root,240,437,753,st.message?st.message:"先停用，再保存采样设置。取消修改不会恢复计划。",st.message?danger:ink,&hc16);
    snprintf(b,sizeof b,st.bus_retry?"重试停用 %u 项计划":"停用 %u 项计划",unsigned(__builtin_popcount(st.bus_mask)));
    key(root,240,466,216,st.submitting?"正在停用":b,st.submitting?0:disarm_bus,false,danger);
    key(root,832,466,161,"返回编辑",st.submitting?0:back);
}
static void unconfirmed_meter(char (&out)[152],int i) {
    const auto &old=live->config.sensors[i],&next=live->attempted.sensors[i];
    auto target=live->attempted.baud;
    if(!target) strcpy(out,"配置读取失败");
    else if(target!=live->config.baud) {
        snprintf(out,sizeof out,"共用串口  %lu → 拟改 %lu bps",(unsigned long)live->config.baud,(unsigned long)target);
        if(next.address!=old.address) {
            auto k=strlen(out);
            snprintf(out+k,sizeof out-k,"   /   拟用地址 %u",next.address);
        }
    }
    else if(!lookup(next.protocol)) strcpy(out,"拟移除此表");
    else if(next.address!=old.address) snprintf(out,sizeof out,"本机地址设置  %u → 拟改 %u",old.address,next.address);
    else if(next.protocol!=old.protocol) snprintf(out,sizeof out,"拟更换为%s",lookup(next.protocol)->name);
    else if(next.period_s!=old.period_s) snprintf(out,sizeof out,"采样周期  %u → 拟改 %u 秒",old.period_s,next.period_s);
    else strcpy(out,"拟更改采样参数");
}
static const char *check_meter(int i) {
    if(!lookup(live->attempted.sensors[i].protocol))
        return "重启后到传感器接入，核对仪表清单和配置状态";
    if(live->attempted.baud!=live->config.baud) return "重启控制器，在传感器接入核对速率并逐台试读";
    if(live->attempted.sensors[i].address!=live->config.sensors[i].address)
        return "重启控制器，在传感器接入扫描地址并试读";
    return "重启控制器，核对仪表和采样计划";
}
static const char *capture_scope() {
    int n=0,k=0;
    for(int i=0;i<slots;i++) if(lookup(live->config.sensors[i].protocol)) {
        ++n;k+=live->samples[i].status==Status::suspended;
    }
    return k==n?"全部仪表已停采":k==1?"仅本表停采":"部分仪表已停采";
}
static bool needs_trial(const Display &d) {
    if(st.tab!=1 || st.section!=1) return false;
    const auto &s=st.draft.sensors[st.index];
    return st.from_scan || instrument(s.protocol) || rebound(d.config.sensors[st.index],s);
}
// Removal always concerns the committed slot. A disabled plan still owns
// its source until the operator changes the condition or removes the plan.
static unsigned meter_refs(int index) {
    unsigned mask=0;
    for(int i=0;i<plans;i++) {
        auto &r=live->config.rules[i];
        for(int j=0;j<r.count && j<criteria;j++) if(source(live->config,r.when[j])==index) {
            mask|=1u<<i;
            break;
        }
    }
    return mask;
}
static bool linked_meter_plan(int id) {return id>=meter_plan && id<meter_plan+plans;}
static void removal_review(lv_obj_t *root,unsigned refs) {
    auto &s=live->config.sensors[st.index];
    auto m=lookup(s.protocol);
    char line[80];
    snprintf(line,sizeof line,"%s    地址 %u",m->name,s.address);
    label(root,240,79,388,line,ink,&hc20);
    label(root,648,79,345,"自动计划引用中，无法移除",danger,&hc18,LV_TEXT_ALIGN_RIGHT);
    label(root,240,116,753,"请先修改下列条件或移除相应计划。停用仍会保留引用。",muted,&hc16);
    int y=167;
    for(int i=0;i<plans;i++) if(refs&(1u<<i)) {
        auto &r=live->config.rules[i];
        box(root,240,y-24,612,48,panel);
        snprintf(line,sizeof line,"计划 %02d%s%s",i+1,*r.name?"   ":"",r.name);
        label(root,252,y,212,line,ink,&hc16);
        label(root,474,y,66,r.enabled?"已启用":"已停用",r.enabled?ink:muted,&hc16);
        // Keep condition numbers even when upper and lower bounds use the same metric.
        unsigned used=0;
        strcpy(line,"条件 ");
        for(int j=0;j<r.count && j<criteria;j++) if(source(live->config,r.when[j])==st.index) {
            size_t n=strlen(line);
            snprintf(line+n,sizeof line-n,"%s%d",used?"、":"",j+1);
            used|=1u<<r.when[j].metric;
        }
        size_t cut=strlen(line);
        for(int j=0;j<m->count;j++) if(used&(1u<<j)) {
            size_t n=strlen(line);
            int added=snprintf(line+n,sizeof line-n,"%s%s",n==cut?"   ":" / ",m->field[j].title);
            if(added<0 || size_t(added)>=sizeof line-n || !fits(line,&hc16,285)) {line[cut]=0;break;}
        }
        label(root,552,y,288,line,ink,&hc16);
        key(root,862,y-24,131,"编辑计划",meter_plan+i,false,sky);
        y+=53;
    }
    key(root,832,466,161,"返回编辑",back);
}
static void editor(lv_obj_t *root) {
    const auto &s=(live->config_fault||st.mode==2)?live->config.sensors[st.index]:st.draft.sensors[st.index];
    auto m=lookup(s.protocol);
    char title[88];
    bool plan=st.section==2;
    bool existing=lookup(live->config.sensors[st.index].protocol)!=nullptr;
    if(live->config_fault) {
        bool affected=existing && live->samples[st.index].status==Status::suspended && live->attempted.baud;
        label(root,240,87,719,"仪表配置 · 只读副本",affected?ink:danger,&hc20);
        if(affected) {
            char note[152];unconfirmed_meter(note,st.index);
            label(root,240,185,747,note,ink,&hc18);
            snprintf(note,sizeof note,"配置未确认    /    %s    /    自动调度已停止",capture_scope());
            label(root,240,226,747,note,danger,&hc18);
            label(root,240,474,575,check_meter(st.index),ink,&hc16);
            label(root,240,505,575,lookup(live->attempted.sensors[st.index].protocol)?
                  "在设备调试确认新应答，再核对自动计划":"若仪表仍在，先核对配置副本，再决定是否重新移除",muted,&hc16);
        } else if(live->decision.stopped)
            label(root,240,486,572,live->recoverable?"计划已停用，请到自动计划核对旧副本":
                "配置未确认，调度已停止。重启后核对",danger,&hc16);
        else if(st.message) label(root,240,486,572,st.message,danger,&hc16);
        if(m && existing) {
            snprintf(title,sizeof(title),"%s    地址 %u    %lu bps",m->name,s.address,(unsigned long)live->config.baud);
            label(root,240,affected?138:148,738,title,ink,&hc20);
            snprintf(title,sizeof(title),"副本记录    每 %u 秒采样    每 %u 秒入库",s.period_s,s.persist_s);
            if(!affected) label(root,240,198,745,title);
            for(int j=0;j<m->count;j++) {
                bool yes=s.selected&(1<<j);
                int y=affected?274+j*39:254+j*43;
                label(root,240,y,205,m->field[j].title,yes?ink:muted);
                label(root,462,y,150,m->field[j].unit,muted);
                label(root,665,y,218,yes?"已选":"未选",yes?ink:muted);
            }
        }
        key(root,832,466,161,"返回",back);
        return;
    }
    if(st.mode==4) {if(plan) period_dependencies(root);else bus_dependencies(root);return;}
    if(st.mode==2) {
        if(!existing || st.period_revision!=live->config_revision) {
            label(root,240,85,753,"配置已变化，请重新选择仪表",danger,&hc20);
            key(root,832,466,161,"返回列表",side+1,true);
            return;
        }
        if(auto refs=meter_refs(st.index)) {removal_review(root,refs);return;}
    }
    if(st.mode==3) strcpy(title,"确认修改本机波特率");
    else if(plan) snprintf(title,sizeof(title),"%s    地址 %u",m->name,s.address);
    else snprintf(title,sizeof(title),"%s",existing?"编辑仪表":"添加仪表");
    if(plan && st.mode==1 && !live->config_fault) {
        // Return to the instrument list through the normal protected route.
        // Unsaved changes still go through the existing discard/resume check.
        auto choose=key(root,240,62,300,title,side+2,false,ink,fits(title,&hc20,252)?&hc20:&hc16);
        if(fits(title,&hc16,252)) {
            lv_obj_set_style_pad_right(choose,26,0);
            lv_obj_add_event_cb(choose,plate::expand_values,LV_EVENT_DRAW_MAIN_END,nullptr);
        }
    } else label(root,240,86,470,title,ink,&hc20);
    if(st.mode==2) {
        label(root,240,188,720,"移除仪表及其采样计划？",ink,&hc20);
        snprintf(title,sizeof(title),"%s    地址 %u",m->name,s.address);
        label(root,240,240,660,title,muted);
        if(bus_interruption(0))
            label(root,240,296,750,"其他计划保持启用，但本轮动作会中断，间隔重新计时",danger,&hc18);
        if(st.message) label(root,240,367,750,st.message,danger,&hc18);
        key(root,st.message?452:660,466,155,st.submitting?"移除中":st.message?"重试移除":"确认移除",
            st.submitting?0:remove_confirm,false,danger);
        key(root,832,466,161,"取消",back,true);
        return;
    }
    if(st.mode==3) {
        label(root,240,146,716,"J5 / J6 共用一条 RS485 总线",ink,&hc20);
        snprintf(title,sizeof(title),"当前 %lu bps    /    本机串口改为 %lu bps",
                 (unsigned long)live->config.baud,(unsigned long)st.draft.baud);
        label(root,240,192,750,title,sky,&hc20);
        box(root,240,229,753,1,rule);
        snprintf(title,sizeof(title),live->simulated?"影响 %d 台模拟仪表":"影响 %d 台仪表",count_bus());
        label(root,240,265,220,title,muted,&hc16);
        label(root,413,265,580,"仪表端不会同步修改",ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        int row=0;
        for(auto &d:live->config.sensors) if(auto m=lookup(d.protocol)) {
            snprintf(title,sizeof(title),"地址 %u  %s",d.address,m->name);
            label(root,240+(row%4)*187,310+(row/4)*38,184,title,ink,&hc16);++row;
        }
        const auto &original=live->config.sensors[st.index];
        if(rebound(original,s))
            snprintf(title,sizeof title,"恢复原配置需改回 %lu bps、地址 %u 和原型号",(unsigned long)live->config.baud,original.address);
        else snprintf(title,sizeof title,"若通信中断，请将本机改回 %lu bps",(unsigned long)live->config.baud);
        label(root,240,402,750,title,rebound(original,s)?muted:danger,&hc18);
        if(bus_interruption(0)) label(root,240,435,750,st.paused_by_bus?
            "当前动作会中断，间隔重新计时。已停用计划须手动启用":"当前动作会中断，间隔重新计时",danger,&hc16);
        else if(st.paused_by_bus) label(root,240,435,750,"关联计划保持停用，通信恢复后手动启用",sky,&hc16);
        bool combined=memcmp(&original,&s,sizeof(Sensor))!=0;
        if(combined) {
            if(existing) snprintf(title,sizeof(title),"同时保存   地址 %u %s   改为   地址 %u %s",original.address,
                lookup(original.protocol)->name,s.address,m->name);
            else snprintf(title,sizeof(title),"同时添加   地址 %u %s",s.address,m->name);
            label(root,240,376,753,title,sky,&hc16);
        }
        bool expired=needs_trial(*live) && !reviewed_trial(*live,s);
        if(expired) label(root,240,490,400,"试读已过期，请返回编辑重新试读",danger,&hc18);
        else key(root,240,466,242,combined?"保存仪表和本机串口":"确认修改本机串口",confirm_speed,true);
        key(root,654,466,161,"返回编辑",back,expired);
        return;
    }
    bool changed_bus=!plan && st.draft.baud!=live->config.baud && count_bus();
    const bool changed_target=!plan && rebound(live->config.sensors[st.index],s);
    auto err=validate(st.draft);
    const bool verified=reviewed_trial(*live,s);
    const bool retry_add=!plan && !existing && st.message==st.period_error;
    unsigned lock=(changed_bus || plan)?source_locks(live->config,st.draft):0;
    if(!plan) {
        snprintf(title,sizeof title,"%lu bps",(unsigned long)st.draft.baud);
        model_field(root,240,182,changed_bus?"拟改波特率 · J5 / J6":"本机波特率 · J5 / J6",title,number+3);
        if(changed_bus) {
            snprintf(title,sizeof(title),"当前 %lu bps · 影响 %d 台仪表",(unsigned long)live->config.baud,count_bus());
            label(root,240,241,460,title,sky,&hc16);
        }
        model_field(root,434,269,"厂牌",st.needs_model?"选择厂牌":vendor_of(s.protocol),pick_vendor);
        model_field(root,715,278,"型号与协议",st.needs_model?"选择型号":instrument(s.protocol)?model_of(s.protocol):m->name,pick_model);
        const auto &old=live->config.sensors[st.index];
        const bool local_address=existing && s.address!=old.address;
        if(local_address) snprintf(title,sizeof title,"本机读取地址    当前 %u  →  拟改 %u",old.address,s.address);
        counter(root,240,262,local_address?title:existing?"本机读取地址":pending_address(s)?"原地址（待复查）":"仪表地址",s.address,reduce,increase);
        if(!st.needs_model) {
            label(root,549,260,265,instrument(s.protocol)?m->name:model_of(s.protocol),ink,&hc16);
            snprintf(title,sizeof title,"FC%02u    协议编号 %02u",function_code(s.protocol),unsigned(s.protocol));
            label(root,549,285,265,title,muted,&hc16);
            key(root,820,changed_bus?230:264,173,"协议定义",book_draft,false,sky);
            snprintf(title,sizeof title,"起始寄存器 %u    ·    %u 个参数",m->first,m->count);
            label(root,549,309,changed_bus?260:440,title,muted,&hc16);
        }
        int n=count_bus();
        if(changed_bus) strcpy(title,"本机串口共用，仪表端需单独设置");
        else if(local_address) strcpy(title,"只改本机读取地址，仪表端保持原设置");
        else if(n) snprintf(title,sizeof(title),"J5 / J6 共用    修改影响已配置的 %d 台仪表",n);
        else strcpy(title,"J5 / J6 共用 RS485 总线");
        bool near_address=!changed_bus;
        for(int i=0;i<slots && near_address;i++) {
            const auto &q=live->config.sensors[i];
            if(i!=st.index && q.address==s.address && lookup(q.protocol)) near_address=false;
        }
        if(!changed_bus && !local_address) label(root,240,232,753,title,muted,&hc16);
        else label(root,near_address?240:549,368,near_address?753:444,title,muted,&hc16);
        for(int i=0;i<slots;i++) {
            auto &other=live->config.sensors[i];
            if(i!=st.index && lookup(other.protocol) && other.address==s.address) {
                snprintf(title,sizeof(title),"地址 %u 已被%s占用",s.address,lookup(other.protocol)->name);
                label(root,240,368,350,title,danger,&hc16);
            }
        }
        if(!lock && pending_address(s)) {
            snprintf(title,sizeof title,"只读复查 %u 和 %u",s.address,live->probe.request.destination);
            key(root,changed_bus?725:240,changed_bus?285:466,268,title,change_check,true);
        } else if(!lock) key(root,changed_bus?820:433,changed_bus?285:466,changed_bus?173:155,changed_bus?"按新速率试读":"试读",st.needs_model?0:read_start,
            !st.needs_model && (changed_target || !existing) && !verified && err==Error::ok &&
            (!retry_add || needs_trial(*live)),st.needs_model?muted:sky);
        if(existing && !changed_bus) key(root,240,466,146,"移除仪表",remove_item,false,danger);
    } else {
        counter(root,240,146,"采样周期（秒）",s.period_s,slower,faster);
        counter(root,600,146,"入库周期（秒）",s.persist_s,shorter,longer);
        const auto &prior=live->config.sensors[st.index];
        auto effective=[&](int x,unsigned was,unsigned next) {
            if(was==next) return;
            char v[36];snprintf(v,sizeof v,"当前 %u 秒",was);
            label(root,x+121,146,139,v,ink,&hc16,LV_TEXT_ALIGN_RIGHT);
        };
        effective(240,prior.period_s,s.period_s);
        effective(600,prior.persist_s,s.persist_s);
        snprintf(title,sizeof(title),"采样参数    %u / %u%s",unsigned(__builtin_popcount(s.selected)),m->count,
            m->count>1 && s.persist_s!=prior.persist_s?"    ·    已选参数共用入库周期":"");
        label(root,240,268,390,title,muted,&hc16);
        for(int j=0;j<m->count;j++) {
            bool yes=s.selected&(1<<j);
            auto b=box(root,240+j*151,296,140,55,yes?ink:panel,11,param+j);
            label(b,10,28,24,yes?LV_SYMBOL_OK:LV_SYMBOL_PLUS,yes?(st.night?0x003c6a:0x85d5ff):muted,&lv_font_montserrat_16);
            label(b,38,28,98,m->field[j].title,yes?bg:muted);
        }
    }
    if(plan && err==Error::ok) volume(root,st.draft);
    if(!plan && !st.needs_model) {
        snprintf(title,sizeof(title),"采样 %u 秒    入库 %u 秒",s.period_s,s.persist_s);
        label(root,670,87,323,title,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    if(lock && !st.needs_model && err==Error::ok) {
        snprintf(title,sizeof title,plan?"改采样周期前，需先停用 %u 项关联的自动计划":"总线有 %u 项已启用计划，改速前需先停用",unsigned(__builtin_popcount(lock)));
        label(root,240,417,753,title,danger,&hc18);
        key(root,660,466,155,"取消",back);
        key(root,832,466,161,"查看关联计划",review_bus,true);
        return;
    }
    if(st.needs_model) {
        err=Error::bad_model;
        label(root,240,417,678,"请选择厂牌和型号",sky,&hc16);
    } else if(needs_trial(*live) && err==Error::ok && !verified) {
        err=Error::bad_model;
        const bool stale=changed_target && st.read_seen && st.seen_version==live->probe.version &&
            !live->probe.recent(live->now);
        if(st.message && st.message!=st.saved_text) label(root,240,417,750,st.message,danger,&hc16);
        else if(stale) label(root,240,417,750,"试读已过期，请重新试读",danger,&hc16);
        else label(root,240,417,710,pending_address(s)?"改址结果未确认，请复查新旧地址":st.paused_by_bus?"关联计划已停用，请先试读，核对返回的数值":
            live->simulated?"请先试读，核对模拟读数":"请先试读，核对仪表返回的数值",pending_address(s)?danger:sky,&hc16);
    } else
    if(st.message && !st.keypad && !(plan && st.period_edit && err==Error::ok))
        label(root,240,417,750,st.message,st.message==st.saved_text?sky:danger,&hc16);
    else if(err==Error::overloaded || err==Error::bad_window) {
        Sensor proposed{};
        if(suggestion(proposed)) {
            bool bus=s.period_s<proposed.period_s;
            if(bus) snprintf(title,sizeof(title),"本表每 %u 秒采样会超出总线容量",s.period_s);
            else strcpy(title,"入库周期不能短于采样周期");
            label(root,240,413,474,title,danger,&hc16);
            if(bus && proposed.persist_s!=s.persist_s)
                snprintf(title,sizeof(title),"采样和入库改为 %u 秒",proposed.period_s);
            else snprintf(title,sizeof(title),bus?"本表改为每 %u 秒采样":"本表改为每 %u 秒入库",proposed.period_s);
            key(root,730,389,263,title,fit_period,false,sky);
        } else label(root,240,413,750,err==Error::overloaded?"总线已满，请先延长其他仪表的采样周期":describe(err),danger,&hc16);
    }
    else if(err==Error::reference) {
        for(int i=0;i<plans;i++) {
            auto &r=st.draft.rules[i];
            bool missing=false;
            for(int j=0;j<r.count;j++) if(source(st.draft,r.when[j])<0) missing=true;
            if(!missing) continue;
            snprintf(title,sizeof(title),"计划 %02d 引用原测点，请先更换计划条件",i+1);
            label(root,240,417,548,title,danger,&hc16);
            key(root,832,389,161,"查看计划",!plan && (meter_refs(st.index)&(1u<<i))?meter_plan+i:nav+4);
            break;
        }
    }
    else if(err!=Error::ok && err!=Error::duplicate) label(root,240,417,750,describe(err),danger,&hc16);
    else if(changed_target && verified && err==Error::ok) {
        const bool interrupt=bus_interruption(0) && !changed_bus;
        snprintf(title,sizeof title,"地址 %u %s试读通过%s",s.address,live->simulated?"模拟":"",
                 st.adjusted?"  ·  周期已调整":st.paused_by_bus?"  ·  关联计划保持停用":"  ·  尚未保存");
        label(root,240,417,380,title,sky,&hc16);
        if(interrupt) label(root,622,417,371,"保存会中断当前动作，间隔重新计时",danger,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    else if(!plan && st.paused_by_bus && !st.adjusted && err==Error::ok)
        label(root,240,417,750,"关联计划已停用，取消编辑后也须手动启用",sky,&hc16);
    auto effect=plan && err==Error::ok?edit_effect(live->config,st.draft):EditEffect::restart;
    if(plan && !st.keypad && err==Error::ok) {
        if(st.period_edit) {
            char ids[40],line[150];
            snprintf(line,sizeof line,"计划 %s 已停用，保存或放弃后均须手动启用",numbers(ids,st.period_edit));
            label(root,240,437,753,line,sky,&hc16);
            if(st.message && st.message!=st.saved_text)
                label(root,240,410,753,st.message,danger,&hc16);
        }
        if(bus_interruption(0) && effect==EditEffect::restart) period_effects(root,0,false);
    }
    key(root,660,466,155,plan && st.period_edit?"放弃采样修改":"取消",back);
    if(st.adjusted && !changed_target && err==Error::ok && !st.submitting && !st.message && !(plan && st.period_edit))
        label(root,240,413,540,"本表周期已调整，尚未保存",sky,&hc16);
    const char *commit=st.period_retry?"重试保存":effect==EditEffect::preserve_control?"保存入库周期":"保存采样设置";
    key(root,832,466,161,st.submitting?"保存中":plan?commit:changed_bus?"核对改速":retry_add?"重试保存":"保存仪表",st.submitting || err!=Error::ok?0:save,
        err==Error::ok && (plan || existing || verified || (retry_add && !needs_trial(*live))),err==Error::ok?ink:muted);
}
static void pin_link(lv_obj_t *);
#include "control_view.inc"
#include "period_review.inc"
#include "interlock_view.inc"
#include "edit_impact.inc"
#include "tank_view.inc"
#include "wire_view.inc"
#include "manual_view.inc"
static void diagnostic(lv_obj_t *root) {
    label(root,22,86,404,live->simulated?"开关量 · 模拟":"开关量",ink,&hc20);
    for(int i=0;i<2;i++) {
        auto b=box(root,18,132+i*133,280,118,panel,14);
        plate::edge(b,ink);
        char title[64];snprintf(title,sizeof title,"DI%d   GPIO %d    %s",i+1,board::level[i],live->config.input_name[i]);
        label(b,16,30,245,title,muted,&hc16);
        linked_ports(b,i,16,93,248,true);
        inputs[i]=label(b,16,59,248,"",ink,&hc20);
        lv_obj_add_event_cb(inputs[i],plate::terminal,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(intptr_t(i)));
    }
    key(root,18,418,150,"联锁检查",test_open,false,sky);
    key(root,176,418,122,"手动试动",manual_open,false,sky);
    plate::with_icon(key(root,18,478,280,"输入设置",tank_open,true),plate::adjust);
    box(root,318,70,1,432,rule);
    label(root,344,86,108,"仪表通信",ink,&hc20);
    key(root,455,62,118,"协议库",book_open,false,sky);
    if(count_bus()) {
        label(root,584,86,114,"近期有效",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        label(root,710,86,140,"最近轮询",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    int row=0;
    int meters=count_bus(),stride=meters<=6?66:meters==7?60:53;
    for(int i=0;i<slots;i++) {
        auto &s=live->config.sensors[i];auto m=lookup(s.protocol);
        if(!m) continue;
        char name[72];snprintf(name,sizeof(name),"地址 %u",s.address);
        int y=130+row++*stride;
        if(row>1) box(root,345,y-stride/2,657,1,rule);
        label(root,346,y,100,name,muted);
        label(root,465,y,115,m->name);
        quality_counts[i]=label(root,584,y,114,"",ink,&hc18,LV_TEXT_ALIGN_CENTER);
        states[i]=label(root,710,y,140,"",ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        key(root,865,y-24,137,live->samples[i].status==Status::suspended?"停采原因":"通信快照",wire_open+i,false,sky);
    }
    if(!row) no_sensor(root,318);
}
#include "identity_view.inc"
static void keyboard_checkpoint(lv_event_t *e) {
    auto *obj=static_cast<lv_obj_t *>(lv_event_get_current_target(e));
    const int n=int(reinterpret_cast<intptr_t>(lv_obj_get_user_data(obj)))-id_key;
    if(n<0 || n>=40 || n%10)return;
    finish_backdrop(e);
}
static void finish_backdrop(lv_event_t *e) {
    auto *layer=lv_event_get_layer(e);
    if(!layer || !ChartBatch::on_display(layer) || !ChartBatch::eligible(layer))return;
    ChartBatch batch{layer};
    batch.account(16);
}
#include "light_view.inc"
#include "emblem_view.inc"
#include "trial_view.inc"
#include "settings.inc"
#if defined(ESP_PLATFORM) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
// Click routes share one LVGL callback. Fail at build time if a new route overlaps another task.
static_assert(toggle+slots*width<=int(bind_id) && metric_id+slots*width<=action_id);
static_assert(action_id+actions<=run_id && run_id+9<=int(lab_open) && int(lab_fail)<int(log_open));
static_assert(int(pair_close)<int(section_id) && section_id+6<=change_wifi && reveal_export<character_id && character_id+40<=int(lamp_open) && lamp_delay+4<=int(date_digit));
static_assert(date_digit+10<=int(time_menu) && int(chart_download)<int(custom_id));
static_assert(int(clear_time)<int(playback) && int(playback)<int(range_digit));
static_assert(range_digit+10<=int(scan_start) && found_id+8<=int(change_begin) && change_numeric+10<=int(wire_open) && wire_close<int(id_open));
HC7_COMPACT static void rebuild() {
    choices=nullptr;name_notice=nullptr;name_alert=nullptr;
    refresh_choices=false;
    period_status=nullptr;
    memset(resume_input,0,sizeof resume_input);
    resume_contact=resume_scope=resume_window=nullptr;
    memset(resume_limit,0,sizeof resume_limit);
    st.dirty=false;countdown=nullptr;output_trial.reset_labels();prefs_ui.progress=nullptr;chart_file_ui.progress=nullptr;check_fill=nullptr;
    chart_file_ui.stop=prefs_ui.stop=nullptr;
    auto root=lv_screen_active();
    wall_label=utc_label=nullptr;
    archive_warning=status_counts=nullptr;
    for(auto &label:archive_values) label=nullptr;
    canvas=status=runtime=inputs[0]=inputs[1]=nullptr;
    if(overview[0]) memset(overview,0,sizeof overview);
    chart_detail=chart_span=legend_stamp=nullptr;memset(values,0,sizeof(values));memset(states,0,sizeof(states));memset(quality_counts,0,sizeof(quality_counts));
    lv_obj_clean(root);
    lv_obj_remove_style_all(root);
    lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(root,lv_color_hex(bg),0);
    if(!timebar.full || st.tab || !st.nvisible) {
    bool branded=emblems && emblems->original.tag;
    const int left=branded?60:18;
    // A single title owns the optional mark. No full-width backing object:
    // the screen is already opaque in either theme.
    auto name=label(root,10,24,396,live->identity.title,ink,&hc20);
    lv_obj_set_y(name,4);lv_obj_set_height(name,40);
    lv_obj_set_style_pad_left(name,left-10,0);
    lv_obj_set_style_pad_top(name,20-hc20.line_height/2,0);
    if(branded) badge(root,18,8,emblems->original);
    if(live->simulated) label(root,410,24,204,"离线模拟 · 无硬件连接",sky,&hc16,LV_TEXT_ALIGN_CENTER);
    status_counts=label(root,842,24,162,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    status=label(root,620,24,384,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    box(root,0,47,1024,1,rule);box(root,0,536,1024,64,0x181818);
    plate::navigation(root);
    }
    switch(st.tab) {
    case 0: dashboard(root);break;
    case 1:
        rail(root);
        if(st.section==3) control_page(root);
        else if(st.mode) editor(root);
        else if(!st.section) board_page(root);

        else sensors(root,st.section==2);
        break;
    case 2: diagnostic(root);break;
    case 3: case 4: control_page(root);break;
    default: settings(root);
    }
    if(showing_trial()) {trial_dialog(root);return;}
    if(live->firmware.update.state!=Install::idle) {install_dialog(root);return;}
    if(st.recovering) {recovery_dialog(root);return;}
    if(grid_ui.open) {timing_sheet(root);return;}
    if(form.open && !form.input_id) identity_editor(root);
    if(mark.open) mark_modal(root);
    if(exercise.index>=0) action_drill(root);
    if(panel_history->lab.open) rehearsal(root);
    if(log_page>=0) show_log(root);
    if(checking) interlock_panel(root);
    if(confirm_resume) resume_dialog(root);
    tank_ui.show(root);
    if(output_trial.open) output_trial.draw(root);
    if(form.open && form.input_id) identity_editor(root);
    snapshot.age=snapshot.update=nullptr;field_ui.age=nullptr;
    if(snapshot.slot>=0) {
        if(field_ui.index>=0) field_panel(root);
        else wire_panel(root);
    }
    if(scanning) show_probe(root);
    if(model_menu.level) model_menu.draw(root);
    if(protocol_book.open) protocol_book.draw(root);
    if(st.picker) control_picker(root);
    if(edit_impact.pending) {edit_impact.draw(root);return;}
    if(linked_meter_plan(st.pending)) {
        auto p=modal(root,504,207);
        char note[96];
        snprintf(note,sizeof note,"放弃未保存的修改，编辑计划 %02d？",st.pending-meter_plan+1);
        label(p,24,45,458,note,ink,&hc20);
        auto &old=live->config.sensors[st.index];
        auto &next=st.draft.sensors[st.index];
        snprintf(note,sizeof note,"仪表地址 %u    拟改为 %u",old.address,next.address);
        label(p,24,86,458,old.address!=next.address?note:"仪表设置尚未保存",muted);
        key(p,24,134,209,"放弃修改",discard,false,danger);
        key(p,250,134,230,"继续编辑仪表",resume,true);
    } else if(st.pending) {
        auto p=modal(root,428,182);
        label(p,24,49,378,"放弃未保存的修改？",ink,&hc20);
        key(p,24,105,166,"放弃修改",discard,false,danger);
        key(p,212,105,190,"继续编辑",resume,true);
    } else if(st.keypad) keypad(root);
}
static void move(unsigned tab,int section=0) {
    if(!st.tab && tab && timebar.pending) query_again();
    if(tab==5) prefs_ui.pane=0;
    st.origin=0;st.tab=tab;st.section=section;st.mode=0;st.offset=0;st.message=nullptr;
}
// One captured pointer owns a row until release. Dragging through another
// row never toggles either row, even on the first and last page.
static void readout_event(lv_event_t *e) {
    static lv_point_t down;
    static bool dragged,held;
    auto code=lv_event_get_code(e);
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING && code!=LV_EVENT_RELEASED &&
       code!=LV_EVENT_SHORT_CLICKED && code!=LV_EVENT_LONG_PRESSED) return;
    auto input=lv_event_get_indev(e);
    lv_point_t p{};
    if(input)lv_indev_get_point(input,&p);
    if(code==LV_EVENT_PRESSED) {down=p;dragged=false;held=false;return;}
    int dx=p.x-down.x,dy=p.y-down.y;
    if(input && (abs(dx)>16 || abs(dy)>16))dragged=true;
    if(code==LV_EVENT_RELEASED && dragged && !held && abs(dy)>=36 && abs(dy)>abs(dx)) {
        int list[slots*width]{};
        if(dy<0 && st.offset+5<ids(list)) dispatch_id(e,next);
        if(dy>0 && st.offset>=5) dispatch_id(e,prev);
    }
    if(!dragged && !held && (code==LV_EVENT_SHORT_CLICKED || code==LV_EVENT_LONG_PRESSED)) {
        held=code==LV_EVENT_LONG_PRESSED;
        action(e);
    }
}
static void action(lv_event_t *event) {
    dispatch_id(event,int(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))));
}
HC7_COMPACT static void dispatch_id(lv_event_t *event,int id) {
    if(st.tab==5 && prefs_ui.pane==5 && (copies_ui.page==CopyUI::writing || (copies_ui.page==CopyUI::confirm && installations && installations->busy()))) return;

    if(id==show_download_receipt) {
        if(live && !st.tab && timebar.popup==chart_download && chart_file_ui.observing_download &&
           live->download.state!=FileState::writing && live->download.content==Contents::archive) {
            export_event(chart_close);
            move(5);prefs_ui.pane=2;st.dirty=true;
        }
        return;
    }
    if(id==show_curve_job) {
        if(live && st.tab==5 && prefs_ui.pane==2 && pending_receipt()) {
            move(0);
            export_event(chart_download);
            st.dirty=true;
        }
        return;
    }
    if(id==cancel_export) {
        if(live && st.tab==5 && prefs_ui.pane==2 && prefs_ui.stop &&
           live->download.content==Contents::archive && live->download.state==FileState::writing &&
           !live->download.finishing && !live->download.stopping) {
            settings_event(id);
            st.dirty=true;
        }
        return;
    }
    if(id==chart_stop) {
        if(live && !st.tab && timebar.popup==chart_download && chart_file_ui.pending &&
           live->download.ticket==chart_file_ui.pending && live->download.state==FileState::writing &&
           !live->download.finishing && !live->download.stopping) {
            export_event(chart_stop);
            st.dirty=true;
        }
        return;
    }
    if(id!=manual_end && (st.submitting || st.dirty || (refresh_choices && !compose_letter(id)) || (live && live->zone_state==ZoneState::saving))) return;
    // A fast copy can change the action under the fingertip twice.
    // Guard the second release only. Stop commands were handled above.
    static uint32_t export_tick;
    static uint32_t export_source;
    static int export_button;
    if(id==send_file || id==chart_write) {
        if(id==export_button && lv_tick_elaps(export_tick)<340 && export_source==Journal::epoch()) return;
        export_source=id==send_file?prefs_ui.source:Journal::epoch();
        export_tick=lv_tick_get();
        export_button=id;
    } else export_button=0;
    // A comparison list vanishes under the finger. Don't open a new editor
    // on the second click of a double tap. Never delay a stop request.
    static lv_point_t recent{};
    static uint32_t since;
    static bool closing=false,leaving_control=false,order_change=false;
    static int advanced=0,previous_action=0;
    static lv_area_t from_order{};
    static int trial_transition=0;
    static bool book_transition=false,model_transition=false;
    static bool from_probe_dialog=false,meter_transition=false,review_release=false;
    if(auto dev=lv_indev_active()) {
        lv_point_t at{};lv_indev_get_point(dev,&at);
        // Do not hand a second contact to a field under a failed confirmation.
        // Do not suppress independent stop commands or a new tap elsewhere.
        if(review_release && id!=stop_all && id!=log_stop && id!=manual_end &&
           (st.message || (tank_ui.open && tank_ui.message)) && lv_tick_elaps(since)<620 &&
           abs(at.x-recent.x)<64 && abs(at.y-recent.y)<54) return;
        // A second release can land on a different control at the same spot.
        // In particular Cancel on the delete sheet must never save a draft.
        if(id!=stop_all && id!=log_stop && id!=manual_end && lv_tick_elaps(since)<340) {
            // A second release can drift below the dialog and hit Cancel
            // on the editor beneath it. Keep stop requests available.
            if(from_probe_dialog && !scanning && (id==back || id==save || id==confirm_speed)) {
                if(id==save && st.tab==1 && st.section==1 && st.mode==1 && !st.message &&
                   (abs(at.x-recent.x)>=64 || abs(at.y-recent.y)>=54)) {
                    st.message="未保存，请核对仪表后再保存";
                    st.dirty=true;
                }
                return;
            }
            // Row selection can be followed immediately by another row or the
            // address pad. Guard the row itself plus small jitter at its edge.
            const bool repeat=at.y>=from_order.y1 && at.y<=from_order.y2;
            const int radius_y=model_transition?(repeat?54:28):64;
            // Plan rows abut the controls of the editor that replaces them.
            // Cover edge jitter and the underlying list after a successful retry.
            if(meter_transition && abs(at.x-recent.x)<64 && abs(at.y-recent.y)<54) return;
            if(book_transition && abs(at.x-recent.x)<64 && abs(at.y-recent.y)<radius_y) return;
            if(leaving_control && (id==save || id==confirm_delete)) return;
            if((trial_transition==manual_end && id==manual_reset) ||
               (trial_transition==manual_end && id==recipe_back && abs(at.x-recent.x)<92) ||
               (trial_transition==manual_log_exit && id==manual_back) ||
               (trial_transition==recipe_close && id==manual_back)) return;
            const int radius=(leaving_control || order_change)?46:22;
            // A nearby key outside the dismissed control may be the first
            // digit of a duration. Losing it can silently turn 30 into 0.
            const bool inside=!order_change || (at.x>=from_order.x1 && at.x<=from_order.x2 &&
                                                at.y>=from_order.y1 && at.y<=from_order.y2);
            if(((closing && inside && (!previous_action || previous_action==id)) || (advanced && advanced!=id)) &&
               abs(at.x-recent.x)<radius && abs(at.y-recent.y)<radius) return;
        }
        trial_transition=(id==manual_end || id==manual_log_exit || id==recipe_close)?id:0;
        leaving_control=(is_control() && id==back && st.mode==2) ||
            (st.origin && (id==save || id==confirm_delete || id==back_links || id==lab_open)) ||
            (st.picker==links_id && id==cancel_pick);
        const bool select_action=st.picker==choose_actions && id>=action_id && id<action_id+actions;
        previous_action=select_action && group_pick.uses(id-action_id)<2?id:0;
        model_transition=id>=pick_row && id<pick_row+5;
        book_transition=id==book_exit_history || id==book_open || id==book_connect || id==book_accept || id==book_scan || id==book_close || id==book_settings || id==book_draft || id==book_packet ||
                        id==pick_cancel || model_transition || (id>=book_row && id<book_row+ProtocolBook::rows);
        const bool sampling=st.tab==1 && st.section==2 && st.mode &&
            (id==back || id==save || id==review_bus || id==disarm_bus);
        const bool address_transition=scanning>=2 && scanning<=5 &&
            (id==scan_close || id==change_write || id==change_done || id==change_check || id==change_confirm ||
             id==change_back || id==change_begin || id==read_start || id==save);
        review_release=id==impact_confirm || ((st.picker==review_pause || st.picker==review_plan) &&
                       (id==accept_pick || id==cancel_pick));
        meter_transition=id==test_open || id==test_done || id==pin_resume || id==resume_cancel || id==resume_accept || id==resume_verify || (id>=resume_conditions && id<resume_steps+plans) || id==tank_back || id==tank_ack || review_release || id==tank_save || id==impact_confirm || id==impact_back ||
            (is_control() && (id==save || id==confirm_delete)) ||
            linked_meter_plan(id) || (st.tab==1 && st.section==1 &&
            (id==remove_confirm || id==remove_item || (id==back && st.mode==2) ||
             (linked_meter_plan(st.pending) && (id==discard || id==resume))));
        from_probe_dialog=(address_transition && id==scan_close) || id==remove_confirm ||
            (st.tab==1 && st.section==1 && (st.mode==2 || st.mode==3) && id==back);
        order_change=(is_control() && id==confirm_delete) || linked_meter_plan(id) || address_transition || sampling || book_transition || (id>=recipe_open && id<recipe_choose+actions) || id==manual_log_exit || id==manual_back || id==manual_open || id==manual_edit || id==manual_cancel || id==manual_apply || id==manual_preview || id==manual_reset || id==manual_end || (id>=edge_open && id<=edge_tail) || st.picker==edge_open || id==choose_actions || id==arrange || st.picker==arrange || select_action || ((st.picker==group_pause || st.picker==gap_panel || st.picker==choose_actions) &&
            (id==accept_pick || id==cancel_pick || id==gap_panel || id==group_pause ||
             (id>=gap_all && id<gap_first+channels-1)));
        if(order_change) lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_current_target(event)),&from_order);
        closing=meter_transition || (linked_meter_plan(st.pending) && (id==discard || id==resume)) ||
            order_change || id==update_counts || id==update_check_risk || id==update_retry || id==update_cancel_ack || id==timing_cancel || id==timing_save || leaving_control || st.picker==selector ||
            ((st.picker==reduce_open || st.picker==review_plan || st.picker==drop_condition) && (id==cancel_pick || id==accept_pick)) ||
            id==log_close;
        advanced=(id==lab_finish || id==lab_phase || id==lab_cool || id==lab_poll || id==lab_next)?id:0;
        if(closing || advanced || from_probe_dialog) {recent=at;since=lv_tick_get();}
    }
    st.dirty=true;
    bool confirmed_impact=false;
    if(edit_impact.pending) {
        const int requested=edit_impact.pending;
        edit_impact.pending=0;
        if(id!=impact_confirm || live->config_revision!=edit_impact.revision || live->config_fault) return;
        confirmed_impact=true;
        id=requested;
    } else if(id==impact_confirm || id==impact_back) return;
    if((protocol_book.open || (id>=book_open && id<=book_packet)) && !showing_trial() &&
       live->firmware.update.state==Install::idle) {
        if(id==book_exit_history && protocol_book.refreshing && protocol_book.from_log &&
           protocol_book.rendered==Reload::installed && log_page>=0 && catalog_refresh &&
           catalog_refresh->step()==Reload::installed && catalog_refresh->dismiss()) {
            bool exit=protocol_book.offer_plan;
            protocol_book={};
            if(exit) log_page=log_selected=-1;
            else take_log(false);
            return;
        }
        if(id==book_connect && protocol_book.refreshing && protocol_book.rendered==Reload::installed &&
           catalog_refresh && catalog_refresh->step()==Reload::installed && catalog_refresh->dismiss()) {
            bool back_to_log=protocol_book.from_log && log_page>=0;
            protocol_book={};
            if(!back_to_log) move(1,1);
            return;
        }
        protocol_book.event(id,id==book_draft?st.draft.sensors[st.index].protocol:Protocol::none,
                            snapshot.slot>=0?snapshot.sensor.protocol:Protocol::none);
        if(id==book_open && log_page>=0) {
            protocol_book.from_log=true;
        }
        return;
    }
    const bool clean_name=!st.message;
    st.message=nullptr;
    if(confirm_resume) {
        if(changed_contact[0] || changed_contact[1]) {
            if(id==resume_recheck && resume_intent.current_inputs(*live) && resume_intent.matches(*live)) ask_resume();
            if(id==resume_cancel) confirm_resume=false;
            return;
        }
        if(resume_plan>=0) {
            if(id==resume_back) resume_plan=-1;
            return;
        }
        if(id>=resume_steps && id<resume_steps+plans && resume_intent.matches(*live)) {
            const int index=id-resume_steps;
            if(live->config.rules[index].enabled) resume_plan=plans+index;
            return;
        }
        if(id>=resume_conditions && id<resume_back && resume_intent.matches(*live)) {
            const int index=id-resume_conditions;
            auto &r=live->config.rules[index];
            if(r.enabled) resume_plan=index;
            return;
        }
        confirm_resume=false;
        if(id==resume_verify && resume_intent.matches(*live) && (!checking || allow_resume(*live))) {
            int di=live->review_object-ConfigGate::contact;
            if(di>=0 && di<2 && !tank_ui.open && !live->config_fault &&
               live->tanks[di].state(live->now)==TankState::verify) {
                resume_notice=nullptr;
                tank_ui.event(tank_open);
                tank_ui.event(tank_review+di);
                tank_ui.from_resume=true;
            }
            return;
        }
        if(id==resume_accept && resume_intent.matches(*live) &&
           (!checking || allow_resume(*live))) halt_engine(resume_intent);
        return;
    }
    if(showing_trial()) {
        if(id==trial_done) trial_ack=true;
        else if(id==trial_touch && live->firmware.blocker==Blocker::none) touch_passed=true;
        else if(boot_choice && ((id==trial_keep && touch_passed) || id==trial_revert)) boot_choice(id==trial_keep);
        return;
    }
    if(live->firmware.update.state!=Install::idle || id==check_package) {
        if(live->medium==Media::isolated && (id==check_package || id==update_write)) return;
        if(id==update_counts) show_store=!show_store;
        else if(id==update_check_risk) risk_page=true;
        else if(id==update_cancel_ack) risk_page=false;
        else if(choose_update && id>=check_package && id<=update_ack && (id!=update_ack || risk_page)) {
            update_failed=!choose_update(Request(id-check_package),shown_receipt);
            if(id==update_retry) retry_sent=!update_failed;
        }
        return;
    }
    // Route the extended order editor before the broad settings ranges.
    if(id>=edge_open && id<=edge_tail) {
        if(st.tab==4 && st.mode==1 && !st.submitting && (!st.picker || st.picker==edge_open)) control_action(id);
        return;
    }
    if(id>=arrange && id<step_end) {
        if(st.picker==choose_actions || st.picker==arrange) control_action(id);
        return;
    }
    if(id>=gap_panel && id<gap_first+channels-1) {
        if(st.picker==choose_actions || st.picker==gap_panel) control_action(id);
        return;
    }
    if(grid_ui.open || id==timing_open) {timing_action(id);return;}
    if(st.recovering || id==recover_open) {
        if(id==recover_open && live->recoverable) st.recovering=true;
        else if(id==recover_back) {
            st.recovering=false;
            if(st.tab!=4) {
                bool bound=false;
                for(auto &b:live->config.bindings) bound|=b.load!=Load::unused;
                move(1,bound?3:1);
            }
        }
        else if(id==recover_use && live->recoverable && !live->pin_fault) {
            st.submitting=submit_bank && submit_bank(live->config,Submission::adopt);
            if(!st.submitting) st.message="未写入，请稍后重试";
        }
        return;
    }
    auto &s=st.draft.sensors[st.index];
    st.saved=0;
    if(id==resume) {
        if(st.tab==1 && st.section==1 && st.mode==2) st.mode=1;
        st.pending=0;return;
    }
    if(linked_meter_plan(id) || (id==discard && linked_meter_plan(st.pending))) {
        const int chosen=(id==discard?st.pending:id)-meter_plan;
        if(st.tab!=1 || st.section!=1 || (st.mode!=1 && st.mode!=2) || live->config_fault ||
           st.period_revision!=live->config_revision || !(meter_refs(st.index)&(1u<<chosen))) {
            st.pending=0;return;
        }
        if(id!=discard && memcmp(&st.draft,&live->config,sizeof(Config))) {st.pending=id;return;}
        st.pending=0;
        move(4);
        control_action(rule_id+chosen);
        return;
    }
    if(id==discard) {id=st.pending;st.pending=0;st.mode=0;}
    if(st.mode && !live->config_fault && ((id>=nav && id<nav+6) || (id>=side && id<side+4)) &&
        memcmp(&st.draft,&live->config,sizeof(Config))) {st.pending=id;return;}
    if(model_menu.level || id==pick_vendor || id==pick_model) {model_menu.event(id);return;}
    if(exercise.index>=0 || (id>=try_action && id<=try_phase)) {try_event(id);return;}
    if(output_trial.open || id==manual_open) {output_trial.event(id);return;}
    if(form.open && form.input_id) {edit_name(id,clean_name);return;}
    if(tank_ui.open && !tank_ui.writing && !live->config_fault && id>=1126 && id<1128) {
        form={};form.open=form.pinyin=true;form.input_id=id-1125;
        strcpy(form.value.title,tank_ui.names[id-1126]);return;
    }
    if((id>=tank_open && id<tank_toggle+2) || tank_ui.open) {tank_ui.event(id,confirmed_impact);return;}
    if(id>=test_open && id<=pair_close) {check_event(id);return;}
    if(id==log_inputs || (id>=log_open && id<=log_stop)) {log_event(id);return;}
    if(id>=lab_open && id<=lab_fail) {lab_event(id);return;}
    if(id>=copy_scan && id<=copy_apply) {copy_event(id);return;}
    if(id>=zone_h_down && id<=zone_close) {zone_event(id);return;}
    if(id>=field_open && id<=field_last) {field_event(id);return;}
    if(id>=wire_open && id<=wire_close) {wire_event(id);return;}
    if(id>=mark_open) {mark_event(id);return;}
    if(id>=id_open) {edit_name(id,clean_name);return;}
    if(scanning==2 && id==save) {
        if(waiting_trial || read_path==AddressRead::retry || lv_tick_elaps(trial_shown)<340 || !trial_ready()) return;
        scanning=0;
    }
    if(id>=scan_start) {probe_action(id);return;}
    if(id>=time_menu) {
        // A second tap may land on a different command after the dialog changes.
        static uint32_t opened;
        static lv_point_t origin;
        static bool protect;
        auto dev=lv_indev_active();
        if(dev) {
            lv_point_t p;lv_indev_get_point(dev,&p);
            if(protect && lv_tick_elaps(opened)<300 && abs(p.x-origin.x)<=14 && abs(p.y-origin.y)<=14) return;
            protect=id==play_span || id==leave_span || id==chart_close || id==show_legend || id==select_span || id==export_span || id==chart_range || id==chart_reload || id==custom_id || id==chart_download || id==chart_menu || id==time_menu;
            if(protect) {origin=p;opened=lv_tick_get();}
        }
        chart_action(id);return;
    }
    if(id==restore_focus) {
        if(focus_set.id>=0 && focus_set.revision==live->config_revision)
            focus_set.isolate(focus_set.id);
        return;
    }
    if(id==theme_swap) {
        if(st.tab==5 && prefs_ui.pane==0 && light.save && !light.open && !light.saving &&
           !light.theme_pending && live->light_state!=LightSave::saving) {
            auto next_display=live->lighting;
            next_display.dark=!st.night;
            light.theme_pending=light.save(next_display);
            light.theme_failed=!light.theme_pending;
        }
        return;
    }
    if(id>=lamp_open && id<lamp_delay+4) {lamp_event(id);return;}
    if(id>=section_id) {settings_event(id);return;}
    if(st.picker || id>=200 || (st.mode && is_control() && (id==save || id==back))) {
        control_action(id);return;
    }
    if(id>=number && id<number+4) {
        st.keypad=id-number+1;st.input=0;st.typed=false;return;
    }
    if(st.keypad) {
        if(id==dismiss) st.keypad=0;
        if(id==clear) {st.typed=false;st.input=0;}
        if(id>=digit && id<digit+10) {
            if(st.keypad==4 && id<digit+8) {st.draft.baud=speeds[id-digit];st.keypad=0;return;}
            if(st.input<10000) {st.input=st.input*10+unsigned(id-digit);st.typed=true;}
            else st.message="最多输入五位";
        }
        if(id==accept) {
            unsigned cap=st.keypad==1?247:st.keypad==2?3600:36000;
            if(!st.input || st.input>cap) {st.message="数值超出范围，请重新输入";return;}
            if(st.keypad==1) s.address=st.input;
            if(st.keypad==2) s.period_s=st.input;
            if(st.keypad==3) s.persist_s=st.input;
            st.keypad=0;
        }
        return;
    }
    if(id>=nav && id<nav+6) {move(id-nav);return;}
    if(id>=side && id<side+4) {move(1,id-side);return;}
    if(id>=toggle && id<toggle+slots*width) {
        if(lv_event_get_code(event)==LV_EVENT_LONG_PRESSED) {
            focus_set.isolate(id-toggle);
            return;
        }
        focus_set.id=-1;
        int k=selected(id-toggle);
        if(k<0 && st.nvisible==max_lines) {st.message="最多对比 10 条曲线";return;}
        if(k<0) assign_color(id-toggle);
        chart::toggle(st.visible,st.nvisible,max_lines,id-toggle);
        return;
    }
    if(id==connect) {move(1,1);return;}
    const bool sensor_editor=st.tab==1 && (st.section==1 || st.section==2);
    if(st.tab==1 && st.section==2 && (id==save || id==review_bus || id==disarm_bus) &&
       st.period_revision!=live->config_revision) {
        st.message="配置已变化，请放弃修改后重新打开";return;
    }
    if(id==review_bus && st.mode==1 && sensor_editor && !live->config_fault && !st.needs_model && validate(st.draft)==Error::ok) {
        st.bus_retry=false;
        st.bus_mask=source_locks(live->config,st.draft);
        if(st.bus_mask && (st.section==2 || st.draft.baud!=live->config.baud)) {
            st.bus_revision=live->config_revision;
            st.mode=4;
        }
        return;
    }
    if(id==disarm_bus && st.mode==4 && sensor_editor) {
        if(live->config_fault || st.needs_model || validate(st.draft)!=Error::ok || st.bus_revision!=live->config_revision || !st.bus_mask ||
           source_locks(live->config,st.draft)!=st.bus_mask) {
            st.message="配置已变化，请取消编辑后重新打开";return;
        }
        Config paused=live->config;
        for(int i=0;i<plans;i++) if(st.bus_mask&(1u<<i)) paused.rules[i].enabled=0;
        st.submitting=submit_config(paused);
        if(!st.submitting) st.message="未停用，请重试";
        return;
    }
    if(id==prev || id==next) {st.offset+=id==prev?-5:5;return;}
    if(id==restore_speed && !st.mode && st.tab==1 && st.section==1 && st.restore_baud && !live->config_fault) {
        for(int i=0;i<slots;i++) if(lookup(live->config.sensors[i].protocol)) {
            st.period_revision=live->config_revision;
            st.draft=live->config;st.draft.baud=st.restore_baud;
            st.index=i;st.mode=1;st.needs_model=st.from_scan=st.adjusted=st.read_seen=false;
            return;
        }
    }
    if(id==add || (id>=edit && id<edit+slots)) {
        st.period_edit=0;st.period_retry=false;st.period_revision=live->config_revision;
        st.needs_model=id==add;st.from_scan=false;st.adjusted=false;st.read_seen=false;
        st.draft=live->config;st.saved_text[0]=0;
        int i=id-edit;
        if(id==add) {
            for(i=0;i<slots && lookup(st.draft.sensors[i].protocol);i++) {}
            if(i==slots) {st.message="最多接入 8 台仪表";return;}
            auto &d=st.draft.sensors[i];
            d={Protocol::ec,1,31,0,3,10};
            while(validate(st.draft)==Error::duplicate) ++d.address;
        }
        st.index=i;st.mode=1;return;
    }
    if(id==back) {
        if(st.mode==1 && st.tab==1 && st.section==2 && st.period_edit && !live->config_fault) {
            auto &old=live->config.sensors[st.index];
            snprintf(st.saved_text,sizeof st.saved_text,"地址 %u 采样仍为 %u 秒",old.address,old.period_s);
            st.message=st.saved_text;
        }
        st.mode=st.mode>1 && !live->config_fault?1:0;return;
    }
    if(id==fit_period && st.mode==1 && st.tab==1 && !live->config_fault && !st.needs_model) {
        Sensor proposed{};
        if(suggestion(proposed)) {s=proposed;st.adjusted=true;}
        return;
    }
    if(id==remove_item || id==remove_confirm) {
        if(!sensor_editor || st.section!=1 || live->config_fault || st.submitting ||
           st.mode!=(id==remove_item?1:2)) return;
        if(id==remove_item) {st.mode=2;return;}
        if(st.period_revision!=live->config_revision || !lookup(live->config.sensors[st.index].protocol) ||
           meter_refs(st.index)) return;
    }
    if((id==save || id==confirm_speed) && needs_trial(*live) && !reviewed_trial(*live,s)) {
        st.mode=1;return;
    }
    if(id==save && st.draft.baud!=live->config.baud && count_bus()) {
        if(!source_locks(live->config,st.draft)) st.mode=3;
        return;
    }
    if(id==save || id==remove_confirm || id==confirm_speed) {
        Config next_cfg=id==remove_confirm?live->config:st.draft;
        if(id==remove_confirm) next_cfg.sensors[st.index]={};
        auto err=validate(next_cfg);
        if(err!=Error::ok) {st.mode=1;st.message=describe(err);return;}
        if(st.section==2) {
            auto old=live->config.sensors[st.index];
            auto m=lookup(old.protocol);
            snprintf(st.saved_text,sizeof(st.saved_text),"地址 %u 已保存",old.address);
            if(old.persist_s!=s.persist_s && old.period_s==s.period_s && old.selected==s.selected) {
                snprintf(st.saved_text,sizeof st.saved_text,"地址 %u 入库 %u 秒，已保存",old.address,s.persist_s);
            } else if(st.paused_by_period || __builtin_popcount(old.selected^s.selected)>1) {
                snprintf(st.saved_text,sizeof st.saved_text,"地址 %u 采样 %u 秒，已保存",old.address,s.period_s);
            } else for(int j=0;j<m->count;j++) if((old.selected^s.selected)&(1<<j)) {
                size_t len=strlen(st.saved_text);
                snprintf(st.saved_text+len,sizeof(st.saved_text)-len,"  %s%s",s.selected&(1<<j)?"启用":"停采",m->field[j].title);
            }
        }
        st.old_baud=live->config.baud;
        const bool restart=edit_effect(live->config,next_cfg)==EditEffect::restart;
        // Sampling shows its own live impact status directly above Save.
        if(id==save && st.section!=2 && edit_impact.review(id,confirmed_impact,restart)) return;
        st.keep_lines=st.section==2 && !restart;
        st.submitting=submit_config(next_cfg);
        if(!st.submitting) {
            if(id==remove_confirm) st.message="未移除仪表，请检查设备配置";
            else {st.mode=1;st.message="保存失败，请检查设备配置";}
        }
        return;
    }
    if(id>=param && id<param+width) s.selected^=1u<<(id-param);
    if(id==reduce && s.address>1) --s.address;
    if(id==increase && s.address<247) ++s.address;
    if(id==slower && s.period_s>1) --s.period_s;
    if(id==faster && s.period_s<3600) ++s.period_s;
    if(id==shorter && s.persist_s>1) --s.persist_s;
    if(id==longer && s.persist_s<36000) ++s.persist_s;
    if(id==baud_plus || id==baud_minus) {
        for(int k=0;k<8;k++) if(speeds[k]==st.draft.baud) {
            if(id==baud_plus && k<7) st.draft.baud=speeds[k+1];
            if(id==baud_minus && k>0) st.draft.baud=speeds[k-1];
            break;
        }
    }
}
}
#ifdef ESP_PLATFORM
// Reserve once during boot, before the display, network or UI tasks run.
// Only the first member is assigned on refresh. History survives page changes.
Display *allocate_view_frame() {
    struct ViewFrame {Display current;PanelHistory history;};
    auto mem=psram_storage<ViewFrame>();
    if(!mem) return nullptr;
    auto *frame=new(mem) ViewFrame{};
    panel_history=&frame->history;
    return &frame->current;
}
#endif
void update_listener(UpdateChoice f) {choose_update=f;update_failed=false;}
void boot_listener(BootChoice f) {boot_choice=f;trial_ack=false;}
void init_lighting(SetLight set,SaveLight save) {
    light={};light.set=set;light.save=save;
}
bool wake_display(bool contact) {
    return light.set && light.timer.touch(lv_tick_get(),contact);
}
void view_start(Submit submit,Halt halt,NetworkRequest network,CopyRequest copy,QueryRequest request,ProbeRequest scan,SetClock clock,SaveIdentity identity,SimContact contact,bool (*server)(TimeSource),SaveZone zone,TankConfirm confirm,ContactRequest inputs_request,SaveTiming save_timing) {
    edit_impact={};grid_ui={};grid_ui.submit=save_timing;input_request=inputs_request;pair_view=false;checking=false;tank_confirm=confirm;save_zone=zone;save_server=server;simulate_contact=contact;save_identity=identity;change_clock=clock;inspect=scan; band={};export_origin={};chart_file_ui={};timebar={};timebar.request=request;timebar.cursor=-1; request_wifi=network;request_copy=copy; halt_engine=halt; submit_bank=submit;st={};memset(st.palette,-1,sizeof(st.palette));st.dirty=true;focus_set={};live=nullptr;snapshot.slot=-1;protocol_book={};field_ui={};exercise={};output_trial={};panel_history->trials={};
}
bool view_touch(int count,int x1,int y1,int x2,int y2) {
    auto &u=timebar;
    if(st.tab || st.recovering || !canvas || showing_trial() || u.popup || !live->storage || !live->network.synced) {
        u.pinching=false;return false;
    }
    if(band.active) {
        if(count>=2 && !u.pinching) {
            if(band.down) band=drag_origin;
            band.down=false;band.travelled=false;
            st.dirty=true;u.pinching=true;
        }
        bool consumed=u.pinching;
        if(!count) u.pinching=false;
        return consumed;
    }
    if(count>=2) {
        lv_area_t a;lv_obj_get_coords(canvas,&a);
        auto inside=[&](int x,int y){return x>=a.x1 && x<=a.x2 && y>=a.y1 && y<=a.y2;};
        int distance=abs(x1-x2);
        if(!u.pinching) {
            if(!inside(x1,y1) || !inside(x2,y2) || distance<24) return false;
            u.pinching=true;u.separation=distance;u.width=a.x2-a.x1-2*chart::Bounds::inset;
            u.anchor=(x1+x2)/2-a.x1-chart::Bounds::inset;
            if(u.anchor<0) u.anchor=0;
            if(u.anchor>u.width) u.anchor=u.width;
            // A daily history view may still be displaying yesterday's query.
            // Freeze the displayed axis on touch-down, not the clock on release.
            auto end=u.until?u.until:u.result?u.result->query.range.until_ms-1:live->network.utc_ms;
            u.pinch_origin={u.span?u.span:duration(),end};
        }
        u.spread=distance<12?12:distance;
        u.track=(x1+x2)/2-a.x1-chart::Bounds::inset;
        if(u.track<0) u.track=0;
        if(u.track>u.width) u.track=u.width;
        return true;
    }
    if(!u.pinching) return false;
    if(count>0) return true;
    u.pinching=false;
    if(abs(u.spread-u.separation)<7 || !u.width) return true;
    auto now=live->network.utc_ms;
    auto next=axis::transform(u.pinch_origin,u.width,u.anchor,u.track,u.separation,u.spread);
    u.span=next.span;
    u.until=next.end>=now?0:next.end;
    if(u.frequency && interval(u.span,steps[u.frequency])!=steps[u.frequency]) u.frequency=0;
    query_again();st.dirty=true;
    return true;
}
void view_trend(Trend &t) {
    if(t.query.ticket!=timebar.ticket) {timebar.result=nullptr;return;}
    if(!projection && t.ok && t.size>256) {
#ifdef ESP_PLATFORM
        projection=static_cast<Projection*>(heap_caps_calloc(1,sizeof(Projection),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#else
        projection=static_cast<Projection*>(calloc(1,sizeof(Projection)));
#endif
    }
    if(projection) projection->w=0;
    timebar.result=&t;timebar.pending=false;
    timebar.delivered=true;
    if(st.tab==0) st.dirty=true;
}
#ifdef _WIN32
void preview_example() {
    if(!live || !live->simulated || live->config_fault) return;
    move(4);
    lab_event(lab_open);
    st.dirty=true;
}
#endif
void view_refresh(const Display &screen) {
    if(protocol_book.changed()) st.dirty=true;
    bool first=live==nullptr;
    live=&screen;
    if(st.night!=bool(screen.lighting.dark)) {st.night=screen.lighting.dark;st.dirty=true;}
    static ReadHealth last_directory=ReadHealth::ready;
    if(last_directory!=screen.download.directory) {
        last_directory=screen.download.directory;
        if(!st.tab || (st.tab==5 && prefs_ui.pane==2)) st.dirty=true;
    }
    // Discard invalid history immediately. The editor has no history
    // widgets and will repaint settings on every exit. Never clear an
    // existing redraw (save, field change, firmware or other safety event).
    const bool editing_identity=st.tab==5 && !prefs_ui.pane && choices && form.open &&
                                !form.naming() && !form.pending;
    const bool had_plot=timebar.result && timebar.span;
    static ReadHealth last_read=ReadHealth::ready;
    if(screen.reader!=last_read) {
        last_read=screen.reader;
        if(!editing_identity) st.dirty=true;
        if(last_read==ReadHealth::ready && timebar.result && !timebar.result->ok && !timebar.recheck.until_ms)
            query_again();
    }
    if((timebar.pending || timebar.result) && timebar.revision!=screen.chart_revision) {
        auto range=timebar.requested.range;
        const auto &f=screen.download;
        bool preview=(timebar.popup==chart_download || chart_file_ui.editing) &&
            (!chart_file_ui.pending || chart_file_ui.pending!=f.ticket || (f.state!=FileState::done && !chart_file_ui.detached));
        band={};export_origin={};drag_origin={};
        query_again();if(!editing_identity) st.dirty=true;
        if(preview) timebar.recheck=range;
    }
    // The worker can finish before the storage fault and hand over its
    // result afterwards. Invalidate before any LVGL rebuild or card lookup.
    if(timebar.result && timebar.result->ok &&
       (timebar.result->report.epoch!=Journal::epoch() || !screen.storage || !screen.network.synced)) {
        const auto range=timebar.result->query.range;
        const auto &f=screen.download;
        bool our_job=chart_file_ui.pending && chart_file_ui.pending==f.ticket;
        const bool preview=(timebar.popup==chart_download || chart_file_ui.editing) &&
            (!our_job || (f.state!=FileState::done && !chart_file_ui.detached));
        band={};export_origin={};drag_origin={};
        query_again();if(!editing_identity) st.dirty=true;
        // Keep the ticket: a stop or cleanup error can arrive after the change.
        if(preview) timebar.recheck=range;
    }
    if(timebar.delivered) {
        timebar.delivered=false;
        // An overrun must not requeue another full scan on the same frame.
        // Only automatic tracking waits. Explicit changes reset next_try.
        auto elapsed=screen.now-timebar.next_try+3000;
        if(elapsed>=3000) timebar.next_try=screen.now+(elapsed>60000?60000:elapsed);
    }
    if(screen.config_fault || first || st.recovering) {st.paused_by_period=st.paused_by_bus=0;st.restore_baud=0;}
    for(int i=0;i<plans;i++) if(screen.config.rules[i].enabled || !screen.config.rules[i].mask) {
        st.paused_by_bus&=~(1u<<i);
        st.paused_by_period&=~(1u<<i);
    }
    static Zone displayed{};
    static bool time_available;
    const bool current_time=screen.network.synced && !screen.network.expired;
    if(grid_ui.open && time_available!=current_time) st.dirty=true;
    time_available=current_time;
    static ArchiveTiming timing{};
    if(first || timing.state!=screen.timing.state || timing.wall!=screen.timing.wall ||
       timing.active!=screen.timing.active || grid_ui.pending) {
        timing=screen.timing;
        if(grid_ui.pending && timing.state!=TimingState::saving) {
            grid_ui.pending=false;
            grid_ui.error=timing.state!=TimingState::confirmed || timing.wall!=grid_ui.draft;
            if(!grid_ui.error) grid_ui.open=false;
        }
        st.dirty=true;
    }
    static ZoneState zone_state;
    if(first || zone_state!=screen.zone_state || displayed.minutes!=screen.zone.minutes) {
        zone_state=screen.zone_state;displayed=screen.zone;st.dirty=true;
    }
    static uint32_t shown_queue,shown_written;
    static uint64_t shown_log,shown_missed;
    static bool storage_issue;
    if(screen.firmware.update.state!=Install::staged) show_store=risk_page=retry_sent=false;
    else if(shown_queue!=screen.queued || shown_log!=screen.waiting_log() || !screen.receipt().matches(shown_receipt) ||
            shown_missed!=screen.past.lost || storage_issue!=screen.storage_issue() ||
            (show_store && shown_written!=screen.records)) {
        shown_queue=screen.queued;shown_log=screen.waiting_log();
        shown_missed=screen.past.lost;storage_issue=screen.storage_issue();shown_written=screen.records;
        risk_page=retry_sent=false;st.dirty=true;update_failed=false;
    }
    static Update shown_update{};
    if(first || shown_update.state!=screen.firmware.update.state || shown_update.progress!=screen.firmware.update.progress) {
        shown_update=screen.firmware.update;st.dirty=true;update_failed=false;
    }
    static BootPhase shown_phase;
    static Blocker shown_reason;
    if(first || screen.firmware.phase!=shown_phase || screen.firmware.blocker!=shown_reason) {
        if(screen.firmware.blocker!=Blocker::none || shown_phase!=screen.firmware.phase) touch_passed=false;
        shown_phase=screen.firmware.phase;shown_reason=screen.firmware.blocker;st.dirty=true;
    }
    refresh_copies();
    tank_ui.update();
    if(tank_ui.from_resume && (tank_ui.review<0 || screen.config_fault || !resume_intent.matches(screen))) {
        // Preserve the outcome on the visible layer when the child
        // closes. A failed contact review must not resemble cancellation.
        resume_notice=tank_ui.good?nullptr:tank_ui.message;
        tank_ui.from_resume=false;
        tank_ui.event(tank_close);
        confirm_resume=resume_intent.matches(screen);
        if(confirm_resume) resume_intent=HoldIntent(screen,Pause::active);
        st.dirty=true;
    }
    output_trial.update();
    update_lamp(screen,first);
    mark_status();
    static AuditState prior;
    static uint64_t prior_lost;
    static unsigned prior_unresolved,prior_models;
    if(log_page>=0 && log_selected<0 && past_log && (screen.past.unresolved!=prior_unresolved || screen.past.models!=prior_models)) {
        const int page=log_page;
        take_log(true);
        if(page*6<panel_history->frozen.used) log_page=page;
        st.dirty=true;
    }
    prior_unresolved=screen.past.unresolved;prior_models=screen.past.models;
    if(log_page>=0 && (screen.past.state!=prior || screen.past.lost!=prior_lost)) {
        if(past_log && log_selected<0 && screen.past.state!=prior) take_log(true);
        st.dirty=true;
    }
    prior=screen.past.state;prior_lost=screen.past.lost;
    static bool prior_pin,can_resume;
    if(first || screen.decision.stopped) resumed_until=0;
    if(!first && prior_pin && screen.hold.reason==Pause::active && !screen.decision.stopped) {
        if(checking && st.tab==4) checking=false;
        resumed_until=screen.now+5000;
    }
    if(checking && (can_resume!=allow_resume(screen) || prior_pin!=prior_stop(screen))) st.dirty=true;
    prior_pin=prior_stop(screen);can_resume=allow_resume(screen);
    // Recreate controls on an intent change so LVGL cancels a held press.
    // In particular the inactive saving indicator must never inherit resume.
    static HoldIntent last_hold{};
    if((checking || screen.config_fault || (st.tab==4 && !st.mode)) && !last_hold.matches(screen)) st.dirty=true;
    last_hold=HoldIntent(screen,Pause::manual);
    static bool was_stopped;
    static uint8_t pin_fault;
    if((checking || st.recovering || (st.tab==4 && !st.mode)) && pin_fault!=screen.pin_fault) st.dirty=true;
    pin_fault=screen.pin_fault;
    if(st.tab==4 && !st.mode && was_stopped!=screen.decision.stopped) st.dirty=true;
    was_stopped=screen.decision.stopped;
    if(pair_view && pair_changed(screen)) st.dirty=true;
    if(confirm_resume && resume_intent.matches(screen) && !resume_intent.current_inputs(screen)) {
        // Force LVGL to discard the previous press target. A subsequent
        // release alone cannot acknowledge an expanded operating scope.
        const HoldIntent next(screen,Pause::active);
        for(int i=0;i<2;++i) if(!changed_contact[i] && resume_intent.guarded[i] &&
           (resume_intent.guarded[i]!=next.guarded[i] || resume_intent.epoch[i]!=next.epoch[i]))
            changed_contact[i]=resume_intent.guarded[i];
        resume_intent=next;
        st.dirty=true;
    }
    if(confirm_resume && (first || !resume_intent.matches(screen) ||
       screen.config_fault || screen.pin_fault || screen.save==SaveState::pending ||
       showing_trial() || (checking && !allow_resume(screen)))) {
        confirm_resume=false;st.dirty=true;
    }
    if(first) {reset_selection();st.recovering=screen.recoverable;}
    if(form.pending && screen.identity_state!=IdentityState::saving) {
        form.pending=false;st.dirty=true;
        if(screen.identity_state==IdentityState::ok) form={};
        else form.error="保存结果未确认，请重试";
    }
    if(st.submitting && screen.save!=SaveState::pending) {
        st.submitting=false;
        st.dirty=true;
        if(st.recovering) {
            if(screen.save==SaveState::ok) {
                st.recovering=false;move(4);reset_selection();query_again();
                static char adopted[144];
                int plans_in_copy=0;
                for(auto &rule:screen.config.rules) plans_in_copy+=rule.mask!=0;
                bool meter=false;
                for(auto &s:screen.config.sensors) meter|=s.protocol!=Protocol::none;
                const char *poll=meter?(screen.simulated?"已恢复模拟采集":"已恢复采集"):"未接入仪表";
                if(plans_in_copy) snprintf(adopted,sizeof adopted,"已采用副本，%s。%d 项计划已停用，点「编辑」可重新启用。",poll,plans_in_copy);
                else snprintf(adopted,sizeof adopted,"已采用副本，%s。未配置自动计划。",poll);
                st.message=adopted;
            } else st.message=screen.recoverable?"写入失败，可重试":"结果未确认，请重启核对";
        } else if(st.tab==1 && (st.section==1 || st.section==2) && st.mode==4) {
            if(screen.save==SaveState::ok) {
                Sensor pending=st.draft.sensors[st.index];
                auto speed=st.draft.baud;
                st.draft=screen.config;
                st.draft.sensors[st.index]=pending;
                st.draft.baud=speed;
                if(st.section==2) {
                    st.paused_by_period|=st.bus_mask;
                    st.period_edit=st.bus_mask;st.period_revision=screen.config_revision;
                }
                else {st.paused_by_bus|=st.bus_mask;st.period_revision=screen.config_revision;}
                strcpy(st.saved_text,"关联计划已停用，取消编辑后也须手动启用");
                st.mode=1;st.message=st.saved_text;
            } else {
                st.bus_retry=!screen.config_fault;
                if(screen.config_fault) {st.draft=screen.config;st.mode=1;}
                st.message=screen.config_fault?"配置未确认，重启后核对":"写入失败，计划仍启用，请检查存储";
            }
        } else if(screen.save==SaveState::ok) {
            if(is_control()) {
                // Action edits and archive-only changes preserve sensor identity.
                if(focus_set.id>=0) focus_set.revision=screen.config_revision;
                if(st.mode==2) {
                    if(st.tab==4) snprintf(st.saved_text,sizeof st.saved_text,"已删除计划 %02d，保留动作配置",st.item+1);
                    else if(st.tab==3) snprintf(st.saved_text,sizeof st.saved_text,"已删除动作 %02d",st.item+1);
                    else snprintf(st.saved_text,sizeof st.saved_text,"已解除 %s 绑定",ports[st.item]);
                    st.message=st.saved_text;
                } else st.message="已保存";
                if(screen.interrupted && !st.origin && (st.tab!=4 || st.mode==2)) {
                    if(st.mode!=2) strcpy(st.saved_text,"已保存");
                    char ids[40];
                    size_t n=strlen(st.saved_text);
                    snprintf(st.saved_text+n,sizeof st.saved_text-n," · 已中断计划 %s 的本轮动作",numbers(ids,screen.interrupted));
                    st.message=st.saved_text;
                }
                st.mode=0;
            } else {
            bool removed=st.mode==2;
            if(st.mode==3) {
                st.restore_baud=screen.config.baud==st.restore_baud?0:st.old_baud;
                snprintf(st.saved_text,sizeof(st.saved_text),"本机串口 %lu 改为 %lu bps",(unsigned long)st.old_baud,(unsigned long)screen.config.baud);
            }
            else if(!removed && st.section!=2)
                snprintf(st.saved_text,sizeof(st.saved_text),"地址 %u 的仪表已保存",screen.config.sensors[st.index].address);
            st.mode=0;st.offset=0;st.message=removed?"已移除":st.saved_text;
            if(screen.interrupted && !st.restore_baud && !st.paused_by_bus && !st.paused_by_period) {
                if(removed) strcpy(st.saved_text,"已移除");
                char ids[40];
                size_t n=strlen(st.saved_text);
                snprintf(st.saved_text+n,sizeof st.saved_text-n," · 已中断计划 %s 的本轮动作",numbers(ids,screen.interrupted));
                if(!fits(st.saved_text,&hc16,447)) snprintf(st.saved_text+n,sizeof st.saved_text-n," · 本轮动作已中断");
                st.message=st.saved_text;
            }
            if(!removed) {
                st.saved=st.index+1;
                int before=0;
                for(int i=0;i<st.index;i++) if(lookup(screen.config.sensors[i].protocol)) ++before;
                st.offset=before/5*5;
            }
            if(st.tab!=1 || st.section!=2 || !st.keep_lines) reset_selection();
            else if(focus_set.id>=0) focus_set.revision=screen.config_revision;
            query_again();
            }
        } else {
            const bool failed_removal=st.tab==1 && st.section==1 && st.mode==2 &&
                screen.save==SaveState::failed && !screen.config_fault;
            const bool plan_delete=is_control() && st.mode==2;
            const bool retry_delete=plan_delete && screen.save==SaveState::failed && !screen.config_fault;
            if(st.tab==4 && screen.config_fault)
                st.uncertain_plan=st.item+1;
            st.mode=failed_removal || retry_delete?2:1;
            st.message=screen.config_fault?"配置未确认，重启后核对":"保存未确认，请检查存储";
            if(st.tab==4 && (retry_delete || (screen.save==SaveState::failed && !screen.config_fault &&
                    screen.config.rules[st.item].enabled && !st.draft.rules[st.item].enabled))) {
                const auto &r=screen.config.rules[st.item];
                snprintf(st.period_error,sizeof st.period_error,"%s · 计划 %02d 仍%s",
                         retry_delete?"删除失败":"停用未保存",st.item+1,r.enabled?"启用":"停用");
                auto n=strlen(st.period_error);
                if(r.count==1) snprintf(st.period_error+n,sizeof st.period_error-n," · 地址 %u",r.when[0].address);
                if(screen.running_at_save&(1u<<st.item))
                    strcat(st.period_error," · 写入失败时动作仍在运行");
                strcat(st.period_error," · 请检查存储");
                st.message=st.period_error;
            }
            else if(retry_delete) {
                strcpy(st.period_error,"移除失败，原配置未变，请检查存储");
                st.message=st.period_error;
            }
            else if(is_control() && st.tab!=4 && screen.save==SaveState::failed && !screen.config_fault)
                st.message="保存失败，原配置未变，请检查存储";
            else if(st.tab==4 && screen.save==SaveState::failed && !screen.config_fault) {
                const Plan &r=st.draft.rules[st.item];
                unsigned old=r.count==1?previous_address(r,0):0;
                if(old) snprintf(st.period_error,sizeof st.period_error,"未保存，计划仍用地址 %u。修改已保留，请检查存储",old);
                else strcpy(st.period_error,screen.gate_refused?(screen.decision.stopped?"保护写入失败，未保存。调度仍暂停，请检查存储":"保护写入失败，未保存。原计划仍有效，请检查存储"):
                            "未保存，原配置未变。修改已保留，请检查存储");
                st.message=st.period_error;
            }
            if(failed_removal) st.message="移除失败，仪表仍保留。请检查存储后重试";
            else if(st.tab==1 && st.section==1 && screen.save==SaveState::failed && !screen.config_fault &&
               rebound(screen.config.sensors[st.index],st.draft.sensors[st.index])) {
                snprintf(st.period_error,sizeof st.period_error,"写入失败，仍读 %u 号。请检查存储并重新试读 %u 号",
                         screen.config.sensors[st.index].address,st.draft.sensors[st.index].address);
                st.message=st.period_error;
            }
            if(screen.save==SaveState::failed && !screen.config_fault) {
                bool adding=st.tab==1 && st.section==1 && st.mode==1 &&
                            !lookup(screen.config.sensors[st.index].protocol);
                if(adding) {
                    strcpy(st.period_error,"添加失败，仪表未接入，请检查存储");
                    st.message=st.period_error;
                }
                if(screen.running_at_save && (adding || (is_control() && st.tab!=4))) {
                    char ids[40];
                    snprintf(st.period_error,sizeof st.period_error,"%s · 写入失败时计划 %s 仍在运行 · 请检查存储",
                             adding?"添加失败，仪表未接入":retry_delete?"移除失败，原配置未变":"保存失败，原配置未变",
                             numbers(ids,screen.running_at_save));
                    st.message=st.period_error;
                }
            }
            if(st.tab==1 && st.section==2 && screen.save==SaveState::failed && !screen.config_fault) {
                const auto &s=screen.config.sensors[st.index];
                snprintf(st.period_error,sizeof st.period_error,"写入失败，仍按 %u 秒采样、%u 秒入库。请检查存储",s.period_s,s.persist_s);
                st.period_retry=true;st.message=st.period_error;
            }
            if(!screen.config_fault && screen.release_failed && screen.save==SaveState::failed)
                st.message=screen.interrupted?"未保存，已中断本轮动作，调度暂停":"未保存，调度暂停，请检查存储";
        }
    }
    if(st.tab==5) {
        auto &p=prefs_ui;auto &n=screen.network;
        const bool link_changed=p.link!=n.link || p.sharing!=n.sharing || p.profile!=n.profile ||
            strcmp(p.network_name,n.ssid) || strcmp(p.saved_name,n.saved_ssid) ||
            p.wifi.generation!=n.generation || strcmp(p.ip,n.ip);
        // Only the covered settings card depends on these metrics.
        // Alarms are rendered independently in the foreground every tick.
        if(!editing_identity && (p.health!=screen.health.stamp || p.storage!=screen.storage ||
           p.medium!=screen.medium || link_changed || p.synced!=n.synced || p.expired!=n.expired ||
           p.manual!=n.manual || p.saved_source!=n.time.save || p.time_rev!=n.time.revision ||
           (p.pane==2 && (p.source!=Journal::epoch() || p.backlogged!=screen.power_warning())) ||
           p.saved!=screen.download.state || p.paused!=screen.download.paused() ||
           p.stopping!=screen.download.stopping || p.finishing!=screen.download.finishing)) st.dirty=true;
    }
    if(!st.tab && timebar.probing() && timebar.probe_ms<screen.now-duration()) {
        timebar.probe_ms=Timeline::unset;st.dirty=true;
    }
    if(!st.tab && (timebar.popup==chart_download || timebar.popup==time_menu)) {
        // The settings page and the chart have different lifetimes. Refresh
        // retry controls even while recheck deliberately suppresses seek().
        static Media shown_medium{};
        static bool shown_clock,shown_low,shown_backlog;
        const bool low=headroom(screen.config,screen.medium,screen.health.disk_total,screen.health.disk_used).copy_low;
        if(shown_medium!=screen.medium || shown_clock!=screen.network.synced || shown_low!=low || shown_backlog!=screen.backlogged) st.dirty=true;
        shown_backlog=screen.backlogged;
        shown_medium=screen.medium;shown_clock=screen.network.synced;shown_low=low;
    }
    if(!st.tab && timebar.popup==chart_download) {
        auto &e=chart_file_ui;const auto &f=screen.download;
        if(e.source!=Journal::epoch() || e.shown!=f.state || e.paused!=f.paused() || (e.paused && e.sharing!=screen.network.sharing) || e.stopping!=f.stopping || e.finishing!=f.finishing ||
           (e.pending && f.ticket==e.pending && !e.progress && f.state==FileState::writing)) st.dirty=true;
    }
    if(!st.tab && timebar.span) {
        if(band.active && (!screen.network.synced || !screen.storage)) {
            band={};st.dirty=true;
        }
        if(band.active && band.ready && (screen.download.state!=band_job_state || screen.download.finishing!=band_finishing)) {
            band_job_state=screen.download.state;band_finishing=screen.download.finishing;st.dirty=true;
        }
        if(!screen.network.synced || !screen.storage) {
            if(timebar.result || timebar.pending) {query_again();st.dirty=true;}
        } else if(!(timebar.popup==chart_download && chart_file_ui.pending &&
                    screen.download.ticket==chart_file_ui.pending && screen.download.previous(screen.storage))) seek();
    }
    if((st.mode==1 || st.mode==3) && (scanning==0 || scanning==2) && st.tab==1 && st.section==1 &&
       (scanning==2 || needs_trial(screen))) {
        static bool last_ok;
        bool ok=screen.probe.matches(st.draft.sensors[st.index],st.draft.baud,screen.now);
        if(ok!=last_ok) st.dirty=true;
        last_ok=ok;
    }
    if(scanning) {
        if(scanning==5 && !screen.probe.busy && screen.probe.request.mode==ProbeMode::assign &&
           (screen.probe.change==Change::expired || screen.probe.change==Change::delayed)) {
            scanning=4;st.dirty=true;
            address_message=screen.probe.change==Change::expired?"试读已过期，未写入":"预检超时，未写入";
        }
        auto v=scanning==1?uint32_t(screen.probe.count)*2+screen.probe.busy:screen.probe.version;
        if(v!=last_probe) st.dirty=true;
        last_probe=v;
    }
    if(field_ui.index>=0) {
        static uint32_t last_field;
        if(last_field!=screen.probe.version) st.dirty=true;
        last_field=screen.probe.version;
    }
    static int64_t clock_minute=-1;
    auto minute=screen.network.synced && !screen.network.expired?screen.network.utc_ms/60000:-1;
    if(st.tab==4 && st.mode==1 && st.draft.rules[st.item].trigger==Trigger::daily && ((st.draft.rules[st.item].once_day && minute!=clock_minute) ||
       (!st.picker && (minute<0)!=(clock_minute<0)))) st.dirty=true;
    if((st.picker==review_plan || confirm_resume) && minute!=clock_minute) st.dirty=true;
    clock_minute=minute;
    static uint32_t storage_stamp;
    static Media last_medium;
    if(protocol_book.open && screen.medium!=last_medium) st.dirty=true;
    if(st.tab==1 && st.section==2 && (screen.health.stamp!=storage_stamp || screen.medium!=last_medium))
        st.dirty=true;
    storage_stamp=screen.health.stamp;last_medium=screen.medium;
    bool redraw=st.dirty;
    // Keep the active stop target through release, only for that same job.
    // Never defer a completed job or the transition to its commit phase.
    if(redraw && screen.download.state==FileState::writing && !screen.download.stopping && !screen.download.finishing) {
        auto stop=screen.download.content==Contents::archive ?
            (st.tab==5 && prefs_ui.pane==2?prefs_ui.stop:nullptr):
            (!st.tab && timebar.popup==chart_download && screen.download.ticket==chart_file_ui.pending?chart_file_ui.stop:nullptr);
        if(stop && lv_obj_has_state(stop,LV_STATE_PRESSED)) {
            redraw=false;
            // Discard the old plot once, without tearing down the pressed key.
            if(had_plot && !timebar.result && canvas) lv_obj_invalidate(canvas);
        }
    }
    if(redraw) rebuild();
    else if(refresh_choices && !st.dirty) {
        refresh_choices=false;
        if(!choices || !form.open || form.pending || held_edit_control()) rebuild();
        else {
            lv_obj_clean(choices);
            draw_choices(choices);
            if(notice_changed || form.error) {
                if(name_notice) lv_obj_delete(name_notice);
                draw_name_notice(lv_obj_get_parent(choices));
            }
        }
    }
    if(period_status) refresh_period_status();
    if(countdown) {
        char label_text[80];snprintf(label_text,sizeof(label_text),"%u 秒后自动退回原版",screen.firmware.remaining);
        text(countdown,label_text,screen.firmware.remaining<=20?danger:ink);
    }
    if((prefs_ui.progress || chart_file_ui.progress) && screen.download.state==FileState::writing) {
        char progress[96];
        const auto &f=screen.download;
        if(f.finishing) {
            if(check_fill) lv_obj_set_width(check_fill,458*int(f.checked_percent)/100);
            if(f.parts>1 && f.checking_part)
                snprintf(progress,sizeof progress,"总进度 %u%%    第 %lu / %lu 份",unsigned(f.checked_percent),
                         (unsigned long)f.checking_part,(unsigned long)f.parts);
            else snprintf(progress,sizeof progress,"核验进度 %u%%",unsigned(f.checked_percent));
        }
        else snprintf(progress,sizeof progress,"已处理 %llu 行数据",(unsigned long long)f.rows);
        if(prefs_ui.progress) text(prefs_ui.progress,progress,sky);
        if(chart_file_ui.progress) text(chart_file_ui.progress,progress,f.finishing?sky:ink);
    }
    refresh_probe();
    wire_age();field_age();
    refresh_control();
    refresh_resume();
    update_check();
    int n=0,ok=0,waiting=0,alerts=0,address=0;
    char buf[125];
    for(int i=0;i<slots;i++) {
        auto &s=screen.config.sensors[i];
        if(!lookup(s.protocol)) continue;
        ++n;
        auto state=freshness(screen.samples[i],s,screen.now);
        if(state==Status::valid) ++ok;
        if(state==Status::waiting) ++waiting;
        if(quality_counts[i]) {
            const auto &q=screen.quality[i];
            auto good=q.summary().good;
            snprintf(buf,sizeof(buf),"%d / %u",good,q.used);
            text(quality_counts[i],q.used?buf:"--",good<q.used?danger:muted);
        }
        auto raw=screen.quality[i].alarm(screen.samples[i],s,screen.now);
        if(raw.code) {++alerts;address=s.address;}
        if(raw.code && state==Status::valid) {
            snprintf(buf,sizeof(buf),st.tab==2?"原码 0x%04X":"报警码非零",unsigned(raw.code));
            text(states[i],buf,danger);
        } else text(states[i],screen.simulated && state==Status::valid?"模拟应答":describe(state),state==Status::valid?ink:state==Status::waiting?muted:danger);
    }
    snprintf(buf,sizeof(buf),screen.simulated?"模拟仪表有效 %d / 已配置 %d":"仪表有效 %d / 已配置 %d",ok,n);
    const auto media=screen.medium;
    const char *failure=media==Media::isolated?"SD 卡已隔离":media==Media::full?"SD 空间不足":media==Media::write_error?"SD 写入失败":
        media==Media::inaccessible || media==Media::missing?"SD 卡不可用":screen.backlogged?"SD 补写中":nullptr;
    char header[176];
    unsigned alarm=0,check=0,unstable=0;
    for(int i=0;i<2;i++) {
        auto state=screen.tanks[i].state(screen.now);
        if(state==TankState::alarm) alarm|=1u<<i;
        if(state==TankState::verify || state==TankState::settling) check|=1u<<i;
        if(state==TankState::unstable) unstable|=1u<<i;
    }
    const char *warning=alarm?(alarm==1?"DI1 报警":alarm==2?"DI2 报警":"DI1 和 DI2 报警"):
        unstable?"输入接点未稳定":check?(check==1?"DI1 接点待复核":check==2?"DI2 接点待复核":"两路输入待复核"):nullptr;
    char storage_tip[64];
    if(screen.pin_sample.current(screen.now)<0 && !screen.pin_fault) warning="引脚读回未知";
    if(!warning && alerts && !screen.recoverable) {
        if(alerts==1) snprintf(storage_tip,sizeof(storage_tip),"地址 %d 报警码非零",address);
        else snprintf(storage_tip,sizeof(storage_tip),"%d 台仪表报警码非零",alerts);
        warning=storage_tip;
    }
    bool in_sampling=st.tab==1 && st.section==2;
    if(!in_sampling && !failure && !warning && !screen.config_fault && !screen.decision.stopped && !screen.pin_fault && ok+waiting==n) {
        auto cap=headroom(screen.config,media,screen.health.disk_total,screen.health.disk_used);
        if(cap.warn()) {
            snprintf(storage_tip,sizeof(storage_tip),"SD 预计可写不足 %d 天",cap.days+1);
            warning=storage_tip;
        }
    }
    auto stop=screen.pin_fault?(screen.pin_sample.current(screen.now)>0?"输出引脚异常":"引脚故障锁定"):screen.recoverable?(st.tab==4?"配置待核对":"旧配置待核对 · 见自动计划"):screen.config_fault?"配置读取失败":screen.decision.stopped?"计划模拟已停止":nullptr;
    if(!screen.config_fault && !screen.pin_fault && (screen.review_object || screen.hold.reason==Pause::configuration))
        stop=screen.release_failed?"暂停未解除":failure || st.tab==4 || screen.power_warning()?"配置待核对":
            warning?"配置待核对":"配置待核对 · 见自动计划";
    if(screen.config_fault && screen.attempted.baud && !screen.pin_fault)
        stop=warning || failure?"保存未确认":"保存未确认 · 自动调度已停";
    if(check && !alarm && !unstable && !stop && !failure && !screen.power_warning() &&
       screen.pin_sample.current(screen.now)>=0) {
        bool linked=false;
        for(auto &binding:screen.config.bindings) {
            int di=guarded_tank(binding.guard);
            if(binding.load!=Load::unused && di>=0 && (check&(1u<<di))) linked=true;
        }
        warning=linked?(check==1?"DI1 接点待复核 · 见设备调试":check==2?"DI2 接点待复核 · 见设备调试":"两路接点待复核 · 见设备调试"):
            check==1?"DI1 接点待复核 · 未关联输出 · 见设备调试":check==2?"DI2 接点待复核 · 未关联输出 · 见设备调试":"两路接点待复核 · 未关联输出 · 见设备调试";
    }
    const bool frozen_status=!st.tab && timebar.span && timebar.result && timebar.result->ok && !failure && !stop && !warning &&
       screen.reader!=ReadHealth::ready && !timebar.full;
    if(frozen_status)
        failure=screen.reader==ReadHealth::recovering?"图表暂停 · 自动恢复中":"图表暂停 · 请联系维护人员";
    const bool split_status=failure && !stop && !warning;
    if(split_status) snprintf(header,sizeof(header),"%s%s",failure,(screen.queued || screen.power_warning())?" · 暂勿断电":"");
    else if(warning && stop) snprintf(header,sizeof(header),"%s    %s%s",stop,warning,screen.power_warning()?" · 暂勿断电":failure?"  · SD 异常":"");
    else snprintf(header,sizeof(header),"%s%s%s%s",failure?failure:"",failure?"   /   ":"",stop?stop:warning?warning:n?buf:"尚未接入仪表",screen.power_warning()?" · 暂勿断电":"");
    // Mirror failures above the keyboard backdrop even on a held press.
    if(choices && form.open && !form.naming()) {
        const char *issue=failure || stop || warning ? header : "";
        if(*issue && !name_alert)
            name_alert=label(lv_obj_get_parent(choices),390,517,566,issue,danger,&hc16,LV_TEXT_ALIGN_RIGHT);
        else if(name_alert && !*issue) {lv_obj_delete(name_alert);name_alert=nullptr;}
        else if(name_alert) text(name_alert,issue,danger);
    }
    text(status_counts,split_status?(n?(screen.simulated?buf+sizeof("模拟")-1:buf):"尚未接入仪表"):"",ok+waiting<n?danger:muted);
    if(status && lv_obj_get_width(status)!=(split_status?209:384))
        lv_obj_set_width(status,split_status?209:384);
    text(status,header,warning || failure || screen.config_fault || screen.decision.stopped || ok+waiting<n?danger:muted);
    // Same registry and conversion for the five fixed rows and the optional
    // cross-page readout. The latter is never maintained while closed.
    auto show=[&](int id,lv_obj_t *where,bool on_paper) {
        auto write=[&](const char *str,uint32_t c) {
            if(on_paper) text(where,str,c);
            else reading_text(where,str,c,!st.night);
        };
        int a=id/width,j=id%width;
        auto &s=screen.config.sensors[a];
        const auto &u=timebar;
        auto unit=lookup(s.protocol)->field[j].unit;
        bool fine=j==0 && s.protocol==Protocol::corrosion;
        if(u.span || u.probing()) {
            double v=NAN;
            if(u.probing()) {
                auto point=screen.live_at(a,j,u.probe_ms);
                if(point.valid && point.ms>=screen.now-duration()) v=point.value;
            } else if(auto t=u.result; t && t->ok) {
                int k=series_for(t->query,id);
                if(k>=0) {
                    if(u.cursor>=0 && u.cursor<t->size) v=t->values[k][u.cursor];
                    else if(u.cursor<0 && t->stats[k].count) v=t->stats[k].aggregate(u.mode);
                }
            }
            if(isfinite(v)) reading(buf,sizeof buf,v,unit,fine);
            write(isfinite(v)?buf:"—",isfinite(v)?ink:muted);
            return;
        }
        auto state=freshness(screen.samples[a],s,screen.now);
        if(state==Status::valid) {
            reading(buf,sizeof(buf),screen.samples[a].values[j],unit,fine);
            write(buf,ink);
        } else write(describe(state),state==Status::waiting?muted:danger);
    };
    for(int i=0;i<5 && values[i];i++) show(value_ids[i],values[i],false);
    if(overview[0]) for(int i=0;i<st.nvisible && overview[i];i++) {
        int row=0;
        while(row<5 && values[row] && value_ids[row]!=st.visible[i]) ++row;
        if(row<5 && values[row]) {
            auto c=lv_color_to_u32(lv_obj_get_style_text_color(values[row],LV_PART_MAIN))&0xffffff;
            text(overview[i],lv_label_get_text(values[row]),(c==card_alarm || c==danger)?danger:(c==card_text || c==ink)?ink:muted);
        } else show(st.visible[i],overview[i],true);
    }
    for(int i=0;i<2 && inputs[i];i++) {
        int v=screen.levels[i];
        auto state=screen.tanks[i].state(screen.now);
        auto level=screen.pin_sample.current(screen.now)<0?"读回未知":v<0?"未稳定":v?"触点断开":"触点闭合";
        if(state==TankState::unused) snprintf(buf,sizeof(buf),"%s · 报警关",level);
        else if(state==TankState::unstable) snprintf(buf,sizeof(buf),"%s",level);
        else snprintf(buf,sizeof(buf),"%s · %s",level,tank_text(state));
        text(inputs[i],buf,state==TankState::alarm?danger:state==TankState::verify?sky:v<0?muted:ink);
    }

    if(st.tab==5 && prefs_ui.pane==4 && wall_label) refresh_zone();
    if(archive_values[0] && st.tab==5) {
        refresh_time();
        bool pending=screen.backlogged && !split_status;
        text(archive_warning,!pending?"":screen.network.time.save==TimeSave::idle?"有记录待写，暂勿断电":"暂勿断电",danger);
        uint32_t counts[]={screen.records,screen.queued,screen.missed,screen.unconfirmed};
        for(int i=0;i<4;++i) {
            snprintf(buf,sizeof(buf),"%lu",static_cast<unsigned long>(counts[i]));
            text(archive_values[i],buf,!counts[i]?muted:i<=1?ink:danger);
        }
    }
    if(canvas && timebar.span) {
        if(redraw || timebar.cursor_labels || screen.reader!=ReadHealth::ready) history_labels(frozen_status);
        timebar.cursor_labels=false;
        return;
    }
    if(canvas && (epoch!=screen.updates || redraw || screen.now-last_draw>=1000)) {
        epoch=screen.updates;
        last_draw=screen.now;
        range_label(st.nvisible?duration():0);
        const auto visible_from=screen.now-duration();
        for(int j=0;j<3;j++) {
            unsigned seconds=unsigned(duration()/3000)*(3-j);
            if(seconds<60) snprintf(buf,sizeof(buf),"−%u 秒",seconds);
            else if(seconds%3600==0) snprintf(buf,sizeof(buf),"−%u 小时",seconds/3600);
            else if(seconds>=3600) snprintf(buf,sizeof(buf),"−%u 小时 %u 分",seconds/3600,seconds%3600/60);
            else if(seconds%60) snprintf(buf,sizeof(buf),"−%u 分 %u 秒",seconds/60,seconds%60);
            else snprintf(buf,sizeof(buf),"−%u 分",seconds/60);
            text(ticks[j],buf,muted);
        }
        if(st.nvisible==1) {
            int id=st.visible[0];
            const auto t=screen.traces[id/width][id%width];
            float lo=INFINITY,hi=-INFINITY;
            for(int j=0;j<t.used;j++) if(t.at(j).valid && t.at(j).ms>=visible_from) {
                float v=t.at(j).value;
                if(v<lo) lo=v;
                if(v>hi) hi=v;
            }
            scale_values(0,lo,hi);
        }
        snprintf(buf,sizeof(buf),st.nvisible>1?"%d 条曲线  ·  独立刻度":"%d 条曲线",st.nvisible);
        int paused=0;
        for(int k=0;k<st.nvisible;k++) paused+=screen.samples[st.visible[k]/width].status==Status::suspended;
        if(paused && paused==st.nvisible) strcpy(buf,"仅显示停采前记录");
        else if(paused) snprintf(buf,sizeof buf,"已选 %d 条中 %d 条停采 · 独立刻度",st.nvisible,paused);
        if(timebar.probing()) {
            auto seconds=(screen.now-timebar.probe_ms)/1000;
            char detail[80];
            snprintf(detail,sizeof detail,"%d 条曲线%s  ·  采样值",st.nvisible,st.nvisible>1?"  ·  独立刻度":"");
            text(chart_detail,detail,muted);
            if(timebar.probe_ms<0) snprintf(buf,sizeof(buf),"开机前，无实时记录");
            else if(seconds<60) snprintf(buf,sizeof(buf),"%lld 秒前",(long long)seconds);
            else snprintf(buf,sizeof(buf),"%lld 分 %02d 秒前",(long long)(seconds/60),int(seconds%60));
        }
        text(runtime,st.message?st.message:(st.nvisible || timebar.probing())?buf:"",st.message?danger:muted);
        lv_obj_invalidate(canvas);
    }
}
}
