// Choose the maker first. An address response alone never selects a decoder.
static Protocol scan_protocol=Protocol::none;
enum {pick_vendor=2200,pick_model,pick_cancel,pick_previous,pick_next,pick_row=2210};
struct ModelMenu {
    int level=0,offset=0,ids[64]{},count=0;
    Protocol vendor{};
    void list() {
        count=0;
        for(int n=1;n<64;n++) {
            auto code=Protocol(n);
            if(!lookup(code)) continue;
            if(level==2 && strcmp(vendor_of(vendor),vendor_of(code))) continue;
            bool known=false;
            if(level==1) for(int j=0;j<count;j++) if(!strcmp(vendor_of(Protocol(ids[j])),vendor_of(code))) known=true;
            if(!known) ids[count++]=n;
        }
    }
    void event(int id) {
        if(id==pick_cancel) {level=0;return;}
        if(id==pick_vendor || id==pick_model) {
            auto current=scanning==6?scan_protocol:st.draft.sensors[st.index].protocol;
            vendor=current;level=id==pick_vendor || st.needs_model?1:2;offset=0;list();
            return;
        }
        if(id==pick_previous && offset) offset-=5;
        if(id==pick_next && offset+5<count) offset+=5;
        if(id<pick_row || id>=pick_row+5 || offset+id-pick_row>=count) return;
        auto p=Protocol(ids[offset+id-pick_row]);
        if(level==1) {vendor=p;level=2;offset=0;list();return;}
        if(scanning==6) {scan_protocol=p;level=0;return;}
        auto &s=st.draft.sensors[st.index];
        if(p!=s.protocol || st.needs_model) {
            const auto &prior=live->config.sensors[st.index];
            s.protocol=p;
            s.selected=prior.protocol==p?prior.selected:uint8_t((1u<<lookup(p)->count)-1);
            st.read_seen=false;
        }
        st.needs_model=false;level=0;
    }
    void draw(lv_obj_t *root) {
        const bool damaged=level==1 && catalog && catalog->broken;
        int h=count>5?482:102+62*count+(damaged?54:0);
        auto p=modal(root,700,h);char line[132];
        if(level==1) label(p,24,39,484,"RS485   /   选择厂牌",ink,&hc20);
        else {
            key(p,20,14,145,"更换厂牌",pick_vendor,false,sky);
            label(p,182,39,355,vendor_of(vendor),ink,&hc20);
        }
        key(p,552,14,126,"取消",pick_cancel);
        auto current=scanning==6?scan_protocol:st.draft.sensors[st.index].protocol;
        for(int j=0;j<5 && offset+j<count;j++) {
            auto code=Protocol(ids[offset+j]);auto m=lookup(code);
            bool chosen=lookup(current) && (scanning==6 || !st.needs_model) && (level==1?!strcmp(vendor_of(code),vendor_of(current)):current==code);
            auto b=box(p,20,80+j*62,660,54,chosen?ink:button,10,pick_row+j);
            if(level==1) {
                label(b,17,27,552,vendor_of(code),chosen?bg:ink,&hc20);
                label(b,613,27,34,LV_SYMBOL_RIGHT,chosen?bg:muted,&lv_font_montserrat_16);
            } else {
                label(b,17,27,167,m->name,chosen?bg:ink,&hc18);
                label(b,184,27,232,model_of(code),chosen?bg:sky,&hc18);
                snprintf(line,sizeof line,"FC%02u    %u – %u",function_code(code),m->first,m->first+register_count(code)-1);
                label(b,418,27,220,line,chosen?bg:muted,&hc16,LV_TEXT_ALIGN_RIGHT);
            }
        }
        if(count>5) {
            if(offset) key(p,20,407,144,"上一页",pick_previous);
            if(offset+5<count) key(p,532,407,144,"下一页",pick_next);
            snprintf(line,sizeof line,"%d / %d",offset/5+1,(count+4)/5);
            label(p,221,430,258,line,muted,&hc16,LV_TEXT_ALIGN_CENTER);
        } else if(damaged)
            label(p,24,h-34,644,"扩展协议库读取失败",danger);
    }
} model_menu;
static void model_field(lv_obj_t *p,int x,int w,const char *name,const char *value,int id) {
    label(p,x,145,w,name,muted,&hc16);
    auto b=box(p,x,166,w,58,button,10,id);
    label(b,12,29,w-50,value,ink,&hc18);
    label(b,w-35,29,31,LV_SYMBOL_DOWN,sky,&lv_font_montserrat_16);
}

static void protocol_number(char *out,float value) {
    // Short, round-tripping decimals. 0.1f must not appear as 0.100000001.
    if(fabsf(value)<=99999999.f && value==truncf(value)) {
        snprintf(out,24,"%.0f",double(value));
        return;
    }
    for(int digits=1;digits<=9;digits++) {
        snprintf(out,24,"%.*g",digits,double(value));
        if(strtof(out,nullptr)==value) break;
    }
}
