#pragma once
#include "compact.hpp"
#include "supervision.hpp"

namespace hc {
// Preserve the old stop in the primary word until an independently verified
// permission matches it. A legacy reader treats prepared words as unreadable.
struct HoldJournal {
    static constexpr uint32_t run=Hold::word(Pause::active);
    static constexpr uint32_t unknown=0x484320dfu;
    static constexpr uint32_t revoked=0;
    static constexpr uint32_t stopped(Pause reason,uint8_t pins) {
        return reason==Pause::unreadable?unknown:Hold::word(reason,pins);
    }
    static constexpr uint32_t tagged(uint32_t w,uint8_t id) {
        if(!id) return w;
        const auto p=Hold::decode(w);
        if(p==Pause::active || p==Pause::configuration) return Hold::review(id);
        return Hold::paired(p==Pause::pins?uint8_t(128|Hold::pins_in(w)):uint8_t(p),id);
    }
    static constexpr bool valid_stop(uint32_t v) {
        return v==unknown || Hold::pair_code(v) || (v!=run && Hold::decode(v)!=Pause::unreadable);
    }
    static constexpr uint32_t recover(uint32_t primary,uint32_t permission) {
        if(primary==run || valid_stop(primary)) return primary;
        const uint32_t backup=~primary;
        if(!valid_stop(backup)) return unknown;
        return permission==backup?run:backup;
    }
    // For a new resume, invalidate even a matching permission from a previous
    // successful boot. Stop requests remain one independent legacy write.
    enum class Key : uint8_t { hold, permission, lock, witness, reserve };
    enum class Read : uint8_t { missing, valid, error };
    struct Field {
        Read status;
        uint32_t value;
        uint32_t generation=0;
        constexpr uint64_t seal() const {return (uint64_t(generation)<<32)|value;}
    };
    // Last resort when even the permission is unreadable. Each bit has
    // an independent storage location: setting a bit must never perform
    // read/modify/write on an unseen mask. Only a verified resume clears it.
    static uint32_t fallback(Field f) {
        if(f.status==Read::missing) return 0;
        if(f.value&127) return tagged(Hold::word(Pause::pins,uint8_t(f.value&127)),1);
        return f.status==Read::error || f.value?Hold::review(1):0;
    }
    static uint8_t bits(uint32_t stop) {
        const auto pins=Hold::pins_in(stop);
        return pins?pins:128;
    }
    // Only a positive stop can grant a prepared resume. If neither stop
    // key can safely be replaced, use the complementary word in hold_ok
    // to *deny* release. Never reinterpret this as a positive grant.
    static uint32_t emergency(Field grant) {
        return grant.status==Read::valid && valid_stop(~grant.value)?~grant.value:0;
    }
    static bool damaged(Field b) {
        return b.status==Read::valid && b.value!=revoked && !valid_stop(b.value) && !emergency(b);
    }
    static bool incomplete(Field a,Field b,Field l) {
        return a.status==Read::error || b.status==Read::error || l.status==Read::error;
    }
    HC7_COMPACT static constexpr uint32_t combine(uint32_t primary,uint32_t block) {
        const auto a=Hold::review_in(primary), b=Hold::review_in(block);
        // A legacy unnumbered review must survive an independent
        // manual, watchdog, output or pin stop in either key.
        constexpr auto legacy=Hold::word(Pause::configuration);
        const bool unnumbered=primary!=block && ((primary==legacy && valid_stop(block)) ||
                                                (block==legacy && valid_stop(primary)));
        const uint8_t id=unnumbered || (a && b && a!=b)?1:a?a:b;
        if(Hold::decode(primary)==Pause::pins || Hold::decode(block)==Pause::pins)
            return tagged(Hold::word(Pause::pins,Hold::pins_in(primary)|Hold::pins_in(block)),id);
        // On a failed primary write the fallback may contain a newer
        // supervisory trip. Never hide it behind a previous manual stop.
        const auto first=Hold::decode(primary),second=Hold::decode(block);
        if(first==Pause::command || second==Pause::command) return tagged(Hold::word(Pause::command),id);
        if(first==Pause::gap || second==Pause::gap) return tagged(Hold::word(Pause::gap),id);
        if(first==Pause::manual || second==Pause::manual) return tagged(Hold::word(Pause::manual),id);
        if(b && (primary==unknown || primary==run)) return block;
        return tagged(valid_stop(primary)?primary:block,id);
    }
    // A transient read error must not silently clear on the next boot.
    // Use an independent stop latch. Leave the unread primary words untouched.
    template<class Store>
    HC7_COMPACT static uint32_t boot(Field a,Field b,Field lock,Store store,bool &uncertain,
                         Field witness={Read::missing,0,0},uint8_t subject=0,uint64_t expected=0,
                         Field old_watch={Read::missing,0,0},Field reserve={Read::missing,0,0}) {
        uncertain=false;
        bool legacy=a.status==Read::missing && b.status==Read::missing && lock.status==Read::missing;
        const bool watch=!subject && witness.status==Read::missing && old_watch.status!=Read::missing;
        const auto old_id=watch && old_watch.status==Read::valid?Hold::review_in(old_watch.value):0;
        const auto extra=fallback(reserve);
        if(!subject && !watch && legacy && witness.status==Read::missing && !extra) return run;
        const bool missing_lock=(subject || watch || witness.status!=Read::missing) && lock.status!=Read::valid;
        // A surviving newer acknowledgement also protects a restored
        // *untagged* bank. A pristine legacy install has no such record.
        const bool mismatch=witness.status==Read::valid?witness.seal()!=expected:
                            subject || witness.status==Read::error || (watch && !old_id);
        uint32_t state=a.status==Read::valid?
            recover(a.value,b.status==Read::valid?b.value:revoked):unknown;
        const bool locked=lock.status==Read::valid && valid_stop(lock.value);
        if(locked) state=combine(state,lock.value);
        const auto trip=emergency(b);
        if(trip) state=combine(state,trip);
        if(extra) state=combine(state,extra);
        const bool error=missing_lock || mismatch || damaged(b) || a.status!=Read::valid || b.status==Read::error ||
            (a.status==Read::valid && valid_stop(~a.value) && b.status!=Read::valid) ||
            lock.status==Read::error || (lock.status==Read::valid && !locked && lock.value!=revoked);
        if(!error) {
            // Mirror the exceptional stop into a legacy-visible word on
            // the first readable boot. Leave its source until consent.
            if((trip || extra) && state!=a.value && !store(Key::hold,state)) {
                // An unavailable reserve may be the only reason to stop.
                // Persist it independently even when the primary cannot
                // be mirrored. Preserve the need for an explicit retry.
                uncertain=true;
                if(!store(Key::lock,state) && !trip &&
                   !store(Key::permission,~state)) store(Key::reserve,bits(state));
            }
            return state;
        }
        // recover() already retained every unconfirmed prepared stop.
        // A matching positive permission retired that record. An unrelated
        // later revision mismatch must not revive it or obscure its subject.
        // A lock I/O failure is different: before replacing the only
        // readable primary, keep its last pin evidence as a precaution.
        // Untagged legacy records have no revision evidence. Only retain
        // their backup in this exceptional case. A matched numbered
        // release is retired even on a later latch read error.
        if(lock.status==Read::error && !subject && !mismatch && a.status==Read::valid &&
           valid_stop(~a.value) && !Hold::review_in(~a.value))
            state=combine(state,~a.value);
        if(a.status!=Read::valid && b.status==Read::valid && valid_stop(b.value))
            state=combine(state,b.value);
        if(missing_lock || mismatch || (subject && a.status!=Read::valid))
            state=combine(state,Hold::review(subject?subject:old_id?old_id:1));
        if(!valid_stop(state)) state=unknown;
        // An unread latch may contain the only pin mask. Never replace it
        // with "unknown". Persist the conservative stop in the readable key.
        if(lock.status==Read::error) {
            uncertain=a.status==Read::error ||
                (a.status==Read::valid && valid_stop(~a.value) && b.status==Read::error) ||
                !store(Key::hold,state);
        } else if(!locked || lock.value!=state) uncertain=!store(Key::lock,state);
        // Even a read fault at boot must not disappear with a second
        // reboot. Do not report success without the normal readback.
        if(uncertain) {
            if(b.status==Read::error || (!trip && !store(Key::permission,~state)))
                store(Key::reserve,bits(state));
        }
        return state;
    }
    // Called only for a pending transition by the single NVS writer.
    // A boot read can hide an older stop from either key.
    struct Evidence {
        uint32_t stop,primary;
        bool readable;
        bool protect_primary=false,protect_lock=false,protect_grant=false,reserved=false;
    };
    template<class Reader>
    HC7_COMPACT static Evidence inspect(Reader read,bool stopping=false) {
        auto a=read(Key::hold),b=read(Key::permission),l=read(Key::lock);
        // One bounded retry for a new trip only. A release fails on the
        // first read error and needs an independent operator confirmation.
        if(stopping && incomplete(a,b,l)) {
            if(a.status==Read::error) a=read(Key::hold);
            if(b.status==Read::error) b=read(Key::permission);
            if(l.status==Read::error) l=read(Key::lock);
        }
        const bool unsafe=a.status==Read::error || b.status==Read::error;
        const bool unseen=l.status==Read::error;
        const auto ack=b.status==Read::valid?b.value:revoked;
        uint32_t stop=a.status==Read::valid?recover(a.value,ack):valid_stop(ack)?ack:run;
        if(l.status==Read::valid && valid_stop(l.value)) stop=combine(stop,l.value);
        if(const auto trip=emergency(b)) stop=combine(stop,trip);
        const auto spare=read(Key::reserve);
        const auto extra=fallback(spare);
        if(extra) stop=combine(stop,extra);
        return {stop,a.status==Read::valid?a.value:0,!unsafe && !unseen && spare.status!=Read::error,
                a.status==Read::error,unseen,b.status==Read::error,extra!=0};
    }
    template<class Store,class Check>
    HC7_COMPACT static bool save(uint32_t target,uint32_t prior,Store store,Check check,bool *uncertain=nullptr,
                     uint8_t subject=0,uint64_t expected=0,uint32_t primary=0,const Evidence *prior_read=nullptr) {
        if(uncertain) *uncertain=false;
        if(target!=run) {
            if(!valid_stop(target)) return false;
            const auto stop=tagged(target,Hold::review_in(prior));
            // Never replace a possibly unread primary while the other
            // key can still accept the new trip. A failed read is not
            // a successful acknowledgement of either record.
            if((!prior_read || !prior_read->protect_primary) && store(Key::hold,stop))
                return !prior_read || prior_read->readable;
            if((!prior_read || !prior_read->protect_lock) && store(Key::lock,stop)) return false;
            // Do not discard a fresh trip because all reads failed. Leave
            // both stop words intact and require a full review if the old
            // permission (possibly an earlier emergency) could not be read.
            if(prior_read) {
                if(prior_read->protect_grant) store(Key::reserve,bits(stop));
                else if(!store(Key::permission,~stop)) store(Key::reserve,bits(stop));
            }
            return false;
        }
        if(!valid_stop(prior)) return false;
        // A previously released primary may still contain ~previousStop.
        // Before revoking its grant, anchor the *current* stop. A cut
        // between these writes cannot revive an already retired fault.
        if(primary!=prior && (!store(Key::hold,prior) || !check(false))) return false;
        if(prior_read && prior_read->reserved && (!store(Key::reserve,0) || !check(false))) return false;
        if(!store(Key::permission,revoked) || !check(false)) return false;
        if(!store(Key::hold,~prior) || !check(false)) return false;
        // Hold stays prepared while the selected configuration is acknowledged.
        if(subject && (!store(Key::witness,expected) || !check(false))) return false;
        // Only clear the fail-safe latch behind a verified stopped record.
        if(!store(Key::lock,revoked) || !check(true)) return false;
        // Commit point. If the write reached storage but acknowledgement
        // failed, try to withdraw it immediately. A cut after commit but
        // before withdrawal can still expose a committed permission.
        if(store(Key::permission,prior) && check(false)) return true;
        if(!store(Key::permission,revoked) && !store(Key::hold,prior) &&
           !store(Key::lock,prior)) {
            store(Key::reserve,bits(prior));
            if(uncertain) *uncertain=true;
        }
        return false;
    }
};
}
