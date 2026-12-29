#pragma once
#include "lan.hpp"

namespace hc {
// Owned by the polling task. The live calendar may change on another task
// while an instrument reply is in flight. Stamp completed and partial
// windows with the projection under which their readings were accepted.
class ArchiveClock {
    Clock snapshot_{};
    bool aligned_=false;
public:
    const Clock &projection() const {return snapshot_;}
    bool aligned() const {return aligned_;}
    bool observe(Poller &poller,const Clock &source,int64_t now,bool requested,Flush flush,void *ctx) {
        const int64_t changed=source.anchor>=0?source.anchor:source.removed_at;
        if(now<0 || changed>now) return false;
        auto basis=source.basis(now);
        const bool align=requested && (basis==TimeBasis::manual || basis==TimeBasis::network);
        const bool changed_source=source.anchor!=snapshot_.anchor || source.epoch!=snapshot_.epoch ||
                                  source.manual!=snapshot_.manual;
        if(!changed_source && align==aligned_) return true;
        auto cut=changed_source && changed>=0?changed:now;
        // Identical refreshes can extend the trust interval without splitting a window.
        const bool revise=changed_source && (snapshot_.date(cut)!=source.date(cut) ||
                                             snapshot_.basis(cut)!=source.basis(cut));
        if(revise || align!=aligned_) {
            auto close=[&](int64_t at){
                return poller.window_clock(at,align?source.date(at):-1,flush,ctx,true);
            };
            if(!close(cut) && (cut==now || !close(now))) return false;
        } else if(changed_source) {
            // Equal projections still have different lower bounds. Drain old
            // deadlines while the older anchor can still date them.
            if(!flush) return false;
            poller.advance(cut,flush,ctx);
        }
        snapshot_=source;
        aligned_=align;
        return true;
    }
};
}
