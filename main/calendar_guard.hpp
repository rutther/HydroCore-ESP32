#pragma once
#include "core.hpp"

namespace hc {
// A durable upper bound on UTC appointments. The one-use grant never goes to flash.
// Pure Engine rehearsals have no permanent state; every App supplies a real gate.
enum class CalendarStep:uint8_t { closed, allow, fault };
class CalendarGuard {
    static constexpr int64_t end=4102444800000LL/60000;
    int64_t highest=-1,previous=-1,request=-1,grant=-1;
    // Session-only high water, including paused and inhibited observations.
    // A clock correction cannot make an elapsed minute eligible again.
    int32_t observed=-1;
    bool failed=true,revoked=false;
public:
    static bool valid(int64_t minute) {return minute>=1704067200000LL/60000 && minute<end;}
    static uint64_t encode(int64_t m) {
        return (uint64_t(uint32_t(m))<<32) | uint32_t(~uint32_t(m));
    }
    void restore(uint64_t a,uint64_t b,bool io_ok) {
        *this=CalendarGuard{};
        if(!io_ok) return;
        uint64_t copies[2]={a,b};
        for(auto word:copies) if(word) {
            int64_t minute=word>>32;
            if(!valid(minute) || word!=encode(minute)) return;
            if(minute>highest) highest=minute;
        }
        failed=false;
    }
    bool faulted() const {return failed;}
    int64_t pending() const {return request;}
    // A stop may fall entirely between scheduler observations. Keep the
    // outstanding write for durability, but revoke its one-use launch grant.
    void withdraw() {
        previous=grant=-1;
        if(request>=0) revoked=true;
    }
    int64_t unavailable_through() const {
        auto sealed=revoked && request>highest?request:highest;
        return failed?-1:(observed>sealed?observed:sealed);
    }
    void confirm(int64_t minute,bool ok) {
        if(request!=minute || !valid(minute) || minute<=highest || !ok) {
            failed=true;grant=request=-1;return;
        }
        highest=minute;
        if(!revoked && previous==minute-1) grant=minute;
        request=-1;
        revoked=false;
    }
    CalendarStep observe(const Config &cfg,int64_t utc,bool running) {
        if(failed) return CalendarStep::fault;
        if(valid(utc) && utc>observed) observed=int32_t(utc);
        if(!running || !valid(utc) || utc<observed) {
            withdraw();
            return CalendarStep::closed;
        }
        // An outstanding write has the same continuity requirement as a
        // granted minute. A late ack after leaving and re-entering its
        // preparation minute may only advance the durable high-water mark.
        if(request>=0 && utc!=request-1) revoked=true;
        bool admit=previous==utc-1 && grant==utc;
        if(grant>=0 && grant!=utc+1) grant=-1;
        if(request<0 && utc+1>highest && utc+1<end) {
            for(auto &r:cfg.rules)
                if(r.enabled && r.trigger==Trigger::daily && r.minute==(utc+1)%1440 && scheduled_day(r,utc+1)) {
                    revoked=false;request=utc+1;
                    break;
                }
        }
        previous=utc;
        return admit?CalendarStep::allow:CalendarStep::closed;
    }
};
}
