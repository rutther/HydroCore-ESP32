// Sheet primitives live on the current page's divider or monitor housing.
// Descendant hit testing and the clock / counter invalidation bounds stay independent.
namespace monitor {
using plate::fill;
using plate::symbol;

static void selected_row(lv_event_t *e) {
    lv_area_t r;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&r);
    fill(lv_event_get_layer(e),r.x1,r.y1,56,57,sky);
}

static void readout(lv_event_t *e) {
    lv_area_t r;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&r);
    const int x=r.x1,y=r.y1;
    auto l=lv_event_get_layer(e);
    const auto &clip=l->_clip_area;
    // A single nameplate. Reserve the pale half for the brownout warning
    // and changing clock, including the longest uncalibrated-time string.
    if(clip.y1<y+62) {
        fill(l,x,y,754,3,ink);
        fill(l,x,y,184,62,sky);
        fill(l,x+184,y+61,570,1,rule);
    }
    if(clip.y2<y+62) return;
    fill(l,x,y+62,184,219,header_face);
    fill(l,x+542,y+62,212,219,button);
    fill(l,x+184,y+279,570,2,ink);
    // Ten equal divisions across the original 334 px. The marks are
    // registration lines, independent of the sampled values and alarms.
    if(clip.x1>x+525 || clip.x2<x+191) return;
    for(int j=0;j<=10;++j) {
        int px=x+191+(333*j+5)/10;
        if(j%5==0) fill(l,px,y+71,1,192,rule);
        else fill(l,px,y+71,1,6,0x999996);
    }
    auto ticks=reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    for(int i=0;i<4;++i) {
        int top=y+85+i*50;
        if(clip.y2<top || clip.y1>=top+12) continue;
        int width=(334*int((ticks>>(8*i))&255)+50)/100;
        if(width<334) fill(l,x+191+width,top,334-width,12,st.night?0x424242:0xd3d3d3);
        if(width) fill(l,x+191,top,width,12,sky);
    }
}

enum class Sheet : uintptr_t { counters, devices, sharing, file, phone, scan, dates, version, zone, copies };

// The two endpoints are deliberately separate. No signal level,
// active channel or physical connector count is inferred here.
static void terminals(lv_layer_t *l,int x,int y) {
    fill(l,x,y,270,304,panel);
    fill(l,x+26,y+73,174,111,ink);
    fill(l,x+34,y+81,158,95,bg);
    fill(l,x+34,y+81,158,17,rule);
    fill(l,x+34,y+81,41,17,sky);
    symbol(l,plate::scope,x+101,y+123,ink);
    fill(l,x+149,y+119,86,127,panel);
    fill(l,x+156,y+126,77,116,ink);
    fill(l,x+162,y+132,65,96,bg);
    fill(l,x+185,y+233,19,3,bg);
    symbol(l,plate::scope,x+183,y+168,muted);
}

// Folded data sheet, printed grid and a download mark. This describes
// the file type, never whether writing has completed.
static void document(lv_layer_t *l,int x,int y) {
    fill(l,x,y,270,304,panel);
    fill(l,x+68,y+74,128,172,rule);
    fill(l,x+80,y+58,128,172,ink);
    fill(l,x+85,y+63,118,162,bg);
    fill(l,x+101,y+91,86,12,ink);
    for(int i=0;i<4;++i) fill(l,x+101,y+116+13*i,86,2,rule);
    fill(l,x+132,y+103,2,54,rule);
    fill(l,x+80,y+176,128,54,sky);
    symbol(l,plate::export_data,x+132,y+191,bg);
}

static void draw_sheet(lv_event_t *e) {
    auto l=lv_event_get_layer(e);
    lv_area_t r;
    lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_current_target(e)),&r);
    int x=r.x1-214,y=r.y1-60;
    const auto &clip=l->_clip_area;
    if(clip.x1<=r.x1) fill(l,r.x1,r.y1,1,462,rule);
    if(clip.x2<x+232) return;
    const auto kind=Sheet(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    switch(kind) {
    case Sheet::counters:
        if(clip.y2<y+450) break;
        for(int j=0;j<4;++j) {
            int left=x+242+j*190;
            if(clip.x1<=left+179 && clip.x2>=left)
                fill(l,left,y+450,180,2,ink);
        }
        break;
    case Sheet::devices:
    case Sheet::sharing:
        fill(l,x+232,y+126,474,62,panel);
        fill(l,x+232,y+126,474,3,ink);
        symbol(l,plate::scope,x+661,y+148,muted);
        if(kind==Sheet::devices) terminals(l,x+726,y+126);
        else fill(l,x+726,y+134,270,270,button);
        break;
    case Sheet::file:
    case Sheet::phone:
    case Sheet::scan:
    case Sheet::dates:
        fill(l,x+242,y+126,452,48,ink);
        fill(l,x+467,y+137,1,26,0x8b8b88);
        if(clip.x2<x+726) break;
        if(kind==Sheet::file) document(l,x+726,y+126);
        if(kind==Sheet::phone) {
            // The existing 210 px LAN key remains the only target.
            fill(l,x+741,y+126,240,330,ink);
            fill(l,x+747,y+143,228,293,bg);
            fill(l,x+840,y+133,42,3,button);
            fill(l,x+831,y+445,60,3,button);
            symbol(l,plate::export_data,x+849,y+176,muted);
        }
        if(kind==Sheet::scan) fill(l,x+726,y+134,270,270,button);
        break;
    case Sheet::version:
        fill(l,x+232,y+126,762,100,panel);
        fill(l,x+232,y+126,762,3,ink);
        symbol(l,plate::stripes,x+944,y+145,sky);
        fill(l,x+232,y+252,192,156,button);
        break;
    case Sheet::zone:
        fill(l,x+240,y+122,754,4,ink);
        fill(l,x+240,y+122,193,4,sky);
        symbol(l,plate::clock,x+605,y+272,muted);
        break;
    case Sheet::copies:
        fill(l,x+232,y+120,762,49,panel);
        fill(l,x+232,y+120,762,3,ink);
        break;
    }
}

static void sheet(lv_obj_t *divider,Sheet kind) {
    lv_obj_set_width(divider,782);
    lv_obj_set_style_bg_opa(divider,LV_OPA_TRANSP,0);
    lv_obj_add_event_cb(divider,draw_sheet,LV_EVENT_DRAW_MAIN_END,reinterpret_cast<void*>(uintptr_t(kind)));
}
} // namespace monitor
