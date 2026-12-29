enum {scan_start=710,scan_close,scan_stop,scan_previous,scan_more,read_start,
      scan_run,scan_first,scan_last,scan_edit,found_id=720,scan_digit=728,scan_erase=738,scan_reset=739,
      scan_small=746,scan_all,scan_speed};
static_assert(scan_digit+10==scan_erase && scan_run<found_id && found_id+8==scan_digit);
enum {change_begin=740,change_back,change_confirm,change_write,change_done,change_erase,change_check=749,change_numeric=750};
enum class AddressRead { ordinary,retry,target };
static AddressRead read_path;
static uint32_t confirmation_shown,trial_shown,trial_version;
static bool waiting_trial;
static bool pending_address(const Sensor &s) {
    auto &p=live->probe;
    return st.from_scan && !p.busy && p.change==Change::uncertain && p.request.addressing() &&
        p.request.sensor.protocol==s.protocol && p.request.sensor.address==s.address &&
        p.request.sensor.selected==s.selected && p.request.baud==st.draft.baud;
}
static int destination;
static const char *address_message;
static ProbeRequest inspect;
static int scanning,scan_offset;
static uint32_t last_probe;
static lv_obj_t *modal(lv_obj_t *,int,int);
#include "catalog_view.inc"
static lv_obj_t *scan_status;
struct ScanRange {
    int from=1,to=16;
    uint32_t rate=0;
    bool picking=false,editing=false;
    bool end=true,replace=true;
    const char *error=nullptr;
    bool valid() const {return from>0 && from<=to && to<=247;}
    void focus(bool right) {end=right;replace=true;error=nullptr;}
    void draw(lv_obj_t *root) const {
        if(picking && !count_bus()) {
            auto p=modal(root,570,294);
            label(p,24,40,488,"选择查找用的波特率    /    bps",ink,&hc20);
            for(int n=0;n<8;n++) {
                char v[16];snprintf(v,sizeof v,"%lu",(unsigned long)speeds[n]);
                key(p,22+n%4*134,84+n/4*62,122,v,scan_digit+n,rate==speeds[n]);
            }
            key(p,392,224,154,"返回",scan_speed);
            return;
        }
        auto p=modal(root,760,460);
        char b[124];
        label(p,24,39,204,"查找仪表地址",ink,&hc20);
        key(p,216,15,193,lookup(scan_protocol)?lookup(scan_protocol)->name:"通用 FC03",pick_vendor,false,sky);
        snprintf(b,sizeof b,"%lu bps",(unsigned long)rate);
        label(p,420,39,105,"J5 / J6",muted,&hc16);
        if(count_bus()) label(p,538,39,197,b,ink,&hc18,LV_TEXT_ALIGN_RIGHT);
        else key(p,538,15,197,b,scan_speed,false,sky);
        label(p,24,93,154,"起始地址",muted,&hc16);
        label(p,235,93,154,"结束地址",muted,&hc16);
        snprintf(b,sizeof b,"%d",from);
        key(p,24,116,154,from?b:"—",scan_first,!end);
        label(p,183,140,46,"至",muted,&hc16,LV_TEXT_ALIGN_CENTER);
        snprintf(b,sizeof b,"%d",to);
        key(p,235,116,154,to?b:"—",scan_last,end);
        key(p,24,191,174,"1 – 16",scan_small,false,sky);
        key(p,211,191,178,"全部 1 – 247",scan_all,false,sky);
        if(valid()) {
            snprintf(b,sizeof b,"查找 %d 个地址",to-from+1);
            label(p,24,290,371,b,ink,&hc20);
            label(p,24,328,376,count_bus()?"新仪表须与已接入仪表使用相同速率":"J5 与 J6 共用总线，查找不修改配置",muted,&hc16);
        } else {
            const char *why=from>247 || to>247 || !from || !to?"地址范围为 1 至 247":"结束地址不能小于起始地址";
            label(p,24,290,374,why,danger);
        }
        for(int n=1;n<=9;n++) {
            snprintf(b,sizeof b,"%d",n);
            key(p,420+(n-1)%3*108,85+(n-1)/3*65,99,b,scan_digit+n);
        }
        key(p,420,280,99,"清空",scan_reset);
        key(p,528,280,99,"0",scan_digit);
        key(p,636,280,99,"退格",scan_erase);
        if(error) label(p,24,408,376,error,danger,&hc16);
        key(p,420,385,138,"取消",scan_close);
        if(valid()) key(p,571,385,164,"开始查找",scan_run,true);
        else label(p,571,409,164,"开始查找",0x868686,&hc18,LV_TEXT_ALIGN_CENTER);
    }
    void press(int id) {
        error=nullptr;
        if(picking) {
            if(id>=scan_digit && id<scan_digit+8 && !count_bus()) rate=speeds[id-scan_digit];
            picking=false;return;
        }
        if(id==scan_speed && !count_bus()) {picking=true;return;}
        if(id==scan_first || id==scan_last) {focus(id==scan_last);return;}
        if(id==scan_small || id==scan_all) {from=1;to=id==scan_small?16:247;focus(true);return;}
        if(id==scan_close) {scanning=editing?1:0;return;}
        if(id==scan_run && valid()) {
            Probe q{ProbeMode::scan,{},rate};
            q.sensor.protocol=scan_protocol;
            q.first=uint16_t(from);q.last=uint16_t(to);
            if(inspect(q)) {scanning=1;scan_offset=0;last_probe=UINT32_MAX;}
            else error="总线忙，请稍后重试";
            return;
        }
        auto &field=end?to:from;
        if(id==scan_erase) field/=10;
        if(id==scan_reset) field=0;
        if(id>=scan_digit && id<scan_digit+10 && (field<100 || replace)) {
            field=(replace?0:field)*10+id-scan_digit;
        }
        replace=false;
    }
};
static ScanRange scan_range{};
static bool reviewed_trial(const Display &d,const Sensor &s) {
    if(!d.probe.matches(s,st.draft.baud,d.now)) return false;
    return !rebound(d.config.sensors[st.index],s) ||
           (st.read_seen && st.seen_version==d.probe.version);
}
static bool trial_ready() {
    return st.tab==1 && st.mode==1 && !live->config_fault && !st.needs_model &&
        live->probe.matches(st.draft.sensors[st.index],st.draft.baud,live->now) &&
        validate(st.draft)==Error::ok;
}
static void show_probe(lv_obj_t *root) {
    if(scanning==6) {scan_range.draw(root);return;}
    auto &r=live->probe;
    char buf[148];
    if(scanning>=3) {
        auto &s=st.draft.sensors[st.index];
        auto p=modal(root,718,416);
        snprintf(buf,sizeof(buf),"%s改址   /   %s   ·   %lu bps",live->simulated?"模拟":"仪表",lookup(s.protocol)->name,(unsigned long)st.draft.baud);
        label(p,23,42,645,buf,ink,&hc20);
        if(scanning==3) {
            snprintf(buf,sizeof(buf),"原地址    %u",s.address);
            label(p,24,114,224,buf);
            snprintf(buf,sizeof(buf),"新地址    %d",destination);
            label(p,24,164,228,destination?buf:"新地址    1–247",sky,&hc20);
            for(int i=0;i<9;i++) {
                char digit[2]={char('1'+i),0};
                key(p,344+117*(i%3),88+58*(i/3),109,digit,change_numeric+i+1);
            }
            key(p,344,262,109,"退格",change_erase);
            key(p,461,262,109,"0",change_numeric);
            key(p,578,262,109,"下一步",change_confirm,true);
            if(address_message) label(p,26,234,306,address_message,danger,&hc16);
            key(p,25,341,165,"取消",scan_close);
        } else {
            snprintf(buf,sizeof(buf),"原地址 %u    →    新地址 %d",s.address,destination);
            label(p,23,115,674,buf,sky,&hc20);
            if(scanning==4 && address_message) {
                label(p,24,181,669,address_message,danger,&hc20);
                snprintf(buf,sizeof buf,"先读原地址 %u，核对后再确认改为 %d。",s.address,destination);
                label(p,24,232,669,buf,ink);
                snprintf(buf,sizeof buf,"重新试读 %u 号",s.address);
                key(p,248,341,232,buf,read_start,true);
                key(p,520,341,169,"返回",change_back);
            } else if(scanning==4) {
                label(p,24,181,671,live->simulated?"模拟改址   ·   不连接现场仪表":"请确认 J5 / J6 共用总线上只有这台仪表",ink);
                label(p,24,226,671,live->simulated?"实机改址时，J5 / J6 共用总线只能接这一台仪表":"同址仪表可能被同时修改。写入后无法一键撤销。",danger,&hc18);
                key(p,26,341,268,live->simulated?"确认模拟改址":"确认单台并写入",change_write,false,danger);
                key(p,520,341,169,"返回",change_back);
            } else if(r.busy || !r.request.addressing()) {
                label(p,24,206,628,r.request.mode==ProbeMode::recheck?"正在复查新旧地址":"正在检查地址并回读，请勿断电",ink);
            } else {
                auto result=r.change;
                bool ok=result==Change::verified || result==Change::observed;
                if(ok) {
                    label(p,24,181,667,result==Change::verified?"新地址回读通过":
                          r.request.mode==ProbeMode::recheck?"复查仅新地址应答":"未收到写入回显，仅新地址应答",
                          result==Change::verified?sky:r.request.mode==ProbeMode::recheck?ink:danger,&hc20);
                    snprintf(buf,sizeof buf,live->simulated?"%d 号仪表尚未保存。请先核对模拟读数。":"%d 号仪表尚未保存。请先试读并核对表头读数。",destination);
                    label(p,24,232,666,buf);
                    snprintf(buf,sizeof buf,"试读 %d 号仪表",destination);
                    key(p,248,341,232,buf,change_done,true);
                } else if(result==Change::uncertain) {
                    label(p,24,181,668,"改址结果未确认",danger,&hc20);
                    label(p,24,232,668,r.crowded?"采样繁忙，请稍后复查":live->simulated?"复查只读取两个地址，不会再次写入。":"请检查接线，再复查新旧地址。复查不会写入。");
                    key(p,248,341,232,"复查新旧地址",change_check,true);
                } else {
                    label(p,24,181,668,r.crowded?"采样繁忙，未写入地址":result==Change::occupied?"目标有应答或线路异常，未写入":
                        result==Change::source?"原地址无法核实，未写入":"未写入，请检查通信",danger,&hc20);
                    if(!r.crowded && result==Change::occupied) label(p,24,232,668,"请先核对线路和地址，再选择空闲地址。");
                    if(result==Change::source) label(p,24,232,668,"请核对仪表型号、地址和波特率。");
                }
                if(address_message) label(p,24,285,664,address_message,danger,&hc16);
                key(p,520,341,169,result==Change::uncertain?"稍后复查":"返回编辑",scan_close,!ok && result!=Change::uncertain);
            }
        }
        return;
    }
    if(scanning==2) {
        auto &s=st.draft.sensors[st.index];auto m=lookup(s.protocol);
        const bool changed=rebound(live->config.sensors[st.index],s);
        const int selected=__builtin_popcount(s.selected);
        const bool grid=changed && !instrument(s.protocol) && selected>1;
        int extra=instrument(s.protocol) && m->count>2?28*(m->count-2):grid && selected>4?24:0;
        auto p=modal(root,592,300+extra);
        snprintf(buf,sizeof(buf),"%s试读    %s    地址 %u    %lu bps",live->simulated?"模拟":"",m->name,s.address,(unsigned long)st.draft.baud);
        label(p,23,38,544,buf,ink,&hc20);
        snprintf(buf,sizeof buf,"%s    /    %s",vendor_of(s.protocol),model_of(s.protocol));
        label(p,23,72,544,buf,muted,&hc16);
        auto &v=r.result;
        const bool pending=r.busy || r.request.mode!=ProbeMode::read || (waiting_trial && trial_version==r.version);
        if(!pending && waiting_trial) {waiting_trial=false;trial_shown=lv_tick_get();}
        if(pending) label(p,23,117,532,"等待读取",muted);
        else if(r.crowded) label(p,23,117,532,"采样繁忙，未试读，请稍后重试",danger);
        else if(v.status==Status::valid) {
            const bool active=r.matches(s,st.draft.baud,live->now);
            if(active) {st.read_seen=true;st.seen_version=r.version;}
            const auto tint=active?sky:muted;
            if(instrument(s.protocol) || grid) {
                int pos=0;
                for(int k=0;k<m->count;k++) {
                    if(changed && !(s.selected&(1u<<k))) continue;
                    char number[24];
                    if(grid && isfinite(v.values[k])) {
                        char value[44];
                        reading(value,sizeof value,v.values[k],m->field[k].unit,s.protocol==Protocol::corrosion && k==0);
                        snprintf(buf,sizeof buf,"%s  %s",m->field[k].title,value);
                    } else {
                        if(isfinite(v.values[k])) protocol_number(number,v.values[k]);
                        else strcpy(number,"无效");
                        snprintf(buf,sizeof buf,"%s  %s %s",m->field[k].title,number,m->field[k].unit);
                    }
                    label(p,23+(grid?pos%2*275:0),104+(grid?pos/2:pos)*28,grid?268:541,buf,tint,&hc16);
                    ++pos;
                }
            } else {
                int k=0;
                while(k+1<m->count && !(s.selected&(1u<<k))) ++k;
                if(changed) {
                    char value[44];
                    reading(value,sizeof value,v.values[k],m->field[k].unit,s.protocol==Protocol::corrosion && k==0);
                    snprintf(buf,sizeof buf,"%s    %s",m->field[k].title,value);
                } else snprintf(buf,sizeof(buf),"%s    %.6g %s",m->field[k].title,double(v.values[k]),m->field[k].unit);
                label(p,23,116,544,buf,tint,&hc20);
            }
            if(!lookup(live->config.sensors[st.index].protocol)) {
                bool can_save=trial_ready();
                if(read_path==AddressRead::retry) {
                    snprintf(buf,sizeof buf,active?"原地址 %u 有应答，尚未改为 %d。":"试读已过期，%u 号尚未改为 %d。",s.address,destination);
                    label(p,23,167+extra,541,address_message?address_message:buf,address_message || !active?danger:ink);
                    key(p,23,227+extra,184,active?"继续核对改址":"重新试读",active?int(change_confirm):int(read_start),true);
                    key(p,236,227+extra,150,"返回编辑",scan_close);
                    return;
                }
                label(p,23,167+extra,541,!active?"试读已过期，请重新试读":can_save?
                     read_path==AddressRead::target?(live->simulated?"新地址试读通过，请核对模拟读数后保存":"新地址试读通过，请核对表头读数后保存"):
                     (live->simulated?"请核对型号和模拟读数":"有应答也需核对仪表型号和表头读数"):"已收到应答，请返回检查配置",can_save?muted:danger,&hc16);
                if(!active) key(p,23,227+extra,171,"重新试读",read_start,false,sky);
                else if(unsigned(s.protocol)<=3 && read_path!=AddressRead::target) key(p,23,227+extra,171,"更改仪表地址",change_begin,false,muted);
                key(p,217,227+extra,158,"返回编辑",scan_close);
                snprintf(buf,sizeof buf,"保存 %u 号仪表",s.address);
                key(p,398,227+extra,172,buf,can_save?save:0,can_save,muted);
                return;
            }
            const bool expired=changed && !active;
            const char *message=changed && selected<m->count?(live->simulated?"仅显示已选采样参数，核对模拟读数后返回保存":"仅显示已选采样参数，核对表头读数后返回保存"):
                changed?(live->simulated?"核对型号和模拟读数后，返回编辑保存":"核对型号和表头读数后，返回编辑保存"):
                (live->simulated?"模拟读数，请与仪表型号和表头读数核对":"有应答也需核对仪表型号和表头读数");
            label(p,23,167+extra,541,expired?"试读已过期，请重新试读":message,expired?danger:muted,&hc16);
        } else {
            if(v.status==Status::exception) snprintf(buf,sizeof(buf),"仪表异常码 %02X",v.exception);
            else snprintf(buf,sizeof(buf),"%s",describe(v.status));
            label(p,23,116,528,buf,danger,&hc20);
            label(p,23,168,532,v.mode_observed?"请核对仪表的测量模式，需要 pH 模式":
                  live->simulated?"请核对模拟仪表的地址、型号和波特率":"请检查型号、波特率、地址和接线",muted,&hc16);
        }
        const bool retry=!pending && (read_path!=AddressRead::ordinary ||
            (rebound(live->config.sensors[st.index],s) && !r.matches(s,st.draft.baud,live->now)));
        if(retry) {
            snprintf(buf,sizeof buf,"重新试读 %u 号",s.address);
            key(p,23,227+extra,180,buf,read_start,true);
            if(address_message) label(p,23,202+extra,541,address_message,danger,&hc16);
        }
        key(p,398,227+extra,172,pending?"取消试读":"返回编辑",scan_close,!pending && !retry);
        return;
    }
    auto p=modal(root,748,460);
    label(p,23,39,394,live->simulated?"查找模拟仪表":"查找 RS485 地址",ink,&hc20);
    scan_status=label(p,345,39,373,"",sky,&hc16,LV_TEXT_ALIGN_RIGHT);
    snprintf(buf,sizeof(buf),"地址 %u 至 %u    ·    %lu bps",
        r.request.first,r.request.last,(unsigned long)r.request.baud);
    label(p,24,88,699,buf,muted,&hc16);
    for(int i=0;i<8 && scan_offset+i<r.count;i++) {
        int a=r.found[scan_offset+i];
        bool exists=false;
        for(auto &s:live->config.sensors) if(lookup(s.protocol) && s.address==a) exists=true;
        snprintf(buf,sizeof(buf),"地址 %d     %s",a,exists?"已配置":r.busy?"有应答":"添加");
        int x=24+(i%2)*355,y=126+(i/2)*59;
        if(exists || r.busy) label(p,x,y+24,342,buf,exists?muted:ink,&hc18,LV_TEXT_ALIGN_CENTER);
        else key(p,x,y,342,buf,found_id+i,false,sky);
    }
    if(!r.count) {
        bool incomplete=r.checked<r.request.span();
        const char *msg=r.busy?"正在查找":r.crowded?"采样繁忙，请稍后重新查找":
            r.result.status==Status::io?"串口不可用":incomplete?"已停止查找":"没有收到应答";
        label(p,24,221,676,msg,r.busy || (incomplete && !r.crowded && r.result.status!=Status::io)?muted:danger);
    }
    if(!r.busy && !r.count && r.checked==r.request.span())
        label(p,24,266,690,live->simulated?"请核对模拟仪表的地址范围和速率":
              count_bus()?"请核对地址范围、接线和仪表速率，J5 与 J6 共用总线":"请核对接线，尝试其他波特率或扩大地址范围",muted,&hc16);
    if(r.count>1 && !r.busy) label(p,307,88,410,"无法确认地址时，请逐台接入查找",muted,&hc16,LV_TEXT_ALIGN_RIGHT);
    if(scan_offset) key(p,24,391,112,"上一页",scan_previous);
    if(scan_offset+8<r.count) key(p,145,391,112,"下一页",scan_more);
    if(r.busy) key(p,265,391,146,"停止并看结果",scan_stop,false,sky);
    else key(p,419,391,142,"修改查找条件",scan_edit,false,sky);
    key(p,567,391,155,r.busy?"停止并关闭":"关闭",scan_close);
}
static void refresh_probe() {
    if(scanning!=1 || !scan_status) return;
    const auto &r=live->probe;
    char buf[88];
    bool fault=r.crowded || r.result.status==Status::io;
    const char *state=r.busy?"查找中":r.crowded?"采样繁忙":fault?"串口异常":r.checked==r.request.span()?"已完成":"已停止";
    snprintf(buf,sizeof(buf),"%s  %u / %u    应答 %u",state,r.checked,r.request.span(),r.count);
    text(scan_status,buf,fault?danger:sky);
}
static void probe_action(int id) {
    if(!inspect) return;
    if(scanning==6) {scan_range.press(id);return;}
    if(id==scan_start || id==scan_edit) {
        scan_range.editing=id==scan_edit;
        if(!scan_range.editing) scan_protocol=Protocol::none;
        if(scan_range.editing) {
            scan_range.from=live->probe.request.first;
            scan_range.to=live->probe.request.last;
        }
        scan_range.rate=scan_range.editing && !count_bus()?live->probe.request.baud:live->config.baud;
        scan_range.picking=false;scan_range.focus(true);scanning=6;return;
    }
    if(id>=change_begin) {
        address_message=nullptr;
        if(id==change_begin) {destination=0;scanning=3;return;}
        if(id==change_back) {scanning=3;return;}
        if(id==change_erase) {destination/=10;return;}
        if(id>=change_numeric && id<change_numeric+10) {
            if(destination<100) destination=destination*10+id-change_numeric;
            return;
        }
        auto &s=st.draft.sensors[st.index];
        if(!scanning && id==change_check && pending_address(s)) {
            destination=live->probe.request.destination;scanning=5;last_probe=UINT32_MAX;
        }
        if(id==change_done || id==change_check) {
            if(scanning!=5 || live->probe.busy || !live->probe.request.addressing()) return;
            auto status=live->probe.change;
            auto q=live->probe.request;
            if(id==change_check && status==Change::uncertain) {
                q.mode=ProbeMode::recheck;
                if(!inspect(q)) address_message="总线忙，请稍后重试";
                last_probe=UINT32_MAX;
            } else if(id==change_done && (status==Change::verified || status==Change::observed)) {
                auto target=q.sensor;target.address=q.destination;
                if(!inspect({ProbeMode::read,target,q.baud})) {address_message="总线忙，请稍后重试";return;}
                trial_version=live->probe.version;waiting_trial=true;s=target;read_path=AddressRead::target;
                st.from_scan=true;scanning=2;last_probe=UINT32_MAX;
            }
            return;
        }
        if(destination<=0 || destination>247) {address_message="地址范围 1–247";return;}
        if(destination==s.address) {address_message="新旧地址必须不同";return;}
        Probe q{ProbeMode::assign,s,st.draft.baud,uint8_t(destination)};
        if(!allow_address(q,live->config)) {
            address_message="地址已配置或计划未停用";return;
        }
        if(id==change_confirm) {scanning=4;confirmation_shown=lv_tick_get();return;}
        if(id==change_write && scanning==4 && lv_tick_elaps(confirmation_shown)>=340) {
            if(inspect(q)) {st.from_scan=true;scanning=5;last_probe=UINT32_MAX;}
            else address_message=live->probe.recent(live->now)?"改址未开始，请重新试读":"试读已过期，未写入";
        }
        return;
    }
    if(id==read_start) {
        st.read_seen=false;
        Probe q{ProbeMode::read,st.draft.sensors[st.index],st.draft.baud};
        if(inspect(q)) {
            if(scanning!=2) read_path=scanning==4?AddressRead::retry:AddressRead::ordinary;
            trial_version=live->probe.version;waiting_trial=true;last_probe=UINT32_MAX;
            address_message=nullptr;scanning=2;scan_offset=0;
        } else if(scanning==4 || scanning==2) address_message="总线忙，请稍后重新试读";
        else st.message="总线忙，请稍后重试";
        return;
    }
    if(live->probe.busy && id>=found_id && id<found_id+8) return;
    if(id==scan_more) {scan_offset+=8;return;}
    if(id==scan_previous) {scan_offset-=8;return;}
    // A late reply may arrive before the next display refresh. Cancelling
    // while waiting must not turn that unseen reply into an approval.
    if(scanning==2 && id==scan_close && !waiting_trial && !live->probe.busy &&
       st.read_seen && st.seen_version==live->probe.version) {scanning=0;return;}
    if(!inspect({})) return;
    if(scanning==5 && (live->probe.change==Change::verified || live->probe.change==Change::observed)) {
        st.draft.sensors[st.index].address=uint8_t(destination);
        st.from_scan=true;
    }
    if(id==scan_stop) return;
    scanning=0;
    if(id>=found_id && id<found_id+8) {
        st.draft=live->config;
        st.draft.baud=live->probe.request.baud;
        int i=0;
        while(i<slots && lookup(st.draft.sensors[i].protocol)) ++i;
        if(i>=slots) {st.message="最多接入 8 台仪表";return;}
        st.draft.sensors[i]={Protocol::ec,live->probe.found[scan_offset+id-found_id],31,0,3,10};
        st.period_revision=live->config_revision;
        st.index=i;st.mode=1;
        if(lookup(scan_protocol)) {
            auto &sensor=st.draft.sensors[i];sensor.protocol=scan_protocol;
            sensor.selected=uint8_t((1u<<lookup(scan_protocol)->count)-1);
        }
        st.needs_model=!lookup(scan_protocol);st.from_scan=true;st.adjusted=false;
    }
}
