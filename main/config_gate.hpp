#pragma once
#include "hold_journal.hpp"
#include "storage.hpp"

namespace hc {
// Independent of the configuration banks. A 32-bit stop is committed and
// read back *before* the new configuration can become a boot candidate.
// Legacy firmware treats the tagged lock as unreadable and stops.
struct ConfigGate {
    using J=HoldJournal;
    using LoadWord=J::Field (*)(J::Key);
    using WriteWord=bool (*)(J::Key,uint64_t);
    LoadWord read;
    WriteWord write;
    bool (*ready)()=nullptr;
    uint8_t prior=0,object=0;
    bool armed=false,release_failed=false,refused=false;
    enum : uint8_t { several=1, serial=2, sensor=16, contact=32, binding=48, command=64, plan=80 };
    static uint8_t identify(const Config &old,const Config &next);
    HC7_COMPACT bool prepare(uint8_t subject,bool disable_only=false) {
        if(ready && !ready()) return false;
        object=subject;
        const auto witness=read(J::Key::witness);
        if(witness.status==J::Read::error)
            return false;
        const auto a=read(J::Key::hold),b=read(J::Key::permission),l=read(J::Key::lock);
        if(a.status==J::Read::error || b.status==J::Read::error || l.status==J::Read::error)
            return false;
        uint32_t p=J::run;
        if(a.status==J::Read::missing) {
            // A verified fallback stop may repair the primary while paused.
            // Do not require enabling the old plans just to disable one.
            if(l.status==J::Read::valid && J::valid_stop(l.value)) {
                p=l.value;
                if(b.status==J::Read::valid && J::valid_stop(b.value)) p=J::combine(p,b.value);
            } else if(witness.status!=J::Read::missing || b.status!=J::Read::missing ||
                      l.status!=J::Read::missing) return false;
            if(!write(J::Key::hold,p)) return false;
        } else p=J::recover(a.value,b.status==J::Read::valid?b.value:J::revoked);
        if(const auto trip=J::emergency(b)) {
            const auto keep=J::combine(p,trip);
            if(keep!=p && !write(J::Key::hold,keep)) return false;
            p=keep;
        }
        if(witness.status==J::Read::valid && l.status==J::Read::missing) return false;
        prior=Hold::review_in(p);
        if(l.status==J::Read::valid && l.value!=J::revoked) {
            if(!J::valid_stop(l.value)) return false;
            const auto keep=J::combine(p,l.value);
            prior=Hold::review_in(keep);
            // Preserve any earlier stop living only in the independent
            // latch. Do not leave a stale tag on the primary during a
            // routine edit with no pending review.
            if(Hold::decode(l.value)!=Pause::configuration && keep!=p &&
               !write(J::Key::hold,keep)) return false;
        }
        // Some older configuration stops carry no subject. Carry them
        // forward as a full review even if only the backup key survived.
        if(!prior && (p==Hold::word(Pause::configuration) ||
           (l.status==J::Read::valid && l.value==Hold::word(Pause::configuration)))) prior=several;
        // A still-pending review cannot be cleared by saving another edit.
        if(prior && prior!=object) object=disable_only?prior:uint8_t(several);
        // Keep the last acknowledged configuration intact until readback.
        armed=write(J::Key::lock,Hold::review(object));
        return armed;
    }
    // Called only after exact readback of the final bank or when no final
    // write was attempted. A failed unlock is not a failed config write.
    HC7_COMPACT void settle(bool committed,uint64_t expected) {
        if(!armed || prior) return;
        if(ready && !ready()) {release_failed=true;return;}
        // Do not acknowledge the new bank while unlock is still in
        // doubt. A stale zero in hold_lock must never suffice to run it.
        if(!write(J::Key::lock,J::revoked) || (ready && !ready())) {
            release_failed=true;
            armed=write(J::Key::lock,Hold::review(object));
            return;
        }
        if(committed && (!write(J::Key::witness,expected) || (ready && !ready()))) {
            release_failed=true;
            const auto label=Hold::review(object);
            armed=write(J::Key::lock,label);
            // The commit may have reached storage despite the error.
            // Mirror the stop without losing an existing manual/pin trip.
            auto a=read(J::Key::hold),b=read(J::Key::permission);
            if(a.status==J::Read::valid && b.status!=J::Read::error) {
                const auto p=J::recover(a.value,b.status==J::Read::valid?b.value:J::revoked);
                if(write(J::Key::hold,J::combine(p,label))) armed=true;
            }
        } else armed=false;
    }
};
}
