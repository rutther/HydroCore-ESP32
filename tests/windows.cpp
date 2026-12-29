#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <math.h>
#include <direct.h>
#include <string.h>
#include "lvgl.h"
#include "src/misc/lv_text_private.h"
#include "app.hpp"
#include "hold_journal.hpp"
#include "light_windows.hpp"
#include "restart_drain.hpp"
#include "catalog.hpp"
#include "catalog_refresh.hpp"
#include "meters.hpp"
#include "emblem.hpp"
#include "installation.hpp"
#include "inspection.hpp"
#include "radio_session.hpp"
#include "download.hpp"

using namespace hc;
// The desktop LVGL thread only borrows from the executable's own
// read-only range. If the mapping is different, keep LVGL's normal copy.
static uintptr_t caption_base,caption_length;
static void locate_captions() {
    static const char anchor[]="HydroCore readonly captions";
    MEMORY_BASIC_INFORMATION info{};
    auto image=GetModuleHandleW(nullptr);
    auto cursor=reinterpret_cast<uintptr_t>(image);
    const auto target=reinterpret_cast<uintptr_t>(anchor);
    // A query inside a region only describes the pages from that point
    // onward. Walk from the image base to include earlier literals too.
    while(cursor && cursor<=target && VirtualQuery(reinterpret_cast<void *>(cursor),&info,sizeof info)==sizeof info) {
        if(info.AllocationBase!=image || !info.RegionSize || info.Type!=MEM_IMAGE) return;
        if(target-cursor<info.RegionSize) {
            if(info.Protect==PAGE_READONLY) {
                caption_base=cursor;
                caption_length=info.RegionSize;
            }
            return;
        }
        cursor+=info.RegionSize;
    }
}
extern "C" bool hc_static_text(const char *s) {
    return reinterpret_cast<uintptr_t>(s)-caption_base<caption_length;
}
static HWND window;
static RadioSession mock_radio;
static Downloads mock_jobs;
// Automated runs use an isolated directory. Keep their filename reproducible
// without changing the naming policy in interactive sessions.
static uint32_t export_id() {
    // Automated taps share one isolated folder. Preserve earlier attempts.
    static uint32_t sequence=0x7B000001u;
    return window?GetTickCount():sequence++;
}
static InstallationBox demo_setup{};
static bool hold_catalog=false,swap_catalog=false;
static BootAudit *test_boot=nullptr;
static PastDecisions test_recovered{};
static EmblemBox demo_logo{};
static wchar_t asset_dir[MAX_PATH];
// CSV and logs live in a private session directory. Assets stay beside
// the launcher even after the working directory changes.
static FILE *open_asset(const char *name) {
    if(!*asset_dir) return fopen(name,"rb");
    wchar_t source[MAX_PATH];
    if(swprintf(source,MAX_PATH,L"%ls\\%hs",asset_dir,name)<0) {errno=ENAMETOOLONG;return nullptr;}
    return _wfopen(source,L"rb");
}
static void import_logo(){
    demo_logo.process(".",[](const Emblem *v,Emblem &out){if(v) out=*v;return true;},
                      [](int slot){return open_asset(emblem_names[slot]);});
}
static bool pressed;
static lv_point_t pos;
static lv_indev_t *pointer;
// Test only. The included code is extracted from the version-pinned bridge.
#include "src/display/lv_display_private.h"
#include "src/core/lv_refr_private.h"
#define ESP_LOGE(...)
#define ESP_LOGD(...)
#define ESP_LOGV(...)
using esp_lv_adapter_rotation_t=int;
enum {ESP_LV_ADAPTER_ROTATE_0, ESP_LV_ADAPTER_ROTATE_90, ESP_LV_ADAPTER_ROTATE_270};
#define display_coord_to_phy(...) abort()
#define DISPLAY_BRIDGE_V9_DIFF_BUFFER_COUNT  (3U)
#define DISPLAY_BRIDGE_V9_DIFF_RECT_CAPACITY (LV_INV_BUF_SIZE)
#define DISPLAY_BRIDGE_V9_REPAIR_CAPACITY    (LV_INV_BUF_SIZE * 4U + 4U)
typedef struct {
    uint32_t revision;
    uint16_t pending_count;
    bool valid;
    /* Regions where this framebuffer is behind the latest submitted frame. */
    lv_area_t pending[DISPLAY_BRIDGE_V9_DIFF_RECT_CAPACITY];
} display_bridge_v9_diff_buffer_t;

typedef struct {
    display_bridge_v9_diff_buffer_t buffers[DISPLAY_BRIDGE_V9_DIFF_BUFFER_COUNT];
    uint32_t revision;
} display_bridge_v9_diff_tracker_t;

using Plane=uint16_t[600][1024];
alignas(128) static Plane frames[3];
struct esp_lv_adapter_display_bridge_v9_t {
    struct {
        uint16_t hor_res=1024,ver_res=600;
        int rotation=0;
        uint8_t color_bytes=2,frame_buffer_count=3;
        void *frame_buffers[3]={frames[0],frames[1],frames[2]};
    } runtime;
    display_bridge_v9_diff_tracker_t diff_tracker{};
    void *disp_fb=frames[0], *draw_fb=frames[1];
};
static esp_lv_adapter_display_bridge_v9_t panel;
static Plane *visible=&frames[0], *writing=&frames[1], *available=&frames[2];
static unsigned fixedBytes,swaps,baselines;
static void repair(void *dst,const void *src,size_t size){
    auto offset=(uintptr_t)src-(uintptr_t)visible;
    if(offset>=sizeof(Plane) || size>sizeof(Plane)-offset ||
       (uintptr_t)dst-(uintptr_t)writing!=offset || visible==writing)abort();
    fixedBytes+=size;
    memcpy(dst,src,size);
}
static inline uint16_t bridge_h_res(const esp_lv_adapter_display_bridge_v9_t *impl)
{
    return impl->runtime.hor_res;
}

static inline uint16_t bridge_v_res(const esp_lv_adapter_display_bridge_v9_t *impl)
{
    return impl->runtime.ver_res;
}

static inline esp_lv_adapter_rotation_t bridge_rotation(const esp_lv_adapter_display_bridge_v9_t *impl)
{
    return impl->runtime.rotation;
}

static inline uint8_t bridge_color_bytes(const esp_lv_adapter_display_bridge_v9_t *impl)
{
    return impl->runtime.color_bytes;
}

static uint8_t display_bridge_v9_diff_buffer_index(const esp_lv_adapter_display_bridge_v9_t *impl,
                                                   const void *buffer)
{
    uint8_t count = LV_MIN(impl->runtime.frame_buffer_count,
                           (uint8_t)DISPLAY_BRIDGE_V9_DIFF_BUFFER_COUNT);
    for (uint8_t index = 0; index < count; ++index) {
        if (impl->runtime.frame_buffers[index] == buffer) {
            return index;
        }
    }
    return UINT8_MAX;
}

static void display_bridge_v9_diff_reset_to(esp_lv_adapter_display_bridge_v9_t *impl,
                                            uint8_t current_index)
{
    memset(&impl->diff_tracker, 0, sizeof(impl->diff_tracker));
    if (current_index < DISPLAY_BRIDGE_V9_DIFF_BUFFER_COUNT) {
        impl->diff_tracker.buffers[current_index].valid = true;
    }
}

static void display_bridge_v9_diff_reset(esp_lv_adapter_display_bridge_v9_t *impl)
{
    display_bridge_v9_diff_reset_to(
        impl, display_bridge_v9_diff_buffer_index(impl, impl->disp_fb));
}

static bool display_bridge_v9_diff_rect_valid(const lv_area_t *rect)
{
    return rect->x2 >= rect->x1 && rect->y2 >= rect->y1;
}

static bool display_bridge_v9_diff_rects_touch_or_overlap(const lv_area_t *a,
                                                          const lv_area_t *b)
{
    bool x_overlap = a->x1 <= b->x2 && a->x2 >= b->x1;
    bool y_overlap = a->y1 <= b->y2 && a->y2 >= b->y1;
    bool x_adjacent = a->x2 + 1 == b->x1 || b->x2 + 1 == a->x1;
    bool y_adjacent = a->y2 + 1 == b->y1 || b->y2 + 1 == a->y1;
    return (x_overlap && y_overlap) || (x_adjacent && y_overlap) ||
           (y_adjacent && x_overlap);
}

static bool display_bridge_v9_diff_merge_one(lv_area_t *rects,
                                             uint16_t *count,
                                             uint16_t capacity,
                                             lv_area_t rect)
{
    uint16_t index = 0;
    while (index < *count) {
        if (!display_bridge_v9_diff_rects_touch_or_overlap(&rects[index], &rect)) {
            ++index;
            continue;
        }
        rect.x1 = LV_MIN(rect.x1, rects[index].x1);
        rect.y1 = LV_MIN(rect.y1, rects[index].y1);
        rect.x2 = LV_MAX(rect.x2, rects[index].x2);
        rect.y2 = LV_MAX(rect.y2, rects[index].y2);
        rects[index] = rects[--(*count)];
        index = 0;
    }
    if (*count >= capacity) {
        return false;
    }
    rects[(*count)++] = rect;
    return true;
}

static void display_bridge_v9_diff_area_to_physical(
    const esp_lv_adapter_display_bridge_v9_t *impl,
    const lv_area_t *logical,
    lv_area_t *physical)
{
    const esp_lv_adapter_rotation_t rotation = bridge_rotation(impl);
    if (rotation == ESP_LV_ADAPTER_ROTATE_0) {
        *physical = *logical;
        return;
    }

    int x1 = 0;
    int y1 = 0;
    int x2 = 0;
    int y2 = 0;
    display_coord_to_phy(logical->x1, logical->y1, &x1, &y1,
                         rotation, bridge_h_res(impl), bridge_v_res(impl));
    display_coord_to_phy(logical->x2, logical->y2, &x2, &y2,
                         rotation, bridge_h_res(impl), bridge_v_res(impl));

    physical->x1 = LV_MIN(x1, x2);
    physical->y1 = LV_MIN(y1, y2);
    physical->x2 = LV_MAX(x1, x2);
    physical->y2 = LV_MAX(y1, y2);
}

static bool display_bridge_v9_diff_capture_current(
    const esp_lv_adapter_display_bridge_v9_t *impl,
    const lv_display_t *disp,
    lv_area_t *current,
    uint16_t *current_count,
    bool to_physical)
{
    *current_count = 0;
    const esp_lv_adapter_rotation_t rotation = bridge_rotation(impl);
    const bool rotated = to_physical && rotation != ESP_LV_ADAPTER_ROTATE_0;
    const bool swapped = rotation == ESP_LV_ADAPTER_ROTATE_90 ||
                         rotation == ESP_LV_ADAPTER_ROTATE_270;
    const int32_t logical_w = rotated && swapped ?
                              bridge_v_res(impl) : bridge_h_res(impl);
    const int32_t logical_h = rotated && swapped ?
                              bridge_h_res(impl) : bridge_v_res(impl);
    uint16_t count = LV_MIN(disp->inv_p, (uint16_t)LV_INV_BUF_SIZE);
    for (uint16_t index = 0; index < count; ++index) {
        if (disp->inv_area_joined[index]) {
            continue;
        }
        lv_area_t rect = disp->inv_areas[index];
        rect.x1 = LV_MAX(rect.x1, 0);
        rect.y1 = LV_MAX(rect.y1, 0);
        rect.x2 = LV_MIN(rect.x2, logical_w - 1);
        rect.y2 = LV_MIN(rect.y2, logical_h - 1);
        if (rotated) {
            display_bridge_v9_diff_area_to_physical(impl, &rect, &rect);
            rect.x1 = LV_MAX(rect.x1, 0);
            rect.y1 = LV_MAX(rect.y1, 0);
            rect.x2 = LV_MIN(rect.x2, (int32_t)bridge_h_res(impl) - 1);
            rect.y2 = LV_MIN(rect.y2, (int32_t)bridge_v_res(impl) - 1);
        }
        if (!display_bridge_v9_diff_rect_valid(&rect)) {
            continue;
        }
        if (*current_count >= DISPLAY_BRIDGE_V9_DIFF_RECT_CAPACITY) {
            *current_count = 0;
            return false;
        }
        current[(*current_count)++] = rect;
    }
    return *current_count != 0;
}

static void display_bridge_v9_diff_commit(
    esp_lv_adapter_display_bridge_v9_t *impl,
    uint8_t target_index,
    const lv_area_t *current,
    uint16_t current_count)
{
    if (impl->diff_tracker.revision == UINT32_MAX) {
        memset(&impl->diff_tracker, 0, sizeof(impl->diff_tracker));
    }
    uint32_t revision = ++impl->diff_tracker.revision;
    uint8_t count = LV_MIN(impl->runtime.frame_buffer_count,
                           (uint8_t)DISPLAY_BRIDGE_V9_DIFF_BUFFER_COUNT);
    for (uint8_t index = 0; index < count; ++index) {
        display_bridge_v9_diff_buffer_t *state =
            &impl->diff_tracker.buffers[index];
        if (index == target_index || !state->valid) {
            continue;
        }
        uint16_t pending_count = state->pending_count;
        for (uint16_t rect = 0; rect < current_count; ++rect) {
            if (!display_bridge_v9_diff_merge_one(
                        state->pending, &pending_count,
                        DISPLAY_BRIDGE_V9_DIFF_RECT_CAPACITY, current[rect])) {
                state->valid = false;
                state->pending_count = 0;
                break;
            }
        }
        if (state->valid) {
            state->pending_count = pending_count;
        }
    }
    impl->diff_tracker.buffers[target_index] =
    (display_bridge_v9_diff_buffer_t) {
        .revision = revision,
        .pending_count = 0, .valid = true, .pending = {},
    };
}
#define HC_ROWS_COPY repair
/* RGB565, 1024 x 600, zero rotation. Caller owns a detached CPU target.
 * All geometry is inclusive, as in LVGL. Scratch space depends only on
 * the number of dirty inputs, never on the number of resulting gaps. */
#ifndef HC_ROWS_COPY
#define HC_ROWS_COPY memcpy
#endif
static bool hc_rect_ok(const lv_area_t *r) {
    return 0 <= r->x1 && r->x1 <= r->x2 && r->x2 < 1024 &&
           0 <= r->y1 && r->y1 <= r->y2 && r->y2 < 600;
}
static inline void hc_row_segment(uint8_t *to, const uint8_t *from,
                                  int x, int end, int y, int stop) {
    const size_t width = (size_t)(end-x)*2;
    size_t offset = (size_t)y*2048 + (size_t)x*2;
    if (width == 2048) {
        HC_ROWS_COPY(to+offset,from+offset,width*(size_t)(stop-y));
        return;
    }
    for (; y < stop; ++y, offset+=2048)
        HC_ROWS_COPY(to+offset,from+offset,width);
}
static bool hc_repair_rows(void *destination, const void *source,
                           const lv_area_t *pending, unsigned pn,
                           const lv_area_t *fresh, unsigned fn) {
    if (!destination || !source || source==destination ||
        pn>LV_INV_BUF_SIZE || fn>LV_INV_BUF_SIZE ||
        (pn && !pending) || (fn && !fresh)) return false;
    uint8_t order[LV_INV_BUF_SIZE];
    for (unsigned i=0; i<pn; ++i) if (!hc_rect_ok(&pending[i])) return false;
    for (unsigned i=0; i<fn; ++i) {
        if (!hc_rect_ok(&fresh[i])) return false;
        unsigned at=i;
        while (at && fresh[order[at-1]].x1>fresh[i].x1) {
            order[at]=order[at-1];
            --at;
        }
        order[at]=(uint8_t)i;
    }
    for (unsigned p=0; p<pn; ++p) {
        const lv_area_t *box=&pending[p];
        const int end=box->x2+1;
        for (int y=box->y1; y<=box->y2;) {
            // Reuse identical horizontal spans until an active edge changes.
            int stop=box->y2+1;
            for (unsigned i=0;i<fn;++i) {
                const lv_area_t *r=&fresh[i];
                if (r->x2<box->x1 || r->x1>=end || r->y2<y) continue;
                int edge=r->y1>y ? r->y1 : r->y2+1;
                if (edge<stop) stop=edge;
            }
            int x=box->x1;
            for (unsigned i=0;i<fn && x<end;++i) {
                const lv_area_t *r=&fresh[order[i]];
                if (r->x1>=end) break;
                if (r->y1>y || r->y2<y || r->x2<x) continue;
                if (x<r->x1) hc_row_segment((uint8_t*)destination,(const uint8_t*)source,x,r->x1,y,stop);
                x=r->x2+1;
            }
            if (x<end) hc_row_segment((uint8_t*)destination,(const uint8_t*)source,x,end,y,stop);
            y=stop;
        }
    }
    return true;
}


static bool hc_prepare(esp_lv_adapter_display_bridge_v9_t *impl,
                       lv_display_t *disp, lv_area_t *current,
                       uint16_t *count, uint8_t *target) {
    if (!disp || disp->inv_p>LV_INV_BUF_SIZE ||
        bridge_color_bytes(impl)!=2 || bridge_h_res(impl)!=1024 || bridge_v_res(impl)!=600 ||
        bridge_rotation(impl)!=ESP_LV_ADAPTER_ROTATE_0 ||
        !display_bridge_v9_diff_capture_current(impl,disp,current,count,false)) return false;
    *target=display_bridge_v9_diff_buffer_index(impl,impl->draw_fb);
    const uint8_t source=display_bridge_v9_diff_buffer_index(impl,impl->disp_fb);
    if (*target>=3 || source>=3 || source==*target) return false;
    const display_bridge_v9_diff_buffer_t *latest=&impl->diff_tracker.buffers[source];
    const display_bridge_v9_diff_buffer_t *old=&impl->diff_tracker.buffers[*target];
    if (!latest->valid || latest->revision!=impl->diff_tracker.revision) return false;
    const lv_area_t all={0,0,1023,599};
    return hc_repair_rows(impl->draw_fb,impl->disp_fb,
                          old->valid ? old->pending : &all,
                          old->valid ? old->pending_count : 1,current,*count);
}

static void init_planes(){
    memset(writing,0xf1,sizeof(Plane));
    memset(available,0x7a,sizeof(Plane));
    display_bridge_v9_diff_reset(&panel);
}
static void present(lv_display_t *d){
    if(d!=lv_refr_get_disp_refreshing() || panel.disp_fb!=visible || panel.draw_fb!=writing)abort();
    lv_area_t current[DISPLAY_BRIDGE_V9_DIFF_RECT_CAPACITY];
    uint16_t count=0;
    uint8_t target=UINT8_MAX;
    bool reset=false;
    if(!hc_prepare(&panel,d,current,&count,&target))abort();
    if(!panel.diff_tracker.buffers[target].valid)baselines++;
    swaps++;
    auto retire=visible;
    visible=writing;
    writing=available;
    available=retire;
    panel.disp_fb=visible;
    panel.draw_fb=writing;
    if(reset)display_bridge_v9_diff_reset(&panel);
    else display_bridge_v9_diff_commit(&panel,target,current,count);
    if(lv_display_get_render_mode(d)==LV_DISPLAY_RENDER_MODE_DIRECT){
        if(d->buf_act->data!=(uint8_t*)visible || lv_display_is_double_buffered(d))abort();
        d->buf_act->data=(uint8_t*)writing;
        d->buf_act->unaligned_data=writing;
    }
}



static App app;
static Trial demo_boot;
static Startup checks{true,true,true,true,true,true,true};
static TrialNote simulated_note;
static const uint8_t old_image[32]={1},new_image[32]={2};
static void simulate_transfer(bool changed=false,bool missing=false) {
    auto stamp=app.stamp();
    simulated_note.stage(old_image,new_image,stamp);
    if(changed) ++stamp.generation;
    if(missing) simulated_note={};
    checks.transfer=simulated_note.enter(old_image,new_image,stamp);
}
static bool faulty_package,lose_final_ack;
static RestartDrain demo_drain;
static int64_t started_update;
static bool demo_install(Request r,const RestartReceipt &seen) {
    auto &u=demo_boot.info.update;
    if(!app.screen().accept_update(u,r,seen)) return false;
    if(r==Request::retry_media) return true;
    if(r==Request::inspect || r==Request::install) {
        auto &d=app.screen();
        auto error=maintenance_ready(d,demo_boot.info,d.health,d.network.sharing,d.probe.busy || d.download.state==FileState::writing);
        if(error!=Install::idle) {u.state=error;return true;}
    }
    if(r==Request::inspect) {
        strcpy(u.version,"0.1.2");
        u.state=Install::preview;
    } else if(r==Request::close) u={};
    else if(r==Request::install) {
        u.state=Install::writing;
        started_update=app.screen().now;
    } else return demo_drain.begin(u,app.screen(),r,seen,app.screen().now);
    return true;
}
static void check_demo(int64_t ms) {
    if(demo_boot.info.phase==BootPhase::testing) {
        checks.maintenance=maintenance_state(app.screen());
        while(demo_boot.info.phase==BootPhase::testing && ms-demo_boot.prior>500)
            demo_boot.tick(demo_boot.prior+500,checks);
        demo_boot.tick(ms,checks);
        demo_boot.finish(true);
        if(demo_boot.info.phase==BootPhase::restored) {
            if(checks.transfer!=Transfer::missing) {
                simulated_note.mark(demo_boot.info.expired?Progress::timeout:Progress::manual);
                demo_boot.info.receipt=simulated_note.result(old_image,new_image,true,false);
            } else demo_boot.info.phase=BootPhase::normal;
            strcpy(demo_boot.info.version,demo_boot.info.previous);
            strcpy(demo_boot.info.build,"sim-old");strcpy(demo_boot.info.slot,"ota_0");
        }
    }
    auto &u=demo_boot.info.update;
    if(u.state==Install::writing) {
        if(ms-started_update>=2000) u.state=faulty_package?Install::signature:Install::staged;
        else u.progress=42;
    }
    if(app.screen().medium!=Media::isolated) app.accounted(app.screen().log.produced);
    app.firmware(demo_boot.info);
}
static Record staging;
static Record banks[2]{};
static Record &slot_image(int i) { return i==staging_slot?staging:banks[i]; }
static uint32_t base;
#ifdef HC_LCD_PROFILE
#include "../bench/lcd_profile.inc"
#endif
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *buf) {
#ifdef HC_LCD_PROFILE
    LARGE_INTEGER before;QueryPerformanceCounter(&before);
#endif
    (void)a;
    if(buf!=(uint8_t*)writing)abort();
    if(lv_display_flush_is_last(d))present(d);
#ifdef HC_LCD_PROFILE
    frame_probe.add(*a,before);
#endif
    if(window && lv_display_flush_is_last(d)) InvalidateRect(window,nullptr,FALSE);
    lv_display_flush_ready(d);
}
static void read_pointer(lv_indev_t *,lv_indev_data_t *v){
    bool consumed=wake_display(pressed);
    v->point=pos;v->state=pressed && !consumed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){
    if(m==WM_CLOSE){DestroyWindow(w);return 0;}
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
    if(m==WM_PAINT){
        PAINTSTRUCT paint;HDC dc=BeginPaint(w,&paint);
        struct {BITMAPINFOHEADER h;DWORD masks[3];} bi{};
        bi.h.biSize=sizeof(bi.h);bi.h.biWidth=1024;bi.h.biHeight=-600;bi.h.biPlanes=1;
        bi.h.biBitCount=16;bi.h.biCompression=BI_BITFIELDS;
        bi.masks[0]=0xf800;bi.masks[1]=0x07e0;bi.masks[2]=0x001f;
        SetDIBitsToDevice(dc,0,0,1024,600,0,0,0,600,visible,reinterpret_cast<BITMAPINFO*>(&bi),DIB_RGB_COLORS);
        EndPaint(w,&paint);return 0;
    }
    if(m==WM_LBUTTONDOWN || m==WM_LBUTTONUP || m==WM_MOUSEMOVE) {
        pos.x=short(LOWORD(b));pos.y=short(HIWORD(b));
        if(m==WM_LBUTTONDOWN){SetCapture(w);pressed=true;}
        if(m==WM_LBUTTONUP){pressed=false;ReleaseCapture();}
        if(m!=WM_MOUSEMOVE && pointer) lv_indev_read(pointer);
        return 0;
    }
    if(m==WM_MOUSEWHEEL) {
        POINT p{short(LOWORD(b)),short(HIWORD(b))};
        ScreenToClient(w,&p);
        bool consumed=wake_display(true);wake_display(false);if(consumed) return 0;
        int end=short(HIWORD(a))>0?90:25;
        view_touch(2,p.x-48,p.y,p.x+48,p.y);
        view_touch(2,p.x-end,p.y,p.x+end,p.y);
        view_touch(0,0,0,0,0);
        return 0;
    }
    if(m==WM_CAPTURECHANGED) pressed=false;
    return DefWindowProcW(w,m,a,b);
}
static void make_window(){
    WNDCLASSW c{};
    c.lpfnWndProc=proc;c.lpszClassName=L"HydroCore7B";c.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    RegisterClassW(&c);
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT r{0,0,1024,600};AdjustWindowRect(&r,style,FALSE);
    window=CreateWindowW(c.lpszClassName,L"HydroCore 7B   /   LVGL   ·   离线演示",style,CW_USEDEFAULT,CW_USEDEFAULT,
                         r.right-r.left,r.bottom-r.top,nullptr,nullptr,nullptr,nullptr);
    if(!window) ExitProcess(2);
    ShowWindow(window,SW_SHOW);
}
static Clock demo_time;
static Journal demo_log;
static PanelTrend demo_trend;
// Keep zeroed storage in BSS, separate from the relocated pointer in the PE.
static StatisticPage alternatives[StatisticPages::limit];
static unsigned history_requests;
static Accumulator work;
static bool deliver,defer_history,break_read,lag_read;
static unsigned cancellations;
static bool pressure;
static int dense_count;
static void stress_fixture(const Query &q) {
    auto &t=demo_trend;
    t.query=q;t.size=int((q.range.until_ms-q.range.from_ms+q.step-1)/q.step);
    if(t.size>bins || q.n!=10 || t.size!=4296 || q.step!=hour_ms) ExitProcess(90);
    t.values.stride=t.size;
    // Synthetic bins do not come from the last SD query. Drop both its
    // cached modes and its source metadata. Requesting another mode will
    // regenerate this one-sample-per-bin fixture with its fixed 0..100 axes.
    t.alternatives=nullptr;
    t.estimated=0;t.report={};t.report.epoch=Journal::epoch();
    for(auto &s:t.stats)s={};
    t.ok=t.any=true;
    dense_count=t.size*q.n;
    for(int i=0;i<q.n;i++) {
        t.low[i]=0;t.high[i]=100;
        for(int j=0;j<t.size;j++) {
            float value=7+9*i+3*sinf(float(j)*.019f)+((j%5)-2)*0.8f;
            if(j>1100 && j<1800) value=7+9*i;
            if(j==900 && i==1) value=100;
            if(j==3200 && i==8) value=0;
            t.values[i][j]=j>=2400 && j<2700?NAN:value;
            if(!isfinite(t.values[i][j]))continue;
            auto &stat=t.stats[i];
            if(!stat.count || value<stat.minimum)stat.minimum=value;
            if(!stat.count || value>stat.maximum)stat.maximum=value;
            stat.last=value;stat.last_ms=q.range.from_ms+(j+1)*q.step-1;
            stat.sum+=value;++stat.count;
        }
    }
}
static Discovery discovery;
static TestBus bus;
static bool proof_only_11=false,move_11=false;
static bool delay_trial=false;
static bool ask(const Query &q) {
    if(!q.n) {deliver=false;++cancellations;return true;}
    ++history_requests;
    if(defer_history) return true;
    if(pressure && q.range.until_ms-q.range.from_ms==179*day_ms) stress_fixture(q);
    else demo_trend.load(".",q,work,nullptr,[](int i){return &alternatives[i];},[](StatisticPage*){});
    deliver=true;
    return true;
}
static Display projected;
static bool pins_fault,pins_recover,pin_write_fail,reject_config_once,fail_after_stage;
static bool fail_after_store;
// Keep the simulated stop journal independent of the three config records.
// No file access unless a replay fixture is explicitly requested by a test.
using StopJ=HoldJournal;
struct StopImage {
    uint32_t fields[5]{};
    uint8_t present=0,reserve=0;
    StopJ::Field get(unsigned slot) const {
        if(slot==4) return {reserve?StopJ::Read::valid:StopJ::Read::missing,reserve};
        return {present&(1u<<slot)?StopJ::Read::valid:StopJ::Read::missing,fields[slot],slot==3?fields[4]:0};
    }
};
static StopImage stop_image{};
static bool save_stop_marker=false,skip_primary=false,skip_stop=false,lose_primary=false;
static unsigned stop_writes=0,final_writes=0;
static bool defer_gate_fault=false,bad_unlock=false,cut_after_record=false,gate_failure=false,fail_ack=false;
static bool fail_one_ack=false,reject_di_once=false;
static unsigned trip_read_errors=0;
static StopJ::Field sim_gate_read(StopJ::Key key) {
    if(trip_read_errors&(1u<<unsigned(key))) return {StopJ::Read::error,0};
    return stop_image.get(unsigned(key));
}
static bool sim_stop_write(StopJ::Key key,uint64_t word) {
    if(key==StopJ::Key::lock && !word && (stop_image.present&4) && !stop_image.fields[2]) return true;
    if(key==StopJ::Key::witness && (stop_image.present&8) && stop_image.get(3).seal()==word) return true;
    ++stop_writes;
    if(!defer_gate_fault && fail_ack && key==StopJ::Key::witness) {
        if(fail_one_ack) fail_ack=false;
        return false;
    }
    if(!defer_gate_fault && bad_unlock && key==StopJ::Key::lock && !word) return false;
    if(!defer_gate_fault && gate_failure && key==StopJ::Key::lock && word) return false;
    if(!defer_gate_fault && (skip_stop || (skip_primary && key==StopJ::Key::hold))) return false;
    if(key==StopJ::Key::reserve) {
        stop_image.reserve=word?uint8_t(stop_image.reserve|word):0;
        return true;
    }
    if(key==StopJ::Key::witness) stop_image.fields[4]=uint32_t(word>>32);
    stop_image.fields[unsigned(key)]=uint32_t(word);
    stop_image.present|=1u<<unsigned(key);
    return defer_gate_fault || !(lose_primary && key==StopJ::Key::hold);
}
static void sim_write_marker(bool fail=false) {
    const auto &h=app.screen().hold;
    if(h.write!=PauseWrite::pending) return;
    const auto seen=StopJ::inspect(sim_gate_read,app.hold_target()!=StopJ::run);
    app.retain_stop(seen);
    auto target=app.hold_target();
    bool uncertain=false;
    auto prior=StopJ::tagged(StopJ::stopped(h.reason,h.previous_pins),app.screen().review_object);
    uint32_t primary=0;
    if(target==StopJ::run) {
        if(!app.verify_resume(prior,seen)) return;
        primary=seen.primary;
    }
    auto ok=StopJ::save(target,prior,
        [fail](StopJ::Key key,uint64_t word){return !fail && sim_stop_write(key,word);},
        [](bool){return !app.screen().config_fault && !app.screen().pin_fault;},&uncertain,app.stamp().subject || app.screen().review_object,app.stamp().seal(),primary,&seen);
    if(uncertain) app.unconfirmed_stop();
    else app.confirm_marker(target,ok);
}
static bool record_demo,limits,faults,intermittent,warn_check,alarm_archive,split_export,trip_check,mean_check,decimal_check;
static FILE *seeding;
static bool render=true;
static void record_window(const Snapshot &snap,void*) {
    if(!record_demo) return;
    const auto w=app.pending_window(snap);
    if(seeding) {
        auto e=encode_entry({1,w.stamp,w.sample,w.basis});
        app.stored(fwrite(&e,sizeof(e),1,seeding)==1);
        return;
    }
    auto result=demo_log.try_append(".",1,w.sample,w.stamp,w.basis);
    if(lose_final_ack && demo_boot.info.update.state==Install::restarting && result==AppendResult::confirmed) {
        lose_final_ack=false;
        result=AppendResult::uncertain;
    }
    app.stored(archived(result),result==AppendResult::uncertain);
}
static bool pending_demo;
static bool reject_stop_once;
static bool source_lost,space_query_error,cleanup_error,changed_preview;
static int unclear_publish;
static bool reject_retry,folder_failure,hold_retry,failed_close;
static CopySpace test_capacity() {
    space_query_error=false;
    return CopySpace::unknown;
}
static CopyControl pending_write;
static ChartCapture chart_file;
static float chart_bins[max_lines*bins];
static bool export_demo(Span range,bool cancel,const ChartRequest *request,uint32_t source) {
    if(cancel) {
        if(reject_stop_once) {reject_stop_once=false;return false;}
        if(!pending_demo || app.screen().download.state!=FileState::writing || !pending_write.claim(CopyControl::stop)) return false;
        auto result=copy_csv(".",app.screen().download.range,export_id(),nullptr,max_part_rows,&pending_write,nullptr,app.screen().download.ticket?&chart_file:nullptr);
        app.copied(result);pending_demo=false;
        return result.state==FileState::cancelled;
    }
    if(app.screen().reader!=ReadHealth::ready || source!=Journal::epoch() || !app.screen().local_copy_ready() || !app.screen().download.accepts_copy()) return false;
    if(reject_retry && app.screen().download.state==FileState::unconfirmed) {reject_retry=false;return false;}
    if(hold_retry && app.screen().download.state==FileState::unconfirmed) {
        hold_retry=false;pending_demo=true;source_lost=true;
    }
    auto reserve=[](size_t count)->ChartCapture*{
        if(count>max_lines*bins)return nullptr;
        chart_file.values=count?chart_bins:nullptr;
        chart_file.capacity=count;
        return &chart_file;
    };
    if(request && (request->revision!=app.screen().chart_revision ||
                   !ChartCapture::snapshot(*request,reserve) || !chart_file.valid(range))) return false;
    if(changed_preview && request && request->content==Contents::selected) {
        ++chart_file.source[0].count; // The stored sequence differs from this preview.
        changed_preview=false;
    }
    if(pending_demo) {
        CopyStatus preview{};preview.state=FileState::writing;preview.range=range;
        if(request) {preview.content=request->content;preview.ticket=request->ticket;}
        pending_write.reset(source);pending_write.advance(50);
        app.copied(pending_write.snapshot(preview));return true;
    }
    const char *root=".";
    if(source_lost) {
        // Automation runs in a fresh private directory. A working export
        // destination with no log directory isolates a source open failure.
        if(_mkdir("nohistory")) return false;
        root="nohistory";source_lost=false;
    }
    CopyControl control{};control.reset(source);
    auto id=export_id();
    auto status=copy_csv(root,range,id,space_query_error?test_capacity:nullptr,split_export?100:max_part_rows,&control,nullptr,request?&chart_file:nullptr);
    if((unclear_publish || failed_close) && status.state==FileState::done) {
        status.close_fault=failed_close && !unclear_publish;
        // Desktop UI exercise only. Real publication errors are injected in archive_failure.cpp.
        if(unclear_publish) --unclear_publish;
        status.state=FileState::unconfirmed;status.uncertain_id=id;
        status.uncertain_epoch=status.report.epoch;
        status.parts=status.rows=0;status.name[0]=0;status.residue=true;
    }
    if(cleanup_error) status.residue=true; // UI fault injection, no file left on disk
    app.copied(status);
    return true;
}
bool hc::reveal_csv(const CopyStatus &status) {
    if(folder_failure) return false;
    if(status.previous(app.screen().storage)) return false;
    if(status.state!=FileState::done || !status.parts || strspn(status.name,"0123456789ABCDEF")!=8 ||
       strcmp(status.name+8,status.parts==1?".CSV":"")) return false;
    wchar_t dest[MAX_PATH]{},name[MAX_PATH]{};
    auto n=GetCurrentDirectoryW(MAX_PATH,dest);
    if(!n || n>=MAX_PATH || swprintf(name,MAX_PATH,L"%ls\\%hs",dest,status.name)<=0) return false;
    auto attributes=GetFileAttributesW(name);
    if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT) ||
       bool(attributes&FILE_ATTRIBUTE_DIRECTORY)!=(status.parts>1)) return false;
    // Automated replay checks the directory and file in its own temporary workspace.
    if(!window) return true;
    auto target=status.parts>1?name:dest;
    return INT_PTR(ShellExecuteW(window,L"open",target,nullptr,nullptr,SW_SHOWNORMAL))>32;
}
static bool inspect_recovery=false;
static bool after_plan_boot=false, reject_after_disarm=false,unconfirmed_after_add=false,lost_after_add=false;
static BootEvidence nvs_evidence() {
    auto present=[](const Record &slot) {
        for(auto octet:slot.bytes) if(octet) return true;
        return false;
    };
    return {present(staging)?&staging:nullptr,false,uint8_t(present(banks[0]) | (present(banks[1])<<1))};
}
static unsigned pulse_count=0,pulse_mask=0;
static unsigned rises[channels]{},last_duty[channels]{},asymmetric=0;
static bool check_pair=false;
static void trace_decision() {
    if(!save_stop_marker) return;
    unsigned mask=0;
    for(int i=0;i<plans;++i) if(app.screen().decision.state[i]==Decision::running) mask|=1u<<i;
    pulse_count+=unsigned(__builtin_popcount(mask & ~pulse_mask));
    pulse_mask=mask;
    auto &v=app.screen().decision;
    for(int k=0;k<channels;k++) {
        if(!last_duty[k] && v.duty[k]) ++rises[k];
        last_duty[k]=v.duty[k];
    }
    if(check_pair && v.duty[0]!=v.duty[1]) ++asymmetric;
}
static void step(int64_t ms){
    auto &u=demo_boot.info.update;
    if(u.state==Install::restarting && demo_drain.pause_poll(u,app,ms,record_window,nullptr)) {
        // Desktop writes are synchronous. Use the same final-window fence as
        // the device, without pretending to exercise the FreeRTOS queue.
        if(!demo_drain.commit(u,app.screen(),ms,true)) {check_demo(ms);return;}
        strcpy(demo_boot.info.previous,"0.1.1");
        strcpy(demo_boot.info.version,u.version);u={};
        strcpy(demo_boot.info.build,"sim-next");
        strcpy(demo_boot.info.slot,"ota_1");
        simulate_transfer();
        demo_boot.begin(ms);
        demo_drain={};
    }
    bool pending=app.pending();
    if(!pending) app.sync_archive(demo_time,ms,record_window,nullptr);
    if(pending && app.screen().hold.write==PauseWrite::pending && app.screen().hold.requested!=Pause::active)
        sim_write_marker();
    if(pending) {
        auto put=[](int i,const Record &r,void*){
                    if(i!=staging_slot) ++final_writes;
                    if(reject_config_once) {reject_config_once=false;return false;}
                    if(fail_after_stage && i!=staging_slot) return false;
                    slot_image(i)=r;return true;};
        auto get=[](int i,Record &r,void*){
            r=slot_image(i);
            return !(fail_after_store || cut_after_record) || i==staging_slot;
        };
        {
            ConfigGate gate{sim_gate_read,sim_stop_write,[](){return app.screen().hold.write==PauseWrite::idle;}};
            bool ok=app.commit_guarded(gate,put,get,nullptr);
            app.apply(ok,ms,record_window,nullptr,&demo_time,&gate);
        }
    }
    if(pending && app.screen().config_fault && app.screen().hold.requested!=Pause::active)
        sim_write_marker();
    if(pending && app.screen().save==SaveState::ok) {
        if(defer_gate_fault) {defer_gate_fault=false;stop_writes=final_writes=0;}
        if(unconfirmed_after_add) {unconfirmed_after_add=false;fail_after_stage=true;}
        if(lost_after_add) {lost_after_add=false;fail_after_store=true;}
        if(reject_after_disarm) {reject_after_disarm=false;reject_config_once=true;}
        Saved check{};
        if(!recover(banks,check) || assess(banks,check,nvs_evidence())!=Integrity::clean ||
           !same_config(check.cfg,app.screen().config)) ExitProcess(78);
    }
    Network n=app.screen().network;
    auto utc=demo_time.update(n,ms);app.network(n);
    if(app.calendar_request()>=0) app.confirm_calendar(app.calendar_request(),true);
    if(!pins_recover || ms<369000) app.observe_outputs(!pins_fault?0:!pins_recover || ms<363000?0x43:ms<366000?2:0,ms);
    if(pins_fault && app.screen().hold.write==PauseWrite::pending) {
        if(save_stop_marker) sim_write_marker(pin_write_fail);
        else app.confirm_hold(Pause::pins,!pin_write_fail);
    }
    app.tick(ms,record_window,nullptr,demo_time.schedule_minute(utc),utc<0?0:unsigned(utc%60000));
    trace_decision();
    for(int i;(i=app.poller().due(ms))>=0;) {
        auto &s=app.screen().config.sensors[i];
        if(intermittent) {bus.offline=i==0 && (ms/3000)%11<2;bus.corrupt=i==0 && (ms/3000)%11==6;}
        if(alarm_archive && s.protocol==Protocol::ph) {
            bus.warning=ms==3000?516:ms==12000?65535:ms==15000?42:ms==33000?128:0;
            bus.offline=ms>=18000 && ms<30000;
            bus.mode=ms==33000?1:0;
        }
        if(warn_check && s.protocol==Protocol::ph) {
            bus.warning=ms<363000?0x204:0;
            bus.offline=ms>=363000 && ms<366000;
        }
        auto sample=bus.read(s,app.screen().config.baud,ms);
        if(alarm_archive) {bus.offline=false;bus.mode=0;bus.warning=0;}
        if(warn_check) bus.offline=false;
        if(intermittent) bus.offline=bus.corrupt=false;
        if(trip_check && s.protocol==Protocol::ph) sample.values[0]=decimal_check?(ms<354000?7.f:ms<360000?7.5f:7.5000005f):mean_check?(ms<357000?7.f:ms<360000?8.f:9.f):ms<360000?7.f:8.375f;
        if(after_plan_boot && trip_check && s.protocol==Protocol::ph) {
            // Address 11 crosses first. 9 only crosses after 11 recovers.
            sample.values[0]=(s.address==11 ?
                (ms>=9000 && ms<12000) || (ms>=18000 && ms<21000) || (ms>=75000 && ms<78000) :
                (ms>=15000 && ms<21000) || (ms>=90000 && ms<93000) || (ms>=150000 && ms<153000))?8.375f:7.f;
        }
        if(limits) for(int j=0;j<width;j++) sample.values[j]=i==2?-99999.875f:(j==1?-.000012345f:-99999.12f);
        app.accept(i,sample,record_window,nullptr,&bus.last);
        trace_decision();
    }
    if(!render) return;
    check_demo(ms);

    for(int i=0;i<12 && discovery.busy;i++) {
        auto &req=discovery.request;
        if(req.mode==ProbeMode::parameter) {
            if(discovery.reserve(app.poller(),ms)) discovery.complete(read_parameter(req,TestBus::run,&bus),ms);
            break;
        }
        if(req.addressing()) {
            if(!discovery.reserve(app.poller(),ms)) break;
            discovery.finish(change_address(req,TestBus::assign,&bus,{discovery.result.ms,ms}));
            if(!bus.hold_duplicate) bus.ghost=false;
            continue;
        }
        if(req.mode==ProbeMode::read && delay_trial) break;
        if(!discovery.reserve(app.poller(),ms)) break;
        if(req.mode==ProbeMode::read && req.sensor.address==11 && (proof_only_11 || move_11)) {
            // The test meter either stays connected or disappears just after a valid reply.
            TestBus moved=bus;moved.addresses[1]=11;moved.baudrate=req.baud;
            discovery.record(moved.read(req.sensor,req.baud,ms));
            if(move_11) bus=moved;
        } else discovery.record(bus.read(req.sensor,req.baud,ms));
    }
    app.probe(discovery);
    if(deliver && !lag_read) {
        deliver=false;
        if(break_read) {break_read=false;Journal::discontinuity();}
        view_trend(demo_trend);
    }
    demo_setup.process(".",app.screen().medium==Media::writable);
    if(!hold_catalog && catalog_refresh) catalog_refresh->process(swap_catalog?"SWAP.BIN":"HC7MAP.BIN",readable(app.screen().medium),open_asset);
    if(test_boot && test_boot->refresh(test_recovered)) {
        test_recovered.state=AuditState::ready;
        app.past(test_recovered);
    }
    import_logo();
    if(pins_recover) {
        projected=app.panel_screen(app.screen().network);projected.as_of(ms);view_refresh(projected);
    } else view_refresh(app.panel_screen(app.screen().network));
}
struct Extent {lv_area_t r;bool button;const char *text;};
static bool extent(lv_obj_t *o,Extent &b){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)) return false;
    b.button=lv_obj_has_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_get_coords(o,&b.r);
    auto w=lv_obj_get_width(o),h=lv_obj_get_height(o);
    if(w>=1024 && h>=600) return false; // intentional blocking layer
    b.text=nullptr;
    if(lv_obj_has_class(o,&lv_label_class)) {
        // Text keys, including disabled keys, occupy the whole painted
        // rectangle. Check their inset text separately in labels().
        if(lv_obj_get_style_bg_opa(o,LV_PART_MAIN)==LV_OPA_COVER) return true;
        b.text=lv_label_get_text(o);
        if(!*b.text) return false;
        lv_point_t size{};
        lv_text_get_size(&size,b.text,lv_obj_get_style_text_font(o,LV_PART_MAIN),lv_obj_get_style_text_letter_space(o,LV_PART_MAIN),
                         lv_obj_get_style_text_line_space(o,LV_PART_MAIN),LV_COORD_MAX,LV_TEXT_FLAG_NONE);
        auto a=lv_obj_get_style_text_align(o,LV_PART_MAIN);
        b.r.x1+=a==LV_TEXT_ALIGN_RIGHT?w-size.x:a==LV_TEXT_ALIGN_CENTER?(w-size.x)/2:0;
        b.r.x2=b.r.x1+size.x-1;
        b.r.y1+=3;b.r.y2-=3; // discard leading above and below glyphs
    }
    return b.text || b.button || (lv_obj_get_child_count(o)>0 && w>=20 && h>=20);
}
static void audit_layout(lv_obj_t *o,FILE *out){
    auto n=lv_obj_get_child_count(o);
    if(n<2) return;
    Extent rects[180];unsigned used=0;
    for(uint32_t i=0;i<n;i++){
        Extent a{};
        if(!extent(lv_obj_get_child(o,i),a)) continue;
        for(unsigned j=0;j<used;j++){
            auto b=rects[j];
            int w=LV_MIN(a.r.x2,b.r.x2)-LV_MAX(a.r.x1,b.r.x1)+1;
            int h=LV_MIN(a.r.y2,b.r.y2)-LV_MAX(a.r.y1,b.r.y1)+1;
            if(w>0 && h>0) fprintf(out,"OVERLAP %dx%d %d,%d %s / %d,%d %s\n",w,h,
                int(a.r.x1),int(a.r.y1),a.text?a.text:a.button?"key":"panel",
                int(b.r.x1),int(b.r.y1),b.text?b.text:b.button?"key":"panel");
        }
        if(used==180) ExitProcess(51);
        rects[used++]=a;
    }
}
static void labels(lv_obj_t *o,FILE *out){
    audit_layout(o,out);
    if(lv_obj_has_class(o,&lv_label_class)) {
        const char *value=lv_label_get_text(o);
        fprintf(out,"%s\n",value);
        auto font=lv_obj_get_style_text_font(o,LV_PART_MAIN);
        for(uint32_t i=0;value[i];) {
            auto letter=lv_text_encoded_next(value,&i);
            if(letter=='\n' || letter=='\r') continue;
            lv_font_glyph_dsc_t glyph{};
            if(!lv_font_get_glyph_dsc(font,&glyph,letter,0) || glyph.is_placeholder)
                fprintf(out,"MISSING U+%04X %s\n",unsigned(letter),value);
            lv_font_glyph_release_draw_data(&glyph);
        }
        lv_point_t size{};
        lv_text_get_size(&size,value,lv_obj_get_style_text_font(o,LV_PART_MAIN),lv_obj_get_style_text_letter_space(o,LV_PART_MAIN),
                         lv_obj_get_style_text_line_space(o,LV_PART_MAIN),LV_COORD_MAX,LV_TEXT_FLAG_NONE);
        lv_area_t pos,container;
        lv_obj_get_content_coords(o,&pos);
        lv_obj_get_coords(lv_obj_get_parent(o),&container);
        int w=lv_area_get_width(&pos),h=lv_area_get_height(&pos);
        int left=pos.x1;
        auto align=lv_obj_get_style_text_align(o,LV_PART_MAIN);
        if(align==LV_TEXT_ALIGN_RIGHT) left+=w-size.x;
        if(align==LV_TEXT_ALIGN_CENTER) left+=(w-size.x)/2;
        if(size.x>w || size.y>h ||
           left<container.x1 || left+size.x>container.x2+1 || pos.y1<container.y1 ||
           pos.y1+size.y>container.y2+1 || left<0 || left+size.x>1024 || pos.y1<0 || pos.y1+size.y>600)
            fprintf(out,"CLIP %d,%d need=%dx%d box=%dx%d %s\n",int(left),int(pos.y1),int(size.x),int(size.y),
                    w,h,value);
    }
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++) labels(lv_obj_get_child(o,i),out);
}
static void shot(const char *name){
    char path[128];snprintf(path,sizeof(path),"%s.raw",name);
    lv_refr_now(nullptr);
#ifdef HC_LCD_PROFILE
    frame_probe.finish(name);
#endif
    char info[128];snprintf(info,sizeof(info),"%s.txt",name);
    FILE *out=fopen(info,"wb");
    if(!out) ExitProcess(5);
    if(pressure && dense_count && !strcmp(name,"dense")) {
        LARGE_INTEGER start,end,freq;
        QueryPerformanceFrequency(&freq);
        fprintf(out,"points=%d\n",dense_count);
        for(int cycle=0;cycle<7;cycle++){
            lv_obj_invalidate(lv_screen_active());
            QueryPerformanceCounter(&start);
            lv_refr_now(nullptr);
            QueryPerformanceCounter(&end);
            fprintf(out,"frame_us=%lld\n",1000000LL*(end.QuadPart-start.QuadPart)/freq.QuadPart);
        }
    }
    labels(lv_screen_active(),out);labels(lv_layer_top(),out);
    const auto &cfg=app.screen().config;
    fprintf(out,"queries=%u\n",history_requests);
    if(history_requests && demo_trend.ok && demo_trend.size>0) {
        auto &q=demo_trend.query;
        fprintf(out,"history_ms=%lld,%lld,%lld,%d\n",(long long)q.range.from_ms,
            (long long)q.range.until_ms,(long long)q.step,demo_trend.size);
    }
    if(defer_history) fprintf(out,"cancel=%u\n",cancellations);
    fprintf(out,"baud=%u\n",unsigned(cfg.baud));
    unsigned armed=0;
    for(int i=0;i<plans;i++) if(cfg.rules[i].enabled) armed|=1u<<i;
    fprintf(out,"armed_mask=%u\n",armed);
    fprintf(out,"interrupted=%u\nrun_at_save=%u\ninput2=%u\n",unsigned(app.screen().interrupted),
            unsigned(app.screen().running_at_save),unsigned(cfg.tank[1]));
    if(inspect_recovery) {
        unsigned active=0;
        for(int i=0;i<plans;i++) if(app.screen().decision.state[i]==Decision::running) active|=1u<<i;
        fprintf(out,"control_check=%u,%u,%u\n",active,unsigned(app.screen().config.bindings[5].load),
                unsigned(app.screen().config.commands[7].target));
    }
    if(save_stop_marker) {
        const auto &d=app.screen();
        fprintf(out,"pulse_count=%u\n",pulse_count);
        if(check_pair) {
            fprintf(out,"pair_mismatch=%u",asymmetric);
            for(int k=0;k<channels;k++) fprintf(out," %u/%u",unsigned(app.screen().decision.duty[k]),rises[k]);
            fprintf(out,"\n");
        }
        fprintf(out,"review_id=%u final_writes=%u\n",unsigned(d.review_object),final_writes);
        fprintf(out,"marker=%u,%u,%u,%u,%u,%u\n",unsigned(d.hold.reason),unsigned(d.hold.requested),
                unsigned(d.hold.write),unsigned(d.decision.stopped),stop_writes,unsigned(stop_image.present));
    }
    if(inspect_recovery) {
        fprintf(out,"effect_check=%u,%lld,%lld,%lld\n",unsigned(app.screen().decision.duty[0]),
                (long long)app.screen().decision.started_ms[0],(long long)app.screen().samples[1].ms,
                (long long)app.poller().slot(1).due_ms);
        Saved image{};
        if(!recover(banks,image)) ExitProcess(79);
        unsigned saved_mask=0;
        for(int i=0;i<plans;i++) if(image.cfg.rules[i].enabled) saved_mask|=1u<<i;
        fprintf(out,"saved_mask=%u\n",saved_mask);
        static App reader{};
        reader.start(banks,true,true,0,nvs_evidence());
        unsigned reboot_mask=0;
        for(int i=0;i<plans;i++) if(reader.screen().config.rules[i].enabled) reboot_mask|=1u<<i;
        fprintf(out,"reboot_mask=%u review=%d\n",reboot_mask,int(reader.screen().config_fault));
        if(bus.extra_ph) {
            const auto &cfg=reader.screen().config;
            for(int i=0;i<plans;i++) {
                const auto &r=cfg.rules[i];
                for(int j=0;j<r.count;j++) {
                    const auto &v=r.when[j];
                    fprintf(out,"reboot_condition=%d,%d,%d,%u,%u,%u,%u,%g,%g,%u\n",
                        i+1,j+1,source(cfg,v),v.address,unsigned(v.protocol),v.metric,v.comparison,v.trip,v.recover,r.mask);
                }
            }
            for(int i=0;i<slots;i++) if(cfg.sensors[i].protocol==Protocol::ph)
                fprintf(out,"ph_sample=%u,%u,%lld\n",cfg.sensors[i].address,unsigned(app.screen().samples[i].status),(long long)app.screen().samples[i].ms);
        }
        fprintf(out,"reboot_baud=%u\n",unsigned(reader.screen().config.baud));
        for(auto &s:reader.screen().config.sensors) if(lookup(s.protocol))
            fprintf(out,"reboot_meter=%u,%u,%u\n",s.address,s.period_s,s.persist_s);
    }
    const auto &timing=app.screen().timing;
    fprintf(out,"archive_timing=%d,%d,%d\n",int(timing.wall),int(timing.active),int(timing.state));
    fprintf(out,"assigned=%u,reads=%u\n",bus.writes,bus.after_write_reads);
    fprintf(out,"probe_version=%u\n",discovery.version);
    for(auto &s:cfg.sensors) if(lookup(s.protocol))
        fprintf(out,"instrument=%u,%u,%u,%u,%u\n",unsigned(s.protocol),s.address,s.period_s,s.persist_s,s.selected);
    fclose(out);
    if(fail_after_store || fail_after_stage) {
        snprintf(info,sizeof info,"%s.points.json",name);
        FILE *points=fopen(info,"wb");char line[430];
        if(!points || fputs("[",points)<0 ||
           !live_points_json(cfg,app.screen().samples,app.screen().now,line,[&](const char *s){return fputs(s,points)>=0;}) ||
           fputs("]",points)<0 || fclose(points)) ExitProcess(95);
    }
    if(fail_after_store || fail_after_stage || pins_fault || app.screen().hold.reason==Pause::pins || warn_check || cfg.bindings[0].name[0] || cfg.rules[0].name[0] || cfg.commands[0].patterned() || cfg.rules[0].count==2 || cfg.rules[0].sequence || cfg.tank[0]!=LowLevel::unused || cfg.tank[1]!=LowLevel::unused) {
        snprintf(info,sizeof(info),"%s.json",name);
        auto snap=Inspection::capture(app.screen(),app.screen().health);
        FILE *json=fopen(info,"wb");
        if(!json || !inspection_json(cfg,snap,[&](const char *s){return fputs(s,json)>=0;}) || fclose(json)) ExitProcess(69);
    }
    FILE *f=fopen(path,"wb");
    if(!f || fwrite(visible,sizeof(Plane),1,f)!=1) ExitProcess(4);
    fclose(f);
}
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR cmd,int) {
    SetProcessDPIAware();
    bool test=strstr(cmd,"--test")!=nullptr;
    unconfirmed_after_add=test && strstr(cmd,"--stage-swap");
    lost_after_add=test && strstr(cmd,"--lost-swap");
    bus.extra_ph=test && strstr(cmd,"--dual-ph");
    proof_only_11=test && strstr(cmd,"--proof-11");
    move_11=test && strstr(cmd,"--move11");
    delay_trial=test && strstr(cmd,"--delay-trial");
    defer_history=test && strstr(cmd,"--slow-read");
    break_read=test && strstr(cmd,"--break-read");
    lag_read=test && strstr(cmd,"--lag-read");
    pressure=test && strstr(cmd,"--pressure");
    limits=test && strstr(cmd,"--limits");
    trip_check=test && strstr(cmd,"--proof-live");
    decimal_check=trip_check && strstr(cmd,"--decimal-live");
    mean_check=trip_check && strstr(cmd,"--mean-live");
    faults=test && strstr(cmd,"--faults");
    static bool fail_hold;
    fail_hold=test && strstr(cmd,"--reboot");
    bool blank=strstr(cmd,"--empty")!=nullptr;
    if(test && strstr(cmd,"--assign-delayed")) bus.preflight_ms=7201;
    bus.hold_duplicate=test && strstr(cmd,"--assign-both");
    bus.ghost=bus.hold_duplicate || (test && strstr(cmd,"--assign-ghost"));
    bus.no_echo=test && strstr(cmd,"--assign-noecho");
    bus.silence_after=test && strstr(cmd,"--assign-silent");
    const bool lesson=!blank && strstr(cmd,"--two-pumps");
    // Only the scripted driver advances this clock. File writes, antivirus
    // and CI load must not change the time between two synthetic taps.
    static uint32_t replay_ticks=1000;
    locate_captions();
    lv_init();
    if(test) lv_tick_set_cb([](){return replay_ticks;});
    else lv_tick_set_cb([](){return uint32_t(GetTickCount());});
    init_planes();
    auto display=lv_display_create(1024,600);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,writing,nullptr,sizeof(Plane),LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_tile_cnt(display,1);
    lv_display_set_flush_cb(display,flush);
    pointer=lv_indev_create();lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(pointer,read_pointer);
    if(!test || strstr(cmd,"--test-asset-dir")) {
        auto n=GetCurrentDirectoryW(MAX_PATH,asset_dir);
        if(!n || n>=MAX_PATH) return 12;
        if(test) {
            if(n+3>=MAX_PATH) return 12;
            wcscat(asset_dir,L"\\库");
        }
    }
    static Catalog library;
    library.read(open_asset(test && strstr(cmd,"--test-catalog-new")?"START.BIN":"HC7MAP.BIN"));
    catalog=&library;
    static CatalogRefresh demo_catalog;
    demo_catalog.active=&library;
    catalog_refresh=&demo_catalog;
    if(!blank){
        Config cfg=defaults();
        cfg.sensors[0]={Protocol::ec,10,31,0,3,10};
        cfg.sensors[1]={Protocol::ph,9,7,0,3,10};
        cfg.sensors[2]={Protocol::corrosion,8,3,0,3,10};
        if(test && strstr(cmd,"--capacity")) cfg.sensors[3]={Protocol::ec,7,31,0,3,10};
        if(limits) {
            for(int i=3;i<slots;i++) cfg.sensors[i]={Protocol::ec,uint8_t(250-i),31,0,3,10};
            for(auto &s:cfg.sensors) s.period_s=6;
            cfg.sensors[slots-1].period_s=3600;
            cfg.sensors[slots-1].persist_s=36000;
        }
        if((test && strstr(cmd,"--outputs")) || (!blank && strstr(cmd,"--commission"))) {
            cfg.bindings[3]={Load::other,Contact::nc,Guard::d1_open};
            cfg.bindings[5]={Load::motor,Contact::pwm,Guard::d2_closed};
            cfg.commands[0]={4,100,3600};
            cfg.commands[4]={6,100,3600};
            cfg.commands[5]={6,45,1};
            cfg.bindings[1]={Load::valve,Contact::no,Guard::none};
            cfg.commands[7]={2,100,5};
        }
        if(lesson) {
            for(int i=0;i<2;i++) {
                cfg.bindings[i]={Load::pump,Contact::no,Guard::d1_open};
                cfg.commands[i]={uint8_t(i+1),100,uint16_t(i+1)};
            }
            auto &r=cfg.rules[0];
            r.trigger=Trigger::all;r.count=1;r.mask=3;r.cooldown_s=10;
            r.when[0]={9,Protocol::ph,0,0,8,7.2f};
            r.sequence=2;r.pause_s=3;r.hourly=2;
        }
        if(test && strstr(cmd,"--wave")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
            cfg.commands[0]={1,100,11,2,3};
            auto &p=cfg.rules[0];p.mask=1;p.trigger=Trigger::interval;p.interval_s=1;
        }
        if(test && strstr(cmd,"--in-cycle")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
            cfg.bindings[1]={Load::valve,Contact::no,Guard::none};
            cfg.commands[0]={1,100,11,2,3};
            cfg.commands[1]={2,100,4};
            auto &p=cfg.rules[0];p.enabled=1;p.mask=3;p.trigger=Trigger::interval;p.interval_s=7;
            if(strstr(cmd,"--resume-wait")) {p.interval_s=10;p.cooldown_s=360;}
            if(!strstr(cmd,"--parallel")) {p.sequence=1;p.pause_s=3;}
        }
        if(test && strstr(cmd,"--combo")) {
            for(int i=0;i<channels;i++) {
                cfg.bindings[i]={Load::pump,i<4?Contact::no:Contact::pwm,i==5?Guard::none:Guard::d1_open};
                cfg.commands[i]={uint8_t(i+1),uint8_t(i<4?100:55),uint16_t(i==5?3600:i+1)};
            }
            if(strstr(cmd,"--tagged")) {
                strcpy(cfg.bindings[0].name,"一号缓蚀剂泵");
                strcpy(cfg.bindings[1].name,"二号杀菌剂泵");
                strcpy(cfg.bindings[4].name,"循环水补水泵");
                strcpy(cfg.bindings[5].name,"WWWWWW");
                cfg.commands[0]={1,100,43200,1799,1801};
            }
            if(strstr(cmd,"--normally-closed")) cfg.bindings[2].contact=Contact::nc;
            auto &r=cfg.rules[0];r.trigger=Trigger::any;r.count=3;r.mask=63;r.cooldown_s=65535;
            if(strstr(cmd,"--two-guards")) {
                cfg.bindings[2].guard=Guard::d2_closed;
                r.enabled=1;r.cooldown_s=0;
            }
            r.when[0]={9,Protocol::ph,0,0,8,7.2f};
            r.when[1]={10,Protocol::ec,0,1,0.15f,0.25f};
            r.when[2]={8,Protocol::corrosion,0,0,0.021f,0.016f};
        }
        if(test && strstr(cmd,"--extra-actions")) {
            cfg.commands[6]={4,100,30};cfg.commands[7]={2,100,60};
            cfg.rules[0].mask=7;cfg.rules[0].sequence=1;
        }
        if(test && strstr(cmd,"--repeat-max")) {
            auto &r=cfg.rules[0];
            r.mask=1;r.sequence=1023;r.visits=0x111111;r.pause_s=3600;r.gaps[0]=3600;
            cfg.commands[0]={1,100,43200,1799,1801};
            strcpy(cfg.bindings[0].name,"循环水加药泵");
            if(strstr(cmd,"--different")) {
                cfg.commands[7]=cfg.commands[0];cfg.commands[7].seconds=43199;
                r.mask=129;r.visits=strstr(cmd,"--reverse-steps")?0x181818:0x818181;
            }
        }
        if(test && strstr(cmd,"--same-length")) {
            auto &r=cfg.rules[0];
            cfg.commands[7].seconds=2;
            r.mask=134;r.sequence=1023;r.visits=strstr(cmd,"--backwards")?0x238:0x832;
        }
        if(test && strstr(cmd,"--name-stress")) {
            auto &r=cfg.rules[0];strcpy(r.name,"一号夜间补水");
            r.reduction.code=9;r.hours={910,610,109};r.sustain_s=90;
            for(int i=1;i<plans;++i) {
                auto &other=cfg.rules[i];other.trigger=Trigger::daily;
                other.minute=480+i;other.mask=1;other.weekdays=109;
                if(i==5) strcpy(other.name,"WWWWWW");
                else snprintf(other.name,sizeof other.name,"补水计划%d",i+1);
            }
        }
        if(test && strstr(cmd,"--brief-shift")) {
            auto &r=cfg.rules[0];
            cfg.sensors[1].period_s=10;
            cfg.commands[5].seconds=4;
            r.trigger=Trigger::all;r.hours={480,1,127};r.reduction.code=3;
        }
        if(test && strstr(cmd,"--linked")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
            for(int i=0;i<actions;i++) cfg.commands[i]={1,100,uint16_t(i==7?3600:i+1)};
            for(int i=0;i<plans;i++) {
                auto &r=cfg.rules[i];r.trigger=Trigger::daily;r.mask=i==4?128:1;
                r.enabled=i!=5 && i!=4;r.minute=60*i;
            }
            if(strstr(cmd,"--mixed-ports")) {
                cfg.bindings[1]={Load::valve,Contact::no,Guard::d2_open};
                cfg.commands[7].target=2;cfg.rules[4].enabled=1;
                cfg.rules[5]={};cfg.commands[6]={};
            }
        }
        if(test && strstr(cmd,"--two-tanks")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
            cfg.bindings[5]={Load::pump,Contact::pwm,Guard::d2_closed};
        }
        if(test && strstr(cmd,"--week-list")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
            cfg.commands[0]={1,100,2};
            for(int i=0;i<plans;i++) {
                auto &r=cfg.rules[i];r.trigger=Trigger::daily;r.mask=1;r.minute=(17+i)*60+15;
                r.enabled=i%2;r.weekdays=i==5?126:uint8_t(1<<i);
            }
        }
        if(test && strstr(cmd,"--zone")) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
            cfg.commands[0]={1,100,2};
            auto &r=cfg.rules[0];r.trigger=Trigger::daily;r.mask=1;r.minute=17*60+15;
            if(strstr(cmd,"--past-date")) {r.once_day=20443;r.enabled=1;}
            if(strstr(cmd,"--dated-lock")) r.cooldown_s=65535;
            if(strstr(cmd,"--due-now")) {r.once_day=20444;r.minute=6;r.enabled=1;}
            if(strstr(cmd,"--due-next")) {r.once_day=20444;r.minute=7;r.enabled=1;}
        }
        if(test && strstr(cmd,"--band")) {
            cfg.bindings[0]={Load::lamp,Contact::no,Guard::none};
            cfg.commands[0]={1,100,1};
            auto &r=cfg.rules[0];r.trigger=Trigger::all;r.count=2;r.mask=1;
            r.when[0]={9,Protocol::ph,0,0,8,7.5f};
            r.when[1]={9,Protocol::ph,0,1,6.5f,7};
            if(strstr(cmd,"--legacy-mean")) r.reduction.code=1;
            if(strstr(cmd,"--near-restore")) {r.when[0].trip=7.4701f;r.when[0].recover=7.2f;}
            if(strstr(cmd,"--reversed")) { auto low=r.when[1];r.when[1]=r.when[0];r.when[0]=low;r.trigger=Trigger::any; }
            if(strstr(cmd,"--bad-reset")) {r.trigger=Trigger::any;r.when[1].recover=7.75f;}
        }
        if(fail_hold || trip_check) {
            cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
            cfg.commands[0]={1,100,2};
            auto &r=cfg.rules[0];
            r.trigger=Trigger::all;r.count=1;r.mask=r.enabled=1;r.cooldown_s=trip_check?0:600;
            if(mean_check) r.reduction.code=1;
            r.when[0]={9,Protocol::ph,0,0,8,7.5f};
            if(decimal_check) {r.reduction.code=10;r.when[0]={9,Protocol::ph,0,2,7.5f,7.1f};}
        }
        if(test && strstr(cmd,"--bus-many")) {
            for(int i=0;i<plans;i++) {
                auto &r=cfg.rules[i];
                r=cfg.rules[0];r.enabled=1;
                snprintf(r.name,sizeof r.name,"计量泵组%02d",i+1);
            }
        }
        if(test && strstr(cmd,"--saved-route")) {
            for(int j=0;j<6;j++) {
                cfg.bindings[j]={j<4?Load::valve:Load::motor,j<4?Contact::no:Contact::pwm,
                    j==0?Guard::d1_closed:j==5?Guard::d2_open:Guard::none};
                cfg.commands[j]={uint8_t(j+1),uint8_t(j<4?100:j*15),uint16_t(j+2)};
            }
            strcpy(cfg.bindings[5].name,"二号循环水泵");
            cfg.commands[0]={1,100,8,2,1};
            cfg.commands[6]={4,100,43200,1800,1800};
            cfg.commands[7]={4,100,60};
            for(int j=0;j<plans;j++) {
                auto &r=cfg.rules[j];
                r.trigger=Trigger::interval;r.interval_s=120;r.mask=63;
                if(j==0) {
                    strcpy(r.name,"循环补水");
                    r.mask=3;r.visits=0x121;r.sequence=Order::explicit_steps;
                    r.lead_s=2;r.tail_s=3;r.pause_s=1;
                }
                if(j==2) {r.mask=32;r.lead_s=4;r.tail_s=2;}
                if(j==3) {r.sequence=720;r.pause_s=3600;r.tail_s=3600;}
                if(j==4) r.mask=64;
                if(j==5) {r.mask=128;r.enabled=strstr(cmd,"--in-use")!=nullptr;}
            }
        }
        if(test && strstr(cmd,"--period-check")) {
            reject_after_disarm=strstr(cmd,"--reject-period")!=nullptr;
            inspect_recovery=true;
            if(strstr(cmd,"--idle-unused")) for(auto &plan:cfg.rules) plan={};
            if(strstr(cmd,"--busy-unused")) {
                cfg.bindings[5]={Load::pump,Contact::pwm,Guard::none};
                cfg.commands[7]={1,100,2};
            }
            if(strstr(cmd,"--period-daily")) {
                auto &daily=cfg.rules[4];
                daily.trigger=Trigger::daily;daily.minute=90;daily.mask=1;daily.enabled=1;
            }
            if(strstr(cmd,"--last-minute")) cfg.rules[0].hours={1437,4,127};
            if(strstr(cmd,"--last-seconds")) cfg.rules[0].hours={0,3,127};
            if(strstr(cmd,"--bounded-restore")) {
                cfg.rules[0].hourly=1;
                if(strstr(cmd,"--shift-restore")) cfg.rules[0].hours={1380,120,31};
            }
            if(strstr(cmd,"--period-long")) {
                for(int i=0;i<3;i++) {
                    auto &s=cfg.sensors[i];
                    for(auto &c:cfg.rules[0].when) if(c.address==s.address) c.address=247-i;
                    s.address=247-i;s.period_s=3600-i;s.persist_s=36000;
                }
            }
            if(strstr(cmd,"--period-linked")) {
                cfg.tank[1]=LowLevel::open;
                cfg.bindings[0].guard=Guard::d2_open;
                cfg.bindings[1]={Load::pump,Contact::no,Guard::none};
                cfg.commands[1]={2,100,2};
                cfg.rules[0].mask=3;
            }
            if(strstr(cmd,"--period-mixed")) {
                auto &other=cfg.rules[plans-1];
                other=cfg.rules[0];other.when[0]={10,Protocol::ec,0,0,8,7};
                strcpy(other.name,"循环泵");
            }
        }
        reject_config_once=test && strstr(cmd,"--reject-first-config");
        if(test && strstr(cmd,"--ec-temp")) cfg.sensors[0].selected=4;
        fail_after_stage=test && strstr(cmd,"--bus-uncertain");
        fail_after_store=test && strstr(cmd,"--lost-config-ack");
        if(fail_after_store || fail_after_stage || proof_only_11 || move_11) inspect_recovery=true;
        if(validate(cfg)!=Error::ok) return 25;
        ChannelGuard guard{};
        if(test && strstr(cmd,"--retained")) guard.seconds[1]=10;
        staging=banks[0]=pack(cfg,1,&guard);
        if(test && strstr(cmd,"--period-check") && strstr(cmd,"--period-linked")) {
            strcpy(cfg.input_name[1],"回水");
            staging=banks[1]=pack(cfg,2,&guard,33);
        }
        if(test && strstr(cmd,"--disputed-stage")) {
            banks[1]=pack(cfg,2);
            guard.seconds[1]=13;
            staging=pack(cfg,3,&guard);
        }
    }
    installations=&demo_setup;
    emblems=&demo_logo;
    if(test && strstr(cmd,"--recovered")) {
        inspect_recovery=true;
        banks[1]=banks[0];banks[1].bytes[37]^=1;
    }
    if(test && strstr(cmd,"--resume-plan-image")) {
        after_plan_boot=true;
        // Fresh process reads just the three records produced by the prior run.
        // Same Windows binary and isolated test directory. No test state is copied.
        FILE *image=fopen("plan-fixture.bin","rb");
        if(!image || fread(banks,sizeof banks,1,image)!=1 || fread(&staging,sizeof staging,1,image)!=1 ||
           fgetc(image)!=EOF || fclose(image)) return 103;
    }
    app.start(banks,false,true,0,nvs_evidence());
    save_stop_marker=test && strstr(cmd,"--save-stop-marker");
    check_pair=test && strstr(cmd,"--trace-dual");
    defer_gate_fault=test && strstr(cmd,"--gate-after-setup");
    bad_unlock=test && strstr(cmd,"--fail-stop-unlock");
    cut_after_record=test && strstr(cmd,"--lose-final-read");
    fail_ack=test && strstr(cmd,"--fail-ack");
    fail_one_ack=test && strstr(cmd,"--fail-ack-once");
    reject_di_once=test && strstr(cmd,"--reject-di-once");
    gate_failure=test && strstr(cmd,"--fail-gate-arm");
    skip_primary=test && strstr(cmd,"--skip-primary-stop");
    skip_stop=test && strstr(cmd,"--no-stop-write");
    lose_primary=test && strstr(cmd,"--lose-primary-stop");
    if(test && strstr(cmd,"--resume-stop-marker")) {
        FILE *image=fopen("stop-fixture.bin","rb");
        if(!image || fread(&stop_image.fields,sizeof stop_image.fields,1,image)!=1 ||
           fread(&stop_image.present,1,1,image)!=1 || stop_image.present>15) return 105;
        const int more=fgetc(image);
        if(more!=EOF) {
            if(more==0 || fgetc(image)!=EOF) return 105;
            stop_image.reserve=uint8_t(more);
        }
        if(ferror(image) || fclose(image)) return 105;
    }
    if(test && (strstr(cmd,"--resume-stop-marker") || strstr(cmd,"--resume-plan-image") || strstr(cmd,"--period-linked"))) {
        bool uncertain=false;
        auto lock=stop_image.get(2);
        if(strstr(cmd,"--lock-read-error")) lock={StopJ::Read::error,0};
        auto first=stop_image.get(0),grant=stop_image.get(1);
        if(strstr(cmd,"--primary-read-error")) first={StopJ::Read::error,0};
        if(strstr(cmd,"--boot-three-errors")) first=grant=lock={StopJ::Read::error,0};
        auto prior=StopJ::boot(first,grant,lock,sim_stop_write,uncertain,stop_image.get(3),app.stamp().subject,app.stamp().seal(),{},stop_image.get(4));
        app.restore_marker(prior,StopJ::incomplete(first,grant,lock));
        if(strstr(cmd,"--new-pin-on-boot")) {
            app.latch_outputs(8);
            if(strstr(cmd,"--trip-error-main-lock")) trip_read_errors=5;
            if(strstr(cmd,"--trip-error-grant-lock")) trip_read_errors=6;
            if(strstr(cmd,"--trip-error-all")) trip_read_errors=7;
            sim_write_marker();
            trip_read_errors=0;
        }
        if(uncertain) app.unconfirmed_stop();
    }
    static bool rejected_timing=false;
    rejected_timing=test && strstr(cmd,"--reject-clock");
    if(test && strstr(cmd,"--wall-time")) app.timing().wall=true;
    if(test && strstr(cmd,"--clock-damaged")) app.timing().state=TimingState::damaged;
    if(test && strstr(cmd,"--name-stress")) app.set_zone(Zone{345},ZoneState::ok);
    if(test && strstr(cmd,"--bad-calendar")) app.restore_calendar(0,0,false);
    if(test && strstr(cmd,"--sealed-date")) {
        const auto mark=CalendarGuard::encode(20444*1440+7);
        app.restore_calendar(mark,mark,true);
    }
    app.level(0,1);app.level(1,0);
    if(test && strstr(cmd,"--saved-stop-manual")) {
        app.set_hold(Pause::manual);
        sim_write_marker();
    }
    pins_fault=test && strstr(cmd,"--pin-fault");
    pin_write_fail=test && strstr(cmd,"--pin-save-fail");
    if(pin_write_fail) fail_hold=false;
    pins_recover=test && strstr(cmd,"--pin-recover");
    if(test && strstr(cmd,"--saved-pin")) {
        uint32_t word=Hold::word(Pause::pins,strstr(cmd,"--saved-pin-old")?0:0x43);
        app.restore_hold(Hold::decode(word),Hold::pins_in(word));
    }
    if(!test) {
        wchar_t temp[MAX_PATH]{},dir[MAX_PATH]{};
        if(!GetTempPathW(MAX_PATH,temp)) return 8;
        if(swprintf(dir,MAX_PATH,L"%lsHC7B-%lu-%lu",temp,GetCurrentProcessId(),GetTickCount())<0 ||
           !CreateDirectoryW(dir,nullptr) || !SetCurrentDirectoryW(dir)) return 9;
    }
    if(!test) InstallationBox::desktop=asset_dir;
    pending_demo=test && strstr(cmd,"--pending-export");
    reject_stop_once=test && strstr(cmd,"--reject-stop-once");
    source_lost=test && strstr(cmd,"--lost-archive");
    changed_preview=test && strstr(cmd,"--changed-preview");
    space_query_error=test && strstr(cmd,"--space-query-error");
    cleanup_error=test && strstr(cmd,"--cleanup-error");
    reject_retry=test && strstr(cmd,"--reject-retry");
    hold_retry=test && strstr(cmd,"--hold-retry");
    folder_failure=test && strstr(cmd,"--folder-failure");
    unclear_publish=test && strstr(cmd,"--publish-unknown")?(strstr(cmd,"--twice-unknown")?2:1):0;
    failed_close=test && strstr(cmd,"--failed-close");
    split_export=test && strstr(cmd,"--split-csv");
    alarm_archive=test && strstr(cmd,"--alarm-archive");
    warn_check=test && strstr(cmd,"--warn-check");
    intermittent=test && strstr(cmd,"--unstable-bus");
    if(test && strstr(cmd,"--baud4800")) bus.baudrate=4800;
    bus.extended=limits;bus.offline=faults;bus.corrupt=test && strstr(cmd,"--bad-crc");
    if(test && strstr(cmd,"--orp")) {bus.mode=1;bus.warning=0x204;}
    if(test && strstr(cmd,"--unknown-mode")) bus.mode=0x101;
    bool no_sd=faults || (test && strstr(cmd,"--no-sd"));
    record_demo=!no_sd;
    const bool full=test && strstr(cmd,"--full-card");
    app.storage(no_sd?Media::missing:full?Media::full:Media::writable);
    app.health({1,13,43,18,2380000000ULL,31900000000ULL});
    if(test && strstr(cmd,"--low-space")) app.health({1,25,19,8,31885000000ULL,31900000000ULL});
    if(full) app.health({1,25,19,8,31900000000ULL,31900000000ULL});
    if(faults) app.health({1,-1,99,100,0,0,PowerReset::brownout});
    if(test && strstr(cmd,"--suspended")) {
        Network n=app.screen().network;
        n.link=Link::suspended;
        strcpy(n.saved_ssid,"lab");n.profile=WifiState::remembered;
        app.network(n);
    }
    NetworkRequest fake=nullptr;
    if(test && strstr(cmd,"--radio")) fake=[](const WifiRequest &req) {
        Network n=app.screen().network;
        if(req.op==Operation::retry_saved && n.saved_ssid[0]) {
            strcpy(n.ssid,n.saved_ssid);
        }
        if(req.op==Operation::join) {
            if(strcmp(req.ssid,"lab") || strcmp(req.pass,"12345678")) return false;
            strcpy(n.ssid,req.ssid);
        }
        if(req.op==Operation::join || req.op==Operation::retry_saved) {
            mock_radio.associate(n,mock_jobs,reinterpret_cast<const uint8_t*>(n.ssid),strlen(n.ssid));
            mock_radio.address(n,mock_jobs,"192.0.2.10",0);
        }
        if(req.op==Operation::share) {
            if(!mock_radio.may_share(n,req))return false;
            mock_radio.revoke(n,mock_jobs);
            n.sharing=true;
            static unsigned serial=0;
            snprintf(n.token,sizeof(n.token),"%032x",serial++);
        }
        if(req.op==Operation::revoke) mock_radio.revoke(n,mock_jobs);
        if(req.op==Operation::remember) {
            if(n.link!=Link::online || strcmp(n.ssid,req.ssid)) return false;
            strcpy(n.saved_ssid,n.ssid);n.profile=WifiState::remembered;
        }
        if(req.op==Operation::erase) {n.saved_ssid[0]=0;n.profile=WifiState::removed;}
        if(req.op==Operation::disconnect) {mock_radio.lose(n,mock_jobs,Link::idle);n.ssid[0]=0;}
        app.network(n);return true;
    };
    if(!test || !strstr(cmd,"--no-panel-clock")) demo_time.adjust(0,1766361600000LL,false);
    app.timestamp([](int64_t ms){return demo_time.decision_date(ms);});
    Lighting display_light;
    auto display_state=DesktopLight::load(InstallationBox::desktop,cmd,display_light);
    app.light(display_light,display_state);
    init_lighting([](unsigned level){
        auto layer=lv_layer_top();
        lv_obj_set_style_bg_color(layer,lv_color_black(),0);
        lv_obj_set_style_bg_opa(layer,lv_opa_t((100-level)*2),0);
        return true;
    },[](Lighting value){
        if(!DesktopLight::save(InstallationBox::desktop,value)) return false;
        app.light(value,LightSave::ok);return true;
    });
    view_start([](const Config &cfg,Submission kind){return app.submit_config(discovery,cfg,kind,app.screen().now);},[](HoldIntent intent){
        if(!app.request_hold(intent)) return;
        if(save_stop_marker) sim_write_marker(fail_hold);
        else app.confirm_marker(app.hold_target(),!fail_hold);
        fail_hold=false;
    },fake,export_demo,ask,[](const Probe &p){return app.begin_probe(discovery,p,app.screen().now);},
        [](int64_t utc){return demo_time.adjust(app.screen().now,utc,true);},[](const Identity &info){app.identify(info,IdentityState::ok);return true;},
        [](int i){if(i>=0 && i<2) app.level(i,app.screen().levels[i]==1?0:1);},[](TimeSource v){
            if(!v.valid()) return false;
            auto n=app.screen().network;
            if(!(v==n.time.source)) demo_time.remove_source(app.screen().now);
            n.time.source=v;n.time.save=TimeSave::ok;++n.time.revision;
            app.network(n);return true;
        },[](Zone z){if(!z.valid()) return false;app.set_zone(z,ZoneState::ok);return true;},
        [](int di,uint32_t version){
            if(reject_di_once) {reject_di_once=false;return false;}
            return app.confirm_tank(di,version);
        },[](bool start){return app.input_test(start);},
        [](bool want){
            app.timing().finish(want,!rejected_timing,ArchiveTiming::word(want));
            rejected_timing=false;return true;
        });
    const bool expired=test && strstr(cmd,"--expired");
    const int initial=test && strstr(cmd,"--cold")?6000:expired?86760000:!blank && (!test || strstr(cmd,"--long"))?21600000:360000;
    render=false;
    if(!blank) {
        if(_mkdir("HC7LOG")!=0 || !(seeding=fopen("HC7LOG/00000001.HC7","wb"))) return 10;
        for(int t=expired?86400000:0;t<initial;t+=3000) step(t);
        if(test && strstr(cmd,"--bad-archive")) {
            Entry unreadable{};
            if(fwrite(&unreadable,sizeof unreadable,1,seeding)!=1) return 11;
        }
        if(fclose(seeding)) return 11;
        seeding=nullptr;
    }
    app.audit_state(faults?AuditState::unavailable:AuditState::ready,0);
    if(test && strstr(cmd,"--past")) {
        AuditFile card;
        PastDecisions before{};
        if(strstr(cmd,"--past-missing")) {
            static Catalog seed;
            seed.read(open_asset(strstr(cmd,"--split-library") || strstr(cmd,"--wrong-library")?"SEED.BIN":"HC7MAP.BIN"));
            if(seed.size()!=2 || library.size()) return 68;
            catalog=&seed;
            static BootAudit snapshot;
            if(!strstr(cmd,"--no-snapshot")) test_boot=&snapshot;
        }
        if(!card.load(".",before)) return 65;
        for(int i=1;i<=8;i++) {
            LogItem event{int64_t(175000+i*1000),i%2?Decision::running:Decision::interlock,1,1,
                {int8_t(i%2?0:1),-1},false,Pause::active,Load::pump,i==1?0:1766361600000LL+i*1000,0,uint8_t(i%2?0:1)};
            if(i==7) event.proof={{{9,Protocol::ph,0,0,8,8.25f,84},
                {10,Protocol::ec,0,1,0.15f,0.3f,510},
                {8,Protocol::corrosion,0,0,0.021f,0.023f,1820}},Trigger::any,3,1,3};
            if(i==6) {
                event.mask=63;event.load=Load::unused;event.blockers=7;
                event.blocked_by=0x421421;event.levels[1]=0;
            }
            if(i==4 && !strstr(cmd,"--past-missing-all")) {
                event.mask=63;event.load=Load::unused;event.blockers=15;
                event.blocked_by=0x884421;event.levels[1]=0;
            }
            if(strstr(cmd,"--past-missing") && (i==7 || strstr(cmd,"--past-missing-all"))) {
                event.result=Decision::running;
                event.blockers=event.blocked_by=0;
                event.proof={{{1,Protocol(8),0,0,8,9,21}},Trigger::all,1,1,0};
                if(strstr(cmd,"--split-library"))
                    event.proof={{{1,Protocol(8),0,0,8,9,21},{2,Protocol(9),0,0,10,12,22}},Trigger::all,2,3,0};
            }
            if(!card.append(event)) return 66;
        }
        catalog=&library;
        if(!card.load(".",before,test_boot)) return 67;
        app.past(before);
    }
    if(full) {record_demo=false;app.stored(false);}
    if(test && strstr(cmd,"--early-loss")) {
        record_demo=false;
        app.archive_queued();app.archive_done(AppendResult::uncertain);
        app.archive_queued();app.archive_done(AppendResult::uncertain);
        for(int i=0;i<48;i++) app.archive_queued();
        app.storage(Media::write_error);
    }
    if(test && strstr(cmd,"--counter-max")) {
        record_demo=false;
        auto &test_view=const_cast<Display&>(app.screen());
        test_view.queued=512;test_view.lost=4294967295U;test_view.unconfirmed=2100000001U;
        test_view.records=4294967295U;test_view.missed=2194967294U;
        app.stored(true);app.stored(false);
    }
    strcpy(demo_boot.info.version,"0.1.0-dev");
    strcpy(demo_boot.info.slot,"—");
    if(test && strstr(cmd,"--update")) {
        lose_final_ack=strstr(cmd,"--final-unknown")!=nullptr;
        auto &f=demo_boot.info;
        strcpy(f.version,"0.1.1");strcpy(f.slot,"ota_0");strcpy(f.build,"sim-old");
        f.signed_update=f.known=true;
        faulty_package=strstr(cmd,"--reject")!=nullptr;
        update_listener(demo_install);
    }
    if(test && strstr(cmd,"--trial")) {
        strcpy(demo_boot.info.version,"0.1.2");
        strcpy(demo_boot.info.previous,"0.1.1");
        strcpy(demo_boot.info.build,"sim-next");
        strcpy(demo_boot.info.slot,"ota_1");
        if(!strstr(cmd,"--no-marker")) app.restore_hold(Pause::manual);
        else app.halt(true);
        simulate_transfer(strstr(cmd,"--changed-install"),strstr(cmd,"--missing-note"));
        demo_boot.begin(initial);
        checks.storage=!no_sd;
    }
    boot_listener([](bool keep) {return demo_boot.choose(keep);});
    render=true;
    base=GetTickCount();
    if(lesson) {step(initial);preview_example();}
    if(test){
#ifdef HC_LCD_PROFILE
        frame_probe.open();frame_probe.begin();
#endif
        step(initial);
        shot("home");
        FILE *f=fopen("taps.txt","r");
        if(!f) return 3;
        char name[48];int x,y;int64_t test_ms=initial;
        Recorder media_test;
        PendingWindow held_window[2]{};
        while(fscanf(f,"%d %d %47s",&x,&y,name)==3){
#ifdef HC_LCD_PROFILE
            frame_probe.begin();
#endif
            if(x==1026) {
                // Driver-only events interleave a real LVGL press with the
                // controller's asynchronous stop/save completion.
                if(y>=62 && y<=66) {
                    auto &f=const_cast<Display&>(app.screen()).download;
                    if(y==62) {
                        if(!pending_demo || f.state!=FileState::writing || !pending_write.snapshot(f).finishing) return 101;
                        CopyStatus r=f;
                        r.state=FileState::unconfirmed;r.uncertain_id=export_id();
                        r.uncertain_epoch=pending_write.epoch;r.finishing=false;r.rows=0;r.parts=0;
                        r.residue=true;r.directory=ReadHealth::recovering;pending_demo=false;
                        app.copied(r);
                    } else {
                        if(f.directory!=ReadHealth::recovering || f.state!=FileState::unconfirmed) return 102;
                        if(y>=65) {pos.x=y==65?320:790;pos.y=450;pressed=true;lv_indev_read(pointer);}
                        f.directory=y==64?ReadHealth::unresolved:ReadHealth::ready;
                        if(y>=65) {
                            view_refresh(app.panel_screen(app.screen().network));
                            replay_ticks+=36;pressed=false;lv_indev_read(pointer);
                        }
                    }
                } else if((y==60 || y==61) && pending_demo && app.screen().download.state==FileState::writing) {
                    static CopyStatus completed{},sample{};
                    if(y==60) {
                        pending_write.service=[](){
                            auto frame=pending_write.snapshot(app.screen().download);
                            if(frame.checking_part==2) sample=frame;
                        };
                        auto f=app.screen().download;
                        completed=copy_csv(".",f.range,export_id(),nullptr,100,&pending_write,nullptr,f.ticket?&chart_file:nullptr);
                        pending_write.service=nullptr;
                        if(!sample.finishing || sample.parts!=4 || completed.state!=FileState::done) return 17;
                        app.copied(sample);
                    } else {
                        if(!sample.finishing) return 18;
                        app.copied(completed);pending_demo=false;
                    }
                } else if(y>=56 && y<=59 && pending_demo && app.screen().download.state==FileState::writing) {
                    auto report=app.screen().download;
                    if(y==56 && !pending_write.claim(CopyControl::publish)) return 15;
                    if(!pending_write.snapshot(report).finishing) return 16;
                    if(y==59) {
                        report.state=FileState::unconfirmed;report.uncertain_id=export_id();
                        report.uncertain_epoch=pending_write.epoch;report.finishing=false;report.rows=0;
                        report.residue=true;pending_demo=false;
                        app.copied(report);
                    } else {
                        pending_write.volumes(1);pending_write.checking(1);
                        pending_write.progress(y==56?0:y==57?63:99);
                        app.copied(pending_write.snapshot(report));
                    }
                } else if(y==30 && pending_demo && source_lost && app.screen().download.state==FileState::writing) {
                    if(_mkdir("nohistory")) return 12;
                    auto result=copy_csv("nohistory",app.screen().download.range,export_id(),nullptr,max_part_rows,&pending_write,nullptr,app.screen().download.ticket?&chart_file:nullptr);
                    app.copied(result);pending_demo=source_lost=false;
                } else if(y==29 && delay_trial && discovery.busy && discovery.request.mode==ProbeMode::read) {
                    // UART task completes after press but before the next display snapshot.
                    pos.x=698;pos.y=402;pressed=true;lv_indev_read(pointer);
                    delay_trial=false;TestBus moved=bus;moved.addresses[1]=11;
                    discovery.record(moved.read(discovery.request.sensor,discovery.request.baud,test_ms));
                    replay_ticks+=36;pressed=false;lv_indev_read(pointer);
                }
                else if(y==31) Journal::discontinuity();
                else if(y==34) {if(app.screen().storage) Journal::discontinuity();app.storage(Media::missing);}
                else if(y==35) app.storage(Media::writable);
                else if(y==54 || y==55) {
                    auto &d=const_cast<Display&>(app.screen());
                    d.reader=ReadHealth::unresolved;
                    if(y==55) {if(d.backlogged || d.queued)abort();d.log.produced=d.log_accounted+1;}
                    Journal::discontinuity();app.storage(Media::isolated);app.audit_state(AuditState::unavailable,0);
                }
                else if(y>=51 && y<=53) const_cast<Display&>(app.screen()).reader=
                    y==51?ReadHealth::recovering:y==52?ReadHealth::unresolved:ReadHealth::ready;
                else if(y>=40 && y<=46) {
                    // Offline only. Keep the same queued sample through a failed
                    // open, two unsuccessful probes, grant and confirmed retry.
                    auto at=y==45?30000LL:y==46?240001LL:60000LL*(y-40);
                    if(y==40 || y==45) {
                        record_demo=false;
                        Snapshot s{};s.sensor={Protocol::ph,9,1,0,3,10};
                        s.window.start_ms=test_ms;test_ms+=10000;s.end_ms=test_ms;
                        s.window.good=1;s.window.sum[0]=s.window.low[0]=s.window.high[0]=s.window.last[0]=7;
                        held_window[y==45]=app.pending_window(s);
                        app.archive_queued();
                    }
                    if(y<44 && (!media_test.inspect(at) ||
                        !demo_log.capacity(media_test,at,y!=42,y==41?0:2*export_floor))) return 71;
                    if(y==40 || y==44 || y==46) {
                        auto &w=held_window[y==46];
                        auto result=demo_log.try_append(y==40?"absent/slot":".",1,w.sample,w.stamp,w.basis,nullptr,&media_test);
                        if(result!=(y==40?AppendResult::not_started:AppendResult::confirmed)) return 72;
                        media_test.attempted(at,result);
                        if(!keep_queued(result))app.archive_done(result);
                    }
                    app.storage(media_test.state());
                }
                else if(y==32) {test_ms+=61440;lag_read=false;}
                else if(y==33 || y==36) {
                    pos.x=y==33?790:320;pos.y=450;pressed=true;lv_indev_read(pointer);
                    Journal::discontinuity();
                    replay_ticks+=36;pressed=false;lv_indev_read(pointer);
                }
                else if(y==26) app.level(0,0);
                else if(y==27) app.level(1,1);
                else if(y==28) app.level(1,-1);
                else if(y==25) swap_catalog=true;
                else if(y==22) hold_catalog=true;
                else if(y==23 || y==24) {
                    // A storage request can complete between a press and the next redraw.
                    pos.x=y==23?749:315;pos.y=370;pressed=true;lv_indev_read(pointer);
                    catalog_refresh->process("HC7MAP.BIN",true,open_asset);
                    hold_catalog=false;
                    pressed=false;lv_indev_read(pointer);
                } else if(y==19) {
                    // The input becomes unknown and returns to its old state
                    // between consecutive repaints. No new stable edge.
                    app.level(0,-1);app.level(0,1);test_ms+=100;
                } else if(y==20) {
                    pos.x=510;pos.y=510;pressed=true;lv_indev_read(pointer);
                    app.level(0,0);test_ms+=30;
                    pressed=false;lv_indev_read(pointer);
                } else if(y==21) {
                    app.level(1,1);test_ms+=8001;
                } else if(y==18) app.set_hold(Pause::active);
                else if(y==17) {
                    // One observation discovers both a timeout and a blocked DI.
                    app.level(1,0);test_ms+=1100;
                } else if(y==16) {
                    app.archive_queued();app.archive_done(AppendResult::uncertain);
                } else if(y==14) {
                    for(int i=0;i<49;++i) app.archive_queued();
                    app.storage(Media::write_error);
                } else if(y==15) {
                    app.storage(Media::writable);app.archive_done(AppendResult::confirmed);
                } else if(y==13) {
                    while(app.screen().queued) app.archive_done(AppendResult::confirmed);
                    app.storage(Media::writable);
                } else if(y==12) replay_ticks+=450;
                else if(y==303 || y==304 || y==464) replay_ticks+=uint32_t(y);
                else if(y==10) {
                    app.restore_hold(Pause::unreadable);
                    app.unconfirmed_stop();
                } else if(y==11) {
                    app.set_hold(Pause::active);
                    app.unconfirmed_stop();
                } else if(y==1) app.set_hold(Pause::manual);
                else if(y==2 || y==4) app.confirm_marker(app.hold_target(),y==2);
                else if(y==3) {
                    app.set_hold(Pause::active);
                    auto stale=app.hold_target();
                    app.supervision_gap();
                    app.confirm_marker(stale,true);
                    app.confirm_marker(app.hold_target(),false);
                } else if(y==5) {
                    app.supervision_gap();
                    app.confirm_marker(app.hold_target(),true);
                } else if(y==6) app.latch_outputs(1);
                else if(y==7 || y==8 || y==9) {
                    pos.x=y==9?100:892;pos.y=79;pressed=y!=8;lv_indev_read(pointer);
                    replay_ticks+=36;
                } else return 19;
            } else if(x==1025 && fake) {
                auto n=app.screen().network;
                if(y==0) mock_radio.lose(n,mock_jobs,Link::lost,true);
                else if(y==1) mock_radio.lose(n,mock_jobs,Link::lost);
                else if(y==10 || y==11) mock_radio.address(n,mock_jobs,y==10?"192.0.2.10":"192.0.2.11",test_ms);
                else return 18;
                app.network(n);
            } else if(x==1024 && y>0) {
                if(app.screen().inputs.active()) while(y>20) {test_ms+=20;y-=20;step(test_ms);}
                test_ms+=y;
            }
            else if(x>=8000 && x<10000) {
                // Hold a real pointer across an intervening scheduler tick.
                pos.x=x%1000;pos.y=y;pressed=x<9000;lv_indev_read(pointer);replay_ticks+=36;
            }
            else if(x>=4000 && x<7000) {
                bool bounce=x>=6000;
                pos.x=x%1000;pos.y=x<5000?273:x<6000?347:323;pressed=true;lv_indev_read(pointer);
                replay_ticks+=36;pos.x=y;lv_indev_read(pointer);
                if(bounce) {replay_ticks+=36;pos.x=x%1000;lv_indev_read(pointer);}
                replay_ticks+=36;pressed=false;lv_indev_read(pointer);
            }
            else if(x>=2000 && x<3024) {
                pos.x=x-2000;pos.y=323;pressed=true;lv_indev_read(pointer);
                replay_ticks+=36;pos.x=y;lv_indev_read(pointer);
                replay_ticks+=36;pressed=false;lv_indev_read(pointer);
            } else if(x<0) {
                if(!view_touch(2,640+x,330,640-x,330) || !view_touch(2,640-y,330,640+y,330) ||
                   !view_touch(0,0,0,0,0)) return 14;
            } else {
                pos.x=x;pos.y=y;pressed=true;lv_indev_read(pointer);
                replay_ticks+=36;pressed=false;lv_indev_read(pointer);
            }
            step(++test_ms);step(++test_ms);lv_timer_handler();shot(name);
        }
        fclose(f);
        if(save_stop_marker) {
            FILE *image=fopen("stop-fixture.bin","wb");
            if(!image || fwrite(&stop_image.fields,sizeof stop_image.fields,1,image)!=1 ||
               fwrite(&stop_image.present,1,1,image)!=1 ||
               (stop_image.reserve && fwrite(&stop_image.reserve,1,1,image)!=1) || fclose(image)) return 106;
        }
        if(strstr(cmd,"--keep-plan-image")) {
            FILE *image=fopen("plan-fixture.bin","wb");
            if(!image || fwrite(banks,sizeof banks,1,image)!=1 || fwrite(&staging,sizeof staging,1,image)!=1 ||
               fclose(image)) return 104;
        }
#ifdef HC_LCD_PROFILE
        frame_probe.close();
#endif
        return 0;
    }
    make_window();
    MSG msg;
    while(true){
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT) return 0;
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        step(initial+uint32_t(GetTickCount()-base));
        lv_timer_handler();Sleep(12);
    }
}
