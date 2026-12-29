enum {lamp_open=590,lamp_exit,lamp_save,lamp_preview,lamp_delay,theme_swap=598};
static struct {
    SetLight set;
    SaveLight save;
    Lighting draft{};
    IdleDim timer;
    unsigned applied,attempt;
    uint32_t tried;
    bool open,saving,error,theme_pending,theme_failed;
    lv_obj_t *bar,*fill,*thumb,*value,*hint;
    const char *feedback;
} light{};
static void draw_brightness() {
    int x=12+(light.draft.brightness-20)*6;
    lv_obj_set_width(light.fill,x);
    lv_obj_set_x(light.thumb,x-12);
    char value[16];snprintf(value,sizeof(value),"%u%%",unsigned(light.draft.brightness));
    text(light.value,value,ink);
}
static void adjust_brightness(lv_event_t *event) {
    auto code=lv_event_get_code(event);
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING) return;
    if(light.saving || !light.open || st.dirty) return;
    auto pointer=lv_indev_active();
    if(!pointer) return;
    lv_point_t pt{};
    lv_indev_get_point(pointer,&pt);
    lv_area_t bounds{};
    lv_obj_get_coords(light.bar,&bounds);
    int local=pt.x-bounds.x1-12;
    int value=local<0?0:local>480?480:local;
    light.draft.brightness=uint8_t(20+5*((value+15)/30));
    draw_brightness();
}
static void lamp_modal(lv_obj_t *root) {
    auto p=modal(root,660,372);
    label(p,26,38,370,"屏幕亮度",ink,&hc20);
    label(p,26,131,102,"20%",muted,&hc16);
    label(p,428,131,102,"100%",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    light.bar=box(p,26,64,504,58,panel);
    lv_obj_add_flag(light.bar,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(light.bar,12);
    lv_obj_add_event_cb(light.bar,adjust_brightness,LV_EVENT_ALL,nullptr);
    box(light.bar,0,24,504,10,rule,5);
    light.fill=box(light.bar,0,24,12,10,sky,5);
    light.thumb=box(light.bar,0,15,24,28,ink,10);
    light.value=label(p,540,93,94,"",ink,&hc20,LV_TEXT_ALIGN_RIGHT);
    draw_brightness();
    label(p,26,163,405,"闲置后调暗",muted,&hc18);
    const uint8_t minutes[]={0,1,5,15};
    const char *options[]={"常亮","1 分钟","5 分钟","15 分钟"};
    for(int i=0;i<4;i++) key(p,26+i*155,185,143,options[i],lamp_delay+i,
                              minutes[i]==light.draft.delay_min);
    if(light.error || light.feedback) label(p,26,264,607,light.error?"亮度调整失败":light.feedback,danger,&hc16);
    key(p,26,299,154,"预览调暗",lamp_preview,false,sky);
    key(p,345,299,132,"取消",lamp_exit);
    key(p,489,299,145,light.saving?"保存中":"保存",lamp_save,!light.saving);
}
static void lamp_event(int id) {
    if(light.saving || light.theme_pending || live->light_state==LightSave::saving) return;
    light.feedback=nullptr;
    if(id==lamp_open) {
        light.draft=live->lighting;light.open=true;
        if(live->light_state==LightSave::brightness_only) light.feedback="主题读取失败";
        if(live->light_state==LightSave::theme_only) light.feedback="亮度读取失败";
        if(live->light_state==LightSave::damaged) light.feedback="显示设置读取失败，请检查亮度和主题";
    }
    if(!light.open) return;
    if(id==lamp_exit) {light.open=false;light.timer.restart(lv_tick_get());}
    if(id>=lamp_delay && id<lamp_delay+4) {
        const uint8_t minutes[]={0,1,5,15};
        light.draft.delay_min=minutes[id-lamp_delay];
    }
    if(id==lamp_preview) light.timer.dark=true;
    if(id==lamp_save && !light.error) {
        if(light.save && light.save(light.draft)) light.saving=true;
        else light.feedback="保存失败，请重试";
    }
}
static void update_lamp(const Display &d,bool first) {
    if(!light.set) return;
    if(light.theme_pending && d.light_state!=LightSave::saving) {
        light.theme_pending=false;light.theme_failed=d.light_state!=LightSave::ok && d.light_state!=LightSave::theme_only;
        st.dirty=true;
    }
    if(first) light.timer.restart(lv_tick_get());
    if(light.saving && d.light_state!=LightSave::saving) {
        light.saving=false;
        if(d.light_state==LightSave::ok || d.light_state==LightSave::brightness_only) light.open=false;
        else light.feedback="保存未确认，请重试";
        st.dirty=true;
    }
    unsigned target=light.timer.update(lv_tick_get(),light.open?light.draft:d.lighting);
    if(light.timer.dark && !light.hint) {
        light.hint=box(lv_layer_top(),396,541,232,54,bg,14);
        label(light.hint,0,27,232,"轻触唤醒",ink,&hc18,LV_TEXT_ALIGN_CENTER);
    }
    if(!light.timer.dark && light.hint) {
        lv_obj_delete(light.hint);
        light.hint=nullptr;
    }
    if(target==light.applied && light.error) {light.error=false;st.dirty=true;}
    if(target!=light.applied && (!light.error || target!=light.attempt || lv_tick_elaps(light.tried)>=2000)) {
        light.attempt=target;light.tried=lv_tick_get();
        bool failed=!light.set(target);
        if(light.error!=failed) st.dirty=true;
        light.error=failed;
        if(failed) light.timer.restart(lv_tick_get());
        else light.applied=target;
    }
}
