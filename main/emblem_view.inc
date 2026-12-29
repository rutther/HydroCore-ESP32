enum {mark_open=900,mark_close,mark_apply,mark_delete,mark_confirm,mark_back,mark_first};
static_assert(id_key+40<=int(mark_open));
struct MarkForm {
    bool open,preview,confirm,pending,removing;
    int source=-1;
    const char *message;
};
static MarkForm mark{};
static void mark_status() {
    if(!mark.pending) return;
    auto &b=*emblems;
    auto result=b.step();
    if(result==EmblemStep::read || result==EmblemStep::save || result==EmblemStep::remove) return;
    mark.message=nullptr;
    mark.pending=false;
    if(result==EmblemStep::done) {
        b.damaged=false;
        if(mark.removing) b.original.tag=0;
        else b.original=b.candidate;
        mark={};
    } else if(result!=EmblemStep::preview) mark.message=mark.preview || mark.removing?"写入结果未确认，请重试":"无法读取标志图片";
    b.post(EmblemStep::idle);
    st.dirty=true;
}
static void mark_event(int id) {
    if(mark.pending) return;
    if(id==mark_open) {mark={};mark.open=mark.pending=true;mark.message="正在读取标志";emblems->post(EmblemStep::read);return;}
    if(id==mark_close) {mark={};return;}
    if(id==mark_delete || id==mark_back) {mark.confirm=id==mark_delete;mark.message=nullptr;return;}
    auto &b=*emblems;
    if(live->medium==Media::isolated && (id==mark_apply || (id>=mark_first && id<mark_first+3))) return;
    if(id>=mark_first && id<mark_first+3) {
        int i=id-mark_first;
        if(b.status[i]!=EmblemStep::preview) return;
        mark.source=i;mark.message=nullptr;
        b.candidate=b.thumbnails[i];
        mark.preview=true;
    } else if((id==mark_apply && mark.preview) || (id==mark_confirm && mark.confirm)) {
        mark.removing=id==mark_confirm;mark.message="保存中";mark.pending=true;
        b.post(mark.removing?EmblemStep::remove:EmblemStep::save);
    }
}
static void badge(lv_obj_t *p,int x,int y,Emblem &value) {
    auto c=lv_canvas_create(p);
    lv_canvas_set_buffer(c,value.pixels,32,32,LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c,x,y);
    lv_obj_remove_flag(c,LV_OBJ_FLAG_CLICKABLE);
}
static void mark_modal(lv_obj_t *root) {
    auto &b=*emblems;
    auto p=modal(root,580,343);
    label(p,24,36,328,mark.confirm?"移除设备标志？":"设备标志",ink,&hc20);
    label(p,350,36,206,mark.confirm?"移除后":mark.preview?"预览":b.damaged?"读取失败":b.original.tag?"当前标志":"未设置",
          b.damaged && !mark.preview?danger:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    auto line=box(p,24,69,532,60,bg,8);
    auto &picture=mark.preview?b.candidate:b.original;
    bool visible=!mark.confirm && (mark.preview || picture.tag);
    if(visible) badge(line,16,14,picture);
    label(line,visible?58:16,30,460,live->identity.title,ink,&hc20);
    bool blocked=live->medium==Media::isolated && !mark.confirm && !mark.pending;
    if(blocked) label(p,24,178,532,"SD 卡已隔离，无法从卡内更换图片",danger,&hc18);
    else if(!mark.confirm && !mark.pending) {
        label(p,24,156,530,live->simulated?"读取目录   build-windows    ·   32 × 32   ·   24 位 BMP":"SD 卡根目录   /   32 × 32   ·   24 位 BMP",muted,&hc16);
        for(int i=0;i<3;i++) {
            bool use=b.status[i]==EmblemStep::preview;
            bool chosen=mark.source==i;
            auto cell=box(p,24+181*i,179,170,54,chosen?ink:use?button:panel,10,use?mark_first+i:0);
            if(use) {
                auto frame=box(cell,9,8,38,38,bg,5);
                badge(frame,3,3,b.thumbnails[i]);
                label(cell,51,27,118,emblem_names[i],chosen?bg:ink,&hc16,LV_TEXT_ALIGN_CENTER);
            } else {
                bool absent=b.status[i]==EmblemStep::absent;
                label(cell,1,14,168,emblem_names[i],muted,&hc16,LV_TEXT_ALIGN_CENTER);
                label(cell,1,40,168,absent?"未读到文件":"图片格式不符",absent?muted:danger,&hc16,LV_TEXT_ALIGN_CENTER);
            }
        }
    } else if(mark.confirm) label(p,24,175,530,"顶部只显示设备名称，原图片文件不受影响。",ink,&hc18);
    if(mark.message && !blocked) label(p,24,253,532,mark.message,mark.pending?muted:danger,&hc16);
    if(mark.pending) return;
    if(!mark.confirm && (b.original.tag || b.damaged)) key(p,24,275,121,"移除",mark_delete,false,danger);
    bool commit=mark.confirm || (mark.preview && !blocked);
    key(p,288,275,126,mark.confirm?"返回":"取消",mark.confirm?mark_back:mark_close);
    if(!commit) label(p,430,299,126,"保存",0x949494,&hc18,LV_TEXT_ALIGN_CENTER);
    if(commit) key(p,430,275,126,mark.confirm?"确认移除":"保存",mark.confirm?mark_confirm:mark_apply,!mark.confirm,danger);
}
