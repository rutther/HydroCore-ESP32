// Single-shot reads of documented settings, never included in measurement data.
// Addresses are zero-based protocol addresses. Keep in sync with protocols/lanchang_*.json.
static constexpr Field ec_fields[]={
    {10,"电极常数",""},{12,"温补系数",""},{14,"手动温度设定值","°C"},{16,"温度偏移","°C"},
    {18,"波特率","bps"},{20,"从机地址",""},{22,"滤波时长","s"},{26,"补偿模式",""},
    {28,"传感器型号",""},{32,"电流高点","mA"}
};
static constexpr Field ph_fields[]={
    {7,"报警原码","",true},{8,"测量模式","",true},{25,"从机地址","",true},{26,"波特率编码","",true},
    {10,"测量上限",""},{12,"测量下限",""},{14,"温度上限","°C"},{16,"温度下限","°C"},
    {18,"测量偏移",""},{20,"温度偏移","°C"},{48,"ORP 偏移","mV"},{58,"手动温度设定值","°C"},
    {22,"阻尼系数","",true},{52,"斜率校正",""},{54,"标准液 1","",true},{56,"标准液 2","",true}
};
static constexpr Field corrosion_fields[]={
    {6,"腐蚀率系数",""},{8,"偏移量",""},{18,"波特率","bps",true},
    {20,"从机地址",""},{32,"4-20mA 高点",""}
};
const Field *parameter(Protocol p,int index) {
    if(index<0) return nullptr;
    switch(p) {
    case Protocol::ec:return size_t(index)<sizeof(ec_fields)/sizeof(Field)?ec_fields+index:nullptr;
    case Protocol::ph:return size_t(index)<sizeof(ph_fields)/sizeof(Field)?ph_fields+index:nullptr;
    case Protocol::corrosion:return size_t(index)<sizeof(corrosion_fields)/sizeof(Field)?corrosion_fields+index:nullptr;
    default:return nullptr;
    }
}
const Field *field_at(Protocol p,uint16_t reg) {
    for(int i=0;auto f=parameter(p,i);i++) if(f->reg==reg) return f;
    return nullptr;
}
bool registered(const Probe &p,const Config &cfg) {
    if(p.mode!=ProbeMode::parameter || p.baud!=cfg.baud || !field_at(p.sensor.protocol,p.reg)) return false;
    for(auto &s:cfg.sensors) if(s.address==p.sensor.address && s.protocol==p.sensor.protocol) return true;
    return false;
}
static bool parameter_ok(const Probe &p) {
    if(p.mode!=ProbeMode::parameter || p.destination || !field_at(p.sensor.protocol,p.reg)) return false;
    Config c=defaults();c.baud=p.baud;c.sensors[0]=p.sensor;
    return validate(c)==Error::ok;
}
Reading read_parameter(const Probe &p,Exchange send,void *ctx) {
    Reading r{};r.status=Status::io;
    if(!send || !parameter_ok(p)) return r;
    const auto f=field_at(p.sensor.protocol,p.reg);
    auto &q=r.frame.tx;auto &b=r.frame.rx;
    q[0]=p.sensor.address;q[1]=3;q[2]=uint8_t(p.reg>>8);q[3]=uint8_t(p.reg);
    q[5]=f->integer?1:2;
    auto check=crc(q,6);q[6]=uint8_t(check);q[7]=uint8_t(check>>8);
    int n=send(q,b,p.baud,ctx);
    r.frame.finish(n,0);
    if(r.frame.transport_error) return r;
    if(!n) r.status=Status::timeout;
    else if(n<5) r.status=Status::malformed;
    else if(crc(b,n)) r.status=Status::bad_crc;
    else if(b[0]!=q[0]) r.status=Status::wrong_slave;
    else if(b[1]==0x83 && n==5) {r.status=Status::exception;r.exception=b[2];}
    else if(b[1]!=3 || b[2]!=2*q[5] || n!=5+b[2]) r.status=Status::malformed;
    else {
        if(f->integer) r.value=float(b[3]*256+b[4]);
        else {
            uint32_t bits=uint32_t(b[5])<<24 | uint32_t(b[6])<<16 | uint32_t(b[3])<<8 | b[4];
            memcpy(&r.value,&bits,4);
        }
        r.status=isfinite(r.value)?Status::valid:Status::nonfinite;
    }
    return r;
}
void Discovery::complete(const Reading &r,int64_t now) {
    if(!busy || request.mode!=ProbeMode::parameter) return;
    parameter_result=r;parameter_result.ms=now;
    busy=false;++version;
}
bool Discovery::reserve(const Poller &poller,int64_t now) {
    if(!busy) return false;
    if(request.addressing()) {
        const bool verify=request.mode==ProbeMode::recheck;
        const int64_t before=address_preflight();
        // After writing: target register, old register + FC04 + known
        // patterns, then target measurement. No FC06 during a recheck.
        const int64_t after=before-2*800;
        const int64_t budget=verify?after:before+800+400+after;
        if(queued<0 || now<queued || (!verify && !recent(now)) || !allow_address(request,poller.config()) ||
           now>INT64_MAX-budget || now-queued>=5000) {
            crowded=queued>=0 && now>=queued && now-queued>=5000 && (verify || recent(now));
            finish(verify?Change::uncertain:recent(now)?Change::blocked:Change::expired);
            return false;
        }
        return poller.due(now+budget)<0;
    }
    bool field=request.mode==ProbeMode::parameter;
    if(queued<0) queued=now;
    if(now<0 || now>INT64_MAX-800 || now<queued || now-queued>=5000 || (field && !registered(request,poller.config()))) {
        if(field) {
            Reading expired{};expired.status=Status::stale;complete(expired,now);
        } else {
            busy=false;crowded=true;result={};result.status=Status::stale;++version;
        }
        return false;
    }
    // Allow for silence before and after the frame, UART TX and the 500 ms receive budget.
    return poller.due(now+800)<0;
}
