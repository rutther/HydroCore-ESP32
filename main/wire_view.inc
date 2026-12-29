enum { wire_open=760,wire_refresh=wire_open+slots,wire_stats,wire_close };
struct PacketView {
    int slot;
    Sensor sensor;
    uint32_t baud;
    Sample sample;
    Telegram packet;
    Quality quality;
    lv_obj_t *age,*update,*state;
};
static PacketView snapshot{-1,{},{},{},{},{},nullptr,nullptr,nullptr};
static bool wire_detail;
static void wire_event(int id) {
    if(id==wire_stats) {wire_detail=!wire_detail;return;}
    if(id!=wire_refresh) wire_detail=false;
    if(id==wire_close) {snapshot.slot=-1;snapshot.age=nullptr;return;}
    int i=id==wire_refresh?snapshot.slot:id-wire_open;
    if(i<0 || i>=slots) return;
    snapshot={i,live->config.sensors[i],live->config.baud,live->samples[i],live->wire[i],live->quality[i],nullptr,nullptr,nullptr};
}
static void wire_age() {
    if(snapshot.slot<0 || !snapshot.age) return;
    auto delta=live->now-snapshot.sample.ms;
    char buf[112];
    if(delta<1000) strcpy(buf,"刚刚");
    else if(delta<60000) snprintf(buf,sizeof(buf),"%ld 秒前",long(delta/1000));
    else if(delta<3600000) snprintf(buf,sizeof(buf),"%ld 分钟前",long(delta/60000));
    else snprintf(buf,sizeof(buf),"%lld 小时前",(long long)(delta/3600000));
    const auto &s=snapshot.sample;
    bool expired=freshness(s,snapshot.sensor,live->now)==Status::stale;
    const auto &latest=live->samples[snapshot.slot];
    bool newer=latest.ms>s.ms;
    char caption[144];
    snprintf(caption,sizeof(caption),"%s%s",newer?"旧快照  ·  ":expired?"过期  ·  ":"",buf);
    text(snapshot.age,caption,expired && !newer?danger:muted);
    if(s.status==Status::exception) snprintf(buf,sizeof(buf),"仪表异常码 %02X",s.exception);
    else snprintf(buf,sizeof(buf),"%s",s.status==Status::valid?(newer || expired?"当时有效":"收到有效应答"):describe(s.status));
    text(snapshot.state,buf,newer?muted:s.status!=Status::valid?danger:expired?muted:sky);
    auto current=freshness(latest,snapshot.sensor,live->now);
    snprintf(buf,sizeof(buf),"最新轮询    %s",describe(current));
    text(snapshot.update,newer?buf:expired?"报文已过期":"",newer && current==Status::valid?sky:danger);
}
static void hex_dump(lv_obj_t *p,int y,const uint8_t *bytes,int count) {
    // Fixed columns also align with proportional fonts.
    constexpr char digits[]="0123456789ABCDEF";
    // FC03/FC04 have a three-byte prefix. Wrap after three complete floats, keeping each word intact.
    int columns=count>15 && count<=30 && (bytes[1]==3 || bytes[1]==4)?15:16;
    for(int i=0;i<count;i++) {
        char pair[]={digits[bytes[i]>>4],digits[bytes[i]&15],0};
        label(p,121+39*(i%columns),y+30*(i/columns),36,pair,ink,&hc18,LV_TEXT_ALIGN_CENTER);
    }
}
#include "parameter_view.inc"
#include "quality_view.inc"
static void wire_panel(lv_obj_t *root) {
    if(wire_detail) {quality_panel(root);return;}
    const auto &s=snapshot.sensor;
    const auto &r=snapshot.packet;
    const auto &v=snapshot.sample;
    char buf[152];
    if(v.status==Status::suspended) {
        auto p=modal(root,562,340);
        snprintf(buf,sizeof(buf),"%s  ·  只读副本",lookup(s.protocol)->name);
        label(p,24,37,356,buf,ink,&hc20);
        label(p,382,37,156,capture_scope(),danger,&hc18,LV_TEXT_ALIGN_RIGHT);
        box(p,24,70,514,1,rule);
        snprintf(buf,sizeof(buf),"地址 %u     RS485     %lu bps     8N1",s.address,(unsigned long)snapshot.baud);
        label(p,24,103,514,buf,muted,&hc16);
        unconfirmed_meter(buf,snapshot.slot);
        label(p,24,144,514,live->recoverable?"旧配置待核对":buf,ink,&hc18);
        bool pending=live->attempted.baud;
        label(p,24,185,514,pending?"保存未确认，全机自动调度已停":"全机自动调度已停",danger,&hc18);
        label(p,24,228,514,live->recoverable?"到自动计划核对旧配置":pending?check_meter(snapshot.slot):"请检查控制器配置",ink,&hc16);
        if(pending) label(p,24,295,352,"确认新应答后，再核对自动计划",muted,&hc16);
        key(p,388,272,150,"返回",wire_close,true);
        return;
    }
    auto p=modal(root,800,474);
    snprintf(buf,sizeof(buf),"%s / %s  ·  地址 %u",live->simulated?"模拟通信快照":"通信快照",lookup(s.protocol)->name,s.address);
    label(p,24,37,366,buf,ink,&hc18);
    bool waiting=v.status==Status::waiting;
    if(!waiting) {
        snapshot.age=label(p,397,37,169,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
        snapshot.state=label(p,580,37,194,"",muted,&hc20);
    }
    snprintf(buf,sizeof(buf),"RS485    %lu bps    8N1      /      功能码 %02u      /      起始寄存器 %u    共 %u 个",
        (unsigned long)snapshot.baud,function_code(s.protocol),lookup(s.protocol)->first,register_count(s.protocol));
    label(p,24,86,750,buf,muted,&hc16);
    if(waiting) label(p,24,222,745,"尚无轮询记录",muted,&hc18,LV_TEXT_ALIGN_CENTER);
    else {
        auto b=box(p,24,119,752,226,bg,12);
        label(b,18,34,98,"请求",sky);
        hex_dump(b,34,r.tx,8);
        box(b,16,65,720,1,rule);
        label(b,18,99,98,"应答",sky);
        if(v.mode_observed) {
            snprintf(buf,sizeof(buf),"08  测量模式  %s   /   0x%04X",
                v.mode==0?"pH":v.mode==1?"ORP":"未知",v.mode);
            label(b,18,192,331,buf,v.mode?danger:muted,&hc16);
            snprintf(buf,sizeof(buf),"07  报警原码  0x%04X",v.warning);
            label(b,360,192,369,buf,v.warning?danger:muted,&hc16);
        }
        auto prior=snapshot.quality.alarm(v,s,v.ms);
        if(prior.last && !prior.code) {
            snprintf(buf,sizeof(buf),"上次非零报警码  0x%04X   ·   快照前 %lld 秒",unsigned(prior.last),(long long)(prior.last_age_ms/1000));
            label(b,18,r.size>32?203:158,693,buf,ink,&hc16);
        }
        if(auto ext=instrument(s.protocol); ext && !r.transport_error && r.size<=sizeof r.rx &&
           v.status==Status::valid && !prior.last) {
            const auto decoded=decode(s,r.rx,r.size,v.ms);
            if(decoded.status==Status::valid) {
                int shown=0;
                for(int i=0;i<ext->map.count;i++) if(s.selected&(1<<i)) {
                    if(!isfinite(decoded.values[i]) || decoded.values[i]!=v.values[i]) continue;
                    const auto &field=ext->fields[i];
                    int x=18+(shown%2)*362,y=168+(shown/2)*34;
                    char value[24];protocol_number(value,decoded.values[i]);
                    label(b,x,y,82,field.title,muted,&hc16);
                    snprintf(buf,sizeof buf,"%s %s",value,field.unit);
                    label(b,x+86,y,274,buf,ink,&hc16);
                    ++shown;
                }
                if(shown) box(b,16,148,720,1,rule);
            }
        }
        if(r.size) hex_dump(b,99,r.rx,r.size);
        else label(b,128,99,589,r.transport_error?"串口故障，未获得完整报文":"未收到数据",muted);
        snprintf(buf,sizeof(buf),"收到 %u 字节     /     轮询耗时 %lu ms",r.size,(unsigned long)r.duration);
        label(p,24,374,485,buf,muted,&hc16);
        snapshot.update=label(p,522,374,251,"",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    }
    if(parameter(s.protocol,0)) key(p,24,404,145,"读仪表参数",field_open,false,sky);
    key(p,179,404,145,"通信统计",wire_stats,false,sky);
    key(p,334,404,125,"协议定义",book_packet,false,sky);
    key(p,469,404,144,"取最新快照",wire_refresh,false,sky);
    key(p,623,404,153,"返回",wire_close,true);
}
