#pragma once
#include "core.hpp"
namespace hc {
enum class ProbeMode : uint8_t { cancel,scan,read,assign,parameter,recheck };
struct Probe {
    ProbeMode mode;
    Sensor sensor;
    uint32_t baud;
    uint8_t destination=0;
    uint16_t reg=0;
    uint16_t first=1,last=247; // Inclusive. Relevant only to scan requests.
    bool span_valid() const {return first>=1 && first<=last && last<=247;}
    unsigned span() const {return span_valid()?last-first+1u:0u;}
    bool addressing() const {return mode==ProbeMode::assign || mode==ProbeMode::recheck;}
};
enum class Change : uint8_t { none,blocked,source,occupied,uncertain,verified,expired,delayed,observed };
// One RTU request at a time. Return 0 only for silence, -1 on transport failure.
using Exchange=int (*)(const uint8_t (&)[8],uint8_t (&)[64],uint32_t,void *);
// expired/delayed/residue refuse before handing ANY FC06 bytes to TX.
// After TX, lost replies remain uncertain and confirmation reads may finish late.
int64_t address_preflight();
struct AddressWindow {
    int64_t sample_ms,begin_ms;
    static constexpr int expired=-2,delayed=-3,residue=-4,tx_busy=-5;
    static constexpr int64_t trial_ms=60000;
    int64_t preflight=address_preflight();
    int gate(int64_t now) const {
        if(sample_ms<0 || begin_ms<sample_ms || now<begin_ms || now-sample_ms>trial_ms) return expired;
        return now-begin_ms>preflight ? delayed : 0;
    }
};
using AddressExchange=int (*)(const uint8_t (&)[8],uint8_t (&)[64],uint32_t,void *,const AddressWindow &);
Change change_address(const Probe &,AddressExchange,void *,AddressWindow);
bool allow_scan(const Probe &,const Config &);
inline bool allow_trial(const Probe &p,const Config &cfg) {
    if(p.mode!=ProbeMode::read) return false;
    if(p.baud!=cfg.baud) for(const auto &r:cfg.rules) if(r.enabled && r.count) return false;
    return true;
}
bool allow_address(const Probe &,const Config &);
struct Field {
    uint16_t reg;
    const char *title,*unit;
    bool integer=false;
};
struct Reading {
    Status status;
    uint8_t exception;
    float value;
    Telegram frame;
    int64_t ms;
};
const Field *parameter(Protocol,int index);
const Field *field_at(Protocol,uint16_t reg);
bool registered(const Probe &,const Config &);
Reading read_parameter(const Probe &,Exchange,void *);
struct Discovery {
    Reading parameter_result;
    int64_t queued;
    bool reserve(const Poller &,int64_t now);
    void complete(const Reading &,int64_t now);
    Change change;
    Probe request;
    uint16_t cursor,count,checked;
    bool crowded;
    uint8_t found[247];
    Sample result;
    bool busy;
    uint32_t version;
    bool recent(int64_t now) const {
        return result.status==Status::valid && result.ms>=0 && now>=result.ms && now-result.ms<=AddressWindow::trial_ms;
    }
    bool matches(const Sensor &s,uint32_t baud,int64_t now) const {
        return !busy && request.mode==ProbeMode::read && request.baud==baud && recent(now) &&
            s.address==request.sensor.address && s.protocol==request.sensor.protocol && s.selected==request.sensor.selected;
    }
    bool start(const Probe &q,int64_t now=-1);
    void record(const Sample &s);
    void finish(Change value);
};
using ProbeRequest=bool(*)(const Probe &);
}
