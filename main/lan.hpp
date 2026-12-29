#pragma once
#include <stdint.h>
#include "time_source.hpp"
#include "core.hpp"
namespace hc {
enum class Link : uint8_t { idle,starting,online,lost,failure,suspended };
enum class WifiState:uint8_t {empty,remembered,removed,failed,damaged};
struct Network {
    Link link;
    int64_t utc_ms;
    bool synced,sharing,manual,expired;
    char ip[20],token[33];
    char ssid[33],saved_ssid[33];
    WifiState profile;
    TimeLink time;
    uint32_t generation=0;
};
using SetClock=bool(*)(int64_t);
struct Clock {
    int64_t anchor=-1,epoch=0;
    bool manual=false;
    bool discontinuity=false;
    int64_t removed_at=-1;
    int64_t schedule_minute(int64_t utc) {
        bool blocked=discontinuity;
        discontinuity=false;
        return blocked || utc<0?-1:utc/60000;
    }
    void remove_source(int64_t now=-1) { if(!manual) {anchor=-1;epoch=0;discontinuity=true;removed_at=now;} }
    bool adjust(int64_t uptime,int64_t utc,bool hand) {
        if(uptime<0 || utc<1704067200000LL || utc>=4102444800000LL) return false;
        auto predicted=date(uptime);
        if(hand || predicted<0 || uptime-anchor>=86400000LL || utc-predicted>1000 || predicted-utc>1000)
            discontinuity=true;
        anchor=uptime;epoch=utc;manual=hand;return true;
    }
    int64_t date(int64_t uptime) const {
        if(anchor<0 || uptime<anchor || uptime-anchor>=4102444800000LL-epoch) return -1;
        return epoch+(uptime-anchor);
    }
    int64_t decision_date(int64_t uptime) const {
        auto t=date(uptime);
        return t>0 && uptime-anchor<86400000LL?t:0;
    }
    TimeBasis basis(int64_t uptime) const {
        if(date(uptime)<0) return TimeBasis::unsynced;
        if(uptime-anchor>=86400000LL) return TimeBasis::estimated;
        return manual?TimeBasis::manual:TimeBasis::network;
    }
    int64_t update(Network &n,int64_t uptime) const {
        n.utc_ms=date(uptime);n.synced=n.utc_ms>=0;n.manual=manual;
        n.expired=basis(uptime)==TimeBasis::estimated;
        return n.expired?-1:n.utc_ms;
    }
};
enum class Operation : uint8_t { join,share,revoke,disconnect,remember,erase,retry_saved,time_source };
struct WifiRequest {
    Operation op;
    char ssid[33],pass[64];
    TimeSource source{};
    uint32_t generation=0;
};
using NetworkRequest=bool(*)(const WifiRequest &);
}
