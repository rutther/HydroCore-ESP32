#pragma once
#include "app.hpp"

namespace hc {
// All calls under the controller lock. Only the polling task knows when the
// final bus transaction has returned. Only the SD task may commit a restart.
class RestartDrain {
    enum class Step { idle, finishing, saving, committed };
    Step step_=Step::idle;
    int64_t requested_=0;
    RestartReceipt seen_{};

    bool current(Update &u,const Display &d,int64_t now) {
        if(step_==Step::idle) return false;
        if(step_==Step::committed) return true;
        if(now<requested_ || now-requested_>=limit_ms || !seen_.matches(d.receipt()) ||
           u.state!=Install::restarting) {
            if(u.state==Install::restarting) u.state=Install::staged;
            step_=Step::idle;
            return false;
        }
        return true;
    }
public:
    // On slow media relinquish the request, never the records. Resume polling
    // independently of the SD task, which may be stuck inside a file operation.
    static constexpr int64_t limit_ms=3000;
    bool begin(Update &u,const Display &d,Request r,const RestartReceipt &seen,int64_t now) {
        if(step_!=Step::idle || (r!=Request::restart && r!=Request::acknowledge) ||
           !d.accept_update(u,r,seen)) return false;
        requested_=now;
        seen_=d.receipt();
        step_=Step::finishing;
        u.state=Install::restarting;
        return true;
    }
    bool pause_poll(Update &u,App &app,int64_t now,Flush flush,void *ctx) {
        if(!current(u,app.screen(),now)) return false;
        if(step_==Step::finishing) {
            // Same-ms reply? Keep the end exclusive and try on the next tick.
            if(!app.close_archive(now,flush,ctx)) return true;
            step_=Step::saving;
        }
        return current(u,app.screen(),now);
    }
    bool commit(Update &u,const Display &d,int64_t now,bool fifo_empty) {
        if(!current(u,d,now) || step_!=Step::saving || !fifo_empty || d.waiting_storage()) return false;
        step_=Step::committed;
        return true;
    }
};
}
