enum { field_open=1000,field_back,field_read,field_prev,field_next,field_row,field_last=field_row+4 };
static_assert(int(try_stop)<int(field_open));
static struct FieldUI {
    int index=-1;
    bool asked=false,rejected=false;
    uint32_t version=0;
    lv_obj_t *age=nullptr,*reading=nullptr;
} field_ui;
static void field_event(int id) {
    if(snapshot.slot<0) return;
    auto &ui=field_ui;
    if(id==field_back) {ui={};return;}
    auto type=snapshot.sensor.protocol;
    if(id==field_read) {
        auto f=parameter(type,ui.index);
        if(!f || live->probe.busy) return;
        Probe p{ProbeMode::parameter,snapshot.sensor,snapshot.baud,0,f->reg};
        ui.asked=inspect && inspect(p);ui.rejected=!ui.asked;
        ui.version=live->probe.version;ui.age=nullptr;
        return;
    }
    int rows=type==Protocol::ph?4:5,page=ui.index/rows;
    int i=id==field_open?0:id==field_prev?(page-1)*rows:id==field_next?(page+1)*rows:page*rows+id-field_row;
    if(parameter(type,i) && i!=ui.index) {ui={};ui.index=i;}
}
static void field_age() {
    if(field_ui.index<0 || !field_ui.age) return;
    char buf[72];
    auto age=(live->now-live->probe.parameter_result.ms)/1000;
    if(age<1) strcpy(buf,"刚刚读取");
    else if(age<60) snprintf(buf,sizeof(buf),"%ld 秒前读取",long(age));
    else if(age<3600) snprintf(buf,sizeof(buf),"已过期  ·  %ld 分钟前读取",long(age/60));
    else snprintf(buf,sizeof(buf),"已过期  ·  %lld 小时前读取",(long long)(age/3600));
    lv_obj_set_style_text_color(field_ui.reading,lv_color_hex(age<60?sky:muted),0);
    text(field_ui.age,buf,age<60?muted:danger);
}
static void field_panel(lv_obj_t *root) {
    auto &ui=field_ui;
    auto &d=live->probe;
    ui.age=nullptr;
    auto type=snapshot.sensor.protocol;
    auto f=parameter(type,ui.index);
    auto p=modal(root,800,474);
    char buf[132];
    snprintf(buf,sizeof(buf),"%s寄存器    /    %s    ·    地址 %u",live->simulated?"模拟":"",lookup(type)->name,snapshot.sensor.address);
    label(p,24,39,521,buf,ink,&hc20);
    label(p,554,39,222,"只读    /    功能码 03",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    int rows=type==Protocol::ph?4:5,page=ui.index/rows,total=0;
    while(parameter(type,total)) ++total;
    for(int j=0;j<rows;j++) {
        int i=page*rows+j;
        auto item=parameter(type,i);if(!item) break;
        bool picked=ui.index==i;
        auto row=box(p,24,77+(rows==4?77:61)*j,246,rows==4?67:54,picked?ink:button,10,picked?0:field_row+j);
        snprintf(buf,sizeof(buf),"%02u",item->reg);
        label(row,15,rows==4?33:27,47,buf,picked?bg:sky);
        label(row,72,rows==4?33:27,166,item->title,picked?bg:ink);
    }
    if(total>rows) {
        key(p,24,404,80,"上页",page?field_prev:0,false,page?ink:muted);
        snprintf(buf,sizeof(buf),"%d / %d",page+1,(total+rows-1)/rows);
        label(p,104,428,86,buf,muted,&hc16,LV_TEXT_ALIGN_CENTER);
        key(p,190,404,80,"下页",(page+1)*rows<total?field_next:0,false,(page+1)*rows<total?ink:muted);
    }
    auto b=box(p,292,77,484,298,bg,12);
    label(b,22,35,197,f->title,ink,&hc20);
    snprintf(buf,sizeof(buf),"%s    ·    %u 个寄存器",f->integer?"整数":"浮点 CDAB",f->integer?1:2);
    label(b,217,35,247,buf,muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    auto &r=d.parameter_result;
    bool matched=d.request.mode==ProbeMode::parameter && d.request.sensor.protocol==type &&
        d.request.sensor.address==snapshot.sensor.address && d.request.baud==snapshot.baud && d.request.reg==f->reg;
    if(ui.rejected) label(b,22,142,436,"无法读取，请核对仪表配置",danger);
    else if(!ui.asked) label(b,22,142,436,"尚未单独读取",muted);
    else if(d.busy || d.version==ui.version) label(b,22,142,436,"等待读取",muted);
    else if(!matched || r.status==Status::stale) label(b,22,142,436,"总线忙，本次未读取",danger);
    else {
        if(r.status==Status::valid) {
            if(type==Protocol::ph && f->reg==7) snprintf(buf,sizeof(buf),"0x%04X",unsigned(r.value));
            else if(type==Protocol::ph && f->reg==8) snprintf(buf,sizeof(buf),"%s    ( %u )",r.value==0?"pH":r.value==1?"ORP":"未知",unsigned(r.value));
            else if(type==Protocol::ph && f->reg==26 && r.value<=6) {
                constexpr int speeds[]={2400,4800,9600,19200,38400,43000,57600};
                snprintf(buf,sizeof(buf),"%u    /    %d bps",unsigned(r.value),speeds[int(r.value)]);
            } else snprintf(buf,sizeof(buf),"%.8g %s",double(r.value),f->unit);
            ui.reading=label(b,22,112,246,buf,sky,&hc20);
            if(f->reg==58 || (type==Protocol::ec && f->reg==14))
                label(b,22,178,440,"是否启用未知",muted,&hc16);
            if(type==Protocol::ph && f->reg==7) label(b,22,178,440,"原码未解码",muted,&hc16);
            ui.age=label(b,270,112,192,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        } else {
            if(r.status==Status::exception) snprintf(buf,sizeof(buf),"仪表异常码 %02X",r.exception);
            else snprintf(buf,sizeof(buf),"%s",describe(r.status));
            label(b,22,116,440,buf,danger);
        }
        box(b,22,202,440,1,rule);
        label(b,22,248,85,"应答",muted,&hc16);
        if(r.frame.size && r.frame.size<=9) hex_dump(b,248,r.frame.rx,r.frame.size);
        else label(b,121,248,320,r.frame.size?"报文长度异常":"无完整应答",muted);
    }
    key(p,434,404,166,d.busy?"总线忙":"读取一次",d.busy?0:field_read,false,d.busy?muted:sky);
    key(p,610,404,166,"返回快照",field_back,true);
}
