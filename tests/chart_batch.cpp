// Keep this fixture independent of the renderer. Real 9.5 worker replays are
// in experiments/memory149. Here arrivals can be delayed deterministically.
#include <assert.h>
#include <stdio.h>
#define LV_OS_NONE 0
#ifdef HC_TEST_PIN
#define LVGL_VERSION_MAJOR 9
#define LVGL_VERSION_MINOR 5
#define LVGL_VERSION_PATCH 0
#define LV_USE_DRAW_SW 1
#define LV_DRAW_SW_DRAW_UNIT_CNT 2
#endif
struct Buffer {
    bool data=true;
    struct {int w,h,stride;} header{1024,600,2048};
    int data_size=1228800;
};
enum { LV_COLOR_FORMAT_RGB565=1, LV_DISPLAY_RENDER_MODE_PARTIAL=2, LV_DISPLAY_RENDER_MODE_DIRECT=3 };
using lv_color_t=unsigned;
struct Point {int x,y;};
struct lv_area_t {int x1,y1,x2,y2;};
struct lv_layer_t {lv_area_t _clip_area;bool parent;unsigned draw_task_head;lv_layer_t *next=nullptr;int opa=255;Buffer *draw_buf=nullptr;int color_format=LV_COLOR_FORMAT_RGB565;};
struct lv_draw_line_dsc_t {
    Point p1,p2;
    struct Base {void *obj=nullptr;lv_layer_t *layer=nullptr;int drop_shadow_opa=0;} base{};
    int points=0,width=2,dash_width=0,round_start=0,round_end=0,opa=255;
};
enum {LV_DRAW_TASK_TYPE_LINE=1,LV_DRAW_TASK_TYPE_FILL=2,LV_OPA_COVER=255};
struct lv_draw_task_t {
    int type;lv_area_t clip_area;int opa;void *draw_dsc;lv_layer_t *target_layer;
};
struct lv_draw_rect_dsc_t {int border_width;};
static unsigned calls,waits,dispatches;
static lv_layer_t target{{20,50,130,74},false,0};
static lv_draw_line_dsc_t observed{};
struct lv_draw_fill_dsc_t {lv_color_t color;int radius;lv_draw_line_dsc_t::Base base{};};
static void lv_draw_fill_dsc_init(lv_draw_fill_dsc_t *p){*p={};}
static int fills,painted;
static lv_draw_fill_dsc_t seen;
static void lv_draw_fill(lv_layer_t *l,lv_draw_fill_dsc_t *p,const lv_area_t*){
    assert(l==&target && !p->base.layer);++l->draw_task_head;seen=*p;++fills;
}
static void lv_draw_sw_fill(lv_draw_task_t *t,lv_draw_fill_dsc_t *p,const lv_area_t *a){
    assert(!target.draw_task_head && t->type==LV_DRAW_TASK_TYPE_FILL);
    assert(t->target_layer==&target && p->base.layer==&target && t->draw_dsc==p);
    assert(t->clip_area.y1==50 && t->clip_area.y2==74 && t->opa==255);
    assert(a->y1<=74 && a->y2>=50);seen=*p;++painted;
}
static void lv_draw_line(lv_layer_t *p,lv_draw_line_dsc_t *s){
    assert(p==&target);observed=*s;++calls;++p->draw_task_head;
}
static void lv_draw_rect(lv_layer_t *p,lv_draw_rect_dsc_t *d,const lv_area_t*){
    assert(p==&target);++calls;p->draw_task_head+=d->border_width?2:1;
}
#if LV_USE_OS
static void lv_draw_dispatch_wait_for_request(){
    assert(target.draw_task_head && !target.parent && waits==dispatches);
    ++waits;
}
static void lv_draw_dispatch(){
    assert(waits==dispatches+1);
    // Alternate wakeups without progress and a single task retiring.
    if(!(++dispatches%2))--target.draw_task_head;
}
#endif
struct Display {lv_layer_t *layer_head;};
static Display display{&target};
static Display *lv_refr_get_disp_refreshing(){return &display;}
extern "C" void hc_curve_line(lv_draw_task_t *,const lv_draw_line_dsc_t *){assert(false);}
#ifdef HC_TEST_PIN
static Buffer frame;
static bool blend,doubled;
static int render=LV_DISPLAY_RENDER_MODE_DIRECT;
static int lv_display_get_render_mode(Display*) {return render;}
static bool lv_display_is_double_buffered(Display*) {return doubled;}
static Buffer *lv_display_get_buf_active(Display*) {return &frame;}
static bool lv_draw_sw_get_blend_handler(int) {return blend;}
#endif
#include "chart_batch.inc"
int main(){
    ChartBatch batch{&target};
    lv_draw_line_dsc_t a{{10,2},{140,90}},b{{140,90},{10,2}};
    lv_draw_line_dsc_t crosses[]={a,b};
    for(auto line:crosses){
        batch.segment(line);
        assert(observed.p1.x==line.p1.x && observed.p2.x==line.p2.x &&
               observed.p1.y==line.p1.y && observed.p2.y==line.p2.y);
    }
    lv_draw_line_dsc_t outside[]={{{0,32},{95,45}},{{20,79},{100,91}},
                   {{135,41},{150,99}},{{14,66},{15,50}}};
    for(auto miss:outside)batch.segment(miss);
    assert(calls==2);
    lv_draw_rect_dsc_t dot{2},single{0};
    batch.point(dot,{32,37,44,49});
    batch.point(dot,{32,75,44,87});
    assert(calls==2);
    batch.point(dot,{32,38,44,50});
    batch.point(dot,{32,74,44,86});
    for(int i=0;i<9;i++)batch.point(single,{32,49,38,55});
    assert(calls==13 && target.draw_task_head==15 && !waits);
    batch.segment(a);
    assert(calls==14 && waits==dispatches);
#if LV_USE_OS
    assert(!target.draw_task_head && dispatches==32);
#else
    assert(target.draw_task_head==16 && !dispatches);
#endif
    assert(batch.managed && !batch.direct);
    display.layer_head=nullptr;
    ChartBatch detached{&target};
    assert(!detached.managed && !detached.direct);
    detached.account(32);
    assert(waits==dispatches);
    display.layer_head=&target;
    target.parent=true;
    for(int i=0;i<64;i++)batch.segment(b);
    assert(calls==78 && waits==dispatches);
    target.parent=false;
    batch.fill(0xff,{18,49,19,54});
    batch.marker(0xab,41,46);
    assert(!painted && !fills);
    batch.marker(0x111,41,47);
    assert(!painted && fills==1 && seen.radius==4 && seen.color==0x111);
    batch.fill(0x222,{20,74,66,74});
    assert(!painted && fills==2 && !seen.radius && seen.color==0x222);
#ifdef HC_TEST_PIN
    target.draw_buf=&frame;
    ChartBatch fast{&target};
    assert(fast.direct);
    fast.fill(0x333,{15,74,110,80});
    assert(!target.draw_task_head && waits==dispatches && painted==1 && fills==2);
    fast.marker(0x444,120,77);
    assert(painted==2 && seen.color==0x444 && seen.radius==4);
    target.opa=140;
    fast.marker(0x555,120,77);
    assert(painted==2 && fills==3 && seen.color==0x555);
    target.opa=255;
    doubled=true;assert(!ChartBatch{&target}.direct);doubled=false;
    blend=true;assert(!ChartBatch{&target}.direct);blend=false;
    --frame.data_size;assert(!ChartBatch{&target}.direct);++frame.data_size;
    frame.header.stride=2044;assert(!ChartBatch{&target}.direct);
    render=LV_DISPLAY_RENDER_MODE_PARTIAL;assert(ChartBatch{&target}.direct);
    Buffer stale;
    target.draw_buf=&stale;assert(!ChartBatch{&target}.direct);
    target.draw_buf=&frame;target.parent=true;assert(!ChartBatch{&target}.direct);
    puts("PASS 9.5 synthetic fill drain, alpha fallback and active buffer checks");
#endif
    printf("PASS chart tile boundaries, clipped points and delayed retirement OS=%d\n",LV_USE_OS);
}
