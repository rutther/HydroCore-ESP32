#include "probe.hpp"
#include "catalog.hpp"
#include <string.h>
#include <math.h>
namespace hc {
namespace {
// Include exact measurement queries: some meters silently ignore every
// other register. Deduplicate aliases with identical wire requests.
struct Patterns {
    Protocol ids[63]{};
    unsigned count=0;
    unsigned revision=catalog?catalog->size():0;
    Patterns() {
        for(unsigned id=1;id<64;++id) {
            Protocol p=Protocol(id);
            if(id>3 && (!catalog || !catalog->get(id,revision))) continue;
            bool known=false;
            for(unsigned k=0;k<count;k++) {
                auto other=ids[k];
                if(lookup(other)->first==lookup(p)->first && register_count(other)==register_count(p) &&
                   function_code(other)==function_code(p)) {known=true;break;}
            }
            if(!known) ids[count++]=p;
        }
    }
    int64_t duration() const {return (6+count)*800;}
};
}
int64_t address_preflight() {return Patterns{}.duration();}
#include "parameter.inc"
static bool address_valid(const Probe &q) {
    if(!q.addressing() || unsigned(q.sensor.protocol)>3 || !lookup(q.sensor.protocol) || !q.destination ||
       q.destination>247 || q.destination==q.sensor.address) return false;
    auto cfg=defaults();cfg.sensors[0]=q.sensor;cfg.baud=q.baud;
    return validate(cfg)==Error::ok;
}
bool allow_scan(const Probe &q,const Config &cfg) {
    if(q.mode!=ProbeMode::scan || !q.span_valid()) return false;
    if(q.baud!=cfg.baud) for(auto &s:cfg.sensors) if(lookup(s.protocol)) return false;
    return true; // Discovery::start also validates the actual rate.
}
bool allow_address(const Probe &q,const Config &cfg) {
    if(!address_valid(q)) return false;
    for(auto &r:cfg.rules) if(r.enabled) return false;
    for(auto &s:cfg.sensors) if(lookup(s.protocol) && (s.address==q.sensor.address || s.address==q.destination)) return false;
    return true;
}
Change change_address(const Probe &q,AddressExchange exchange,void *ctx,AddressWindow window) {
    if(!address_valid(q) || !exchange) return Change::blocked;
    const bool recheck=q.mode==ProbeMode::recheck;
    if(!recheck && window.gate(window.begin_ms)) return Change::expired;
    bool ph=q.sensor.protocol==Protocol::ph;
    auto reg=uint8_t(ph?25:20);
    uint8_t req[8]{},reply[64]{};
    auto send=[&](uint8_t address,bool write) {
        req[0]=address;req[1]=write?6:3;req[2]=0;req[3]=reg;
        req[4]=0;req[5]=write?q.destination:uint8_t(ph?1:2);
        auto check=crc(req,6);req[6]=uint8_t(check);req[7]=uint8_t(check>>8);
        memset(reply,0,sizeof(reply));
        int n=exchange(req,reply,q.baud,ctx,window);
        if(n<=0) return n;
        if(n>64 || crc(reply,n) || reply[0]!=address || reply[1]!=req[1]) return -1;
        if(write) return n==8 && !memcmp(req,reply,8)?1:-1;
        if(ph) return n==7 && reply[2]==2 && reply[3]==0 && reply[4]==address?1:-1;
        if(n!=9 || reply[2]!=4) return -1;
        uint32_t bits=uint32_t(reply[5])<<24 | uint32_t(reply[6])<<16 | uint32_t(reply[3])<<8 | reply[4];
        float v;memcpy(&v,&bits,4);
        return v==float(address)?1:-1;
    };
    Patterns targets;
    if(targets.duration()>window.preflight || (catalog && catalog->broken)) return recheck?Change::uncertain:Change::blocked;
    auto silent=[&](uint8_t address) {
        if(send(address,false)!=0) return false;
        // A meter may ignore holding-register reads. Any reply to FC04,
        // including an exception or transport error, also blocks writing.
        uint8_t inputs[8]={address,4,0,0,0,1};
        auto check=crc(inputs,6);inputs[6]=uint8_t(check);inputs[7]=uint8_t(check>>8);
        if(exchange(inputs,reply,q.baud,ctx,window)!=0) return false;
        for(unsigned i=0;i<targets.count;++i) {
            Sensor test=q.sensor;test.address=address;test.protocol=targets.ids[i];
            if(!request(test,req) || exchange(req,reply,q.baud,ctx,window)!=0) return false;
        }
        return true;
    };
    bool echo=false;
    if(!recheck) {
        if(send(q.destination,false)!=0 || !silent(q.destination)) return Change::occupied;
        // EC and corrosion share the address register. Revalidate the
        // actual measurement, as close to the irreversible write as possible.
        if(send(q.sensor.address,false)!=1) return Change::source;
        if(!ph) {
            // A controller may answer a shorter subset of its measurement
            // block. Register 18 uses distinct widths and wire encodings.
            struct Bridge { AddressExchange fn;void *ctx;const AddressWindow *w; } bridge{exchange,ctx,&window};
            auto read=[](const uint8_t (&a)[8],uint8_t (&b)[64],uint32_t rate,void *opaque) {
                auto &state=*static_cast<Bridge*>(opaque);
                return state.fn(a,b,rate,state.ctx,*state.w);
            };
            auto rate=read_parameter({ProbeMode::parameter,q.sensor,q.baud,0,18},read,&bridge);
            if(rate.status!=Status::valid || rate.value!=float(q.baud)) return Change::source;
        }
        if(!request(q.sensor,req)) return Change::source;
        int bytes=exchange(req,reply,q.baud,ctx,window);
        if(bytes<=0 || bytes>64 || decode(q.sensor,reply,size_t(bytes),0).status!=Status::valid) return Change::source;
        if(catalog && catalog->size()!=targets.revision) return Change::blocked;
        const int sent=send(q.sensor.address,true);
        if(sent==AddressWindow::expired) return Change::expired;
        if(sent==AddressWindow::delayed) return Change::delayed;
        if(sent==AddressWindow::residue) return Change::occupied;
        if(sent==AddressWindow::tx_busy) return Change::uncertain;
        echo=sent==1;
    }
    // Even a missing echo can mean the meter changed. Do not repeat FC06.
    const int target=send(q.destination,false);
    const bool old_quiet=silent(q.sensor.address);
    Sensor moved=q.sensor;moved.address=q.destination;
    if(!request(moved,req)) return Change::uncertain;
    int n=exchange(req,reply,q.baud,ctx,window);
    if(target!=1 || !old_quiet || (catalog && catalog->size()!=targets.revision) || n<=0 || n>64 ||
       decode(moved,reply,size_t(n),0).status!=Status::valid) return Change::uncertain;
    return echo?Change::verified:Change::observed;
}
void Discovery::finish(Change value) {
    busy=false;change=value;++version;
}
bool Discovery::start(const Probe &q,int64_t now) {
    if(busy && request.addressing()) return false;
    if(q.mode==ProbeMode::recheck) {
        if(busy || now<0 || !request.addressing() || change!=Change::uncertain || !address_valid(q) ||
           q.sensor.address!=request.sensor.address || q.sensor.protocol!=request.sensor.protocol ||
           q.sensor.selected!=request.sensor.selected || q.baud!=request.baud || q.destination!=request.destination)
            return false;
        request=q;queued=now;busy=true;crowded=false;change=Change::none;++version;
        return true;
    }
    if(q.mode==ProbeMode::assign) {
        if(!address_valid(q) || !matches(q.sensor,q.baud,now)) return false;
        request=q;queued=now;busy=true;crowded=false;change=Change::none;++version;
        return true;
    }
    if(q.mode==ProbeMode::cancel) {
        if(request.mode==ProbeMode::read) result={};
        busy=false;++version;return true;
    }
    if(!busy && q.mode==ProbeMode::parameter && now>=0 && parameter_ok(q)) {
        queued=now;parameter_result={};request=q;busy=true;change=Change::none;
        count=0;result={};++version;return true;
    }
    if(busy || (q.mode!=ProbeMode::read && q.mode!=ProbeMode::scan)) return false;
    if(q.mode==ProbeMode::scan && q.sensor.protocol!=Protocol::none && !lookup(q.sensor.protocol)) return false;
    if(q.mode==ProbeMode::scan && !q.span_valid()) return false;
    Config cfg=defaults();cfg.baud=q.baud;
    if(q.mode==ProbeMode::read) {
        if(!lookup(q.sensor.protocol)) return false;
        cfg.sensors[0]=q.sensor;
    }
    if(validate(cfg)!=Error::ok) return false;
    ++version;
    busy=true;request=q;change=Change::none;count=checked=0;result={};queued=now;crowded=false;
    if(q.mode==ProbeMode::scan) {
        auto model=q.sensor.protocol==Protocol::none?Protocol::ec:q.sensor.protocol;
        request.sensor={model,uint8_t(request.first),uint8_t((1u<<lookup(model)->count)-1),0,3,10};
    }
    cursor=request.sensor.address;
    return true;
}
void Discovery::record(const Sample &s) {
    if(!busy || request.addressing() || request.mode==ProbeMode::parameter) return;
    ++version;
    result=s;queued=s.ms;
    if(request.mode==ProbeMode::read || s.status==Status::io) {busy=false;return;}
    ++checked;
    // A valid Modbus exception is also a response. Never infer meter model.
    if(s.status==Status::valid || s.status==Status::exception || s.status==Status::nonfinite || s.status==Status::mode || s.status==Status::orp) found[count++]=uint8_t(cursor);
    if(cursor>=request.last) {busy=false;return;}
    request.sensor.address=uint8_t(++cursor);
}
}
