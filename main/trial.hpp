#pragma once
#include <stdint.h>
#include "update.hpp"
#include "trial_note.hpp"

namespace hc {
// A reset while PENDING_VERIFY is handled by the rollback-capable IDF bootloader.
// Never confirm just because app_main reached a particular line.
enum class BootPhase : uint8_t { normal, testing, accepting, reverting, accepted, restored, service };
enum class Blocker : uint8_t { none, waiting, display, config, outputs, uart, timing, storage, previous, pause, plans, note, changed, count };
struct Firmware {
    char version[33],build[13],slot[12],previous[16];
    bool expired;
    TrialReceipt receipt;
    bool signed_update,known;
    Update update;
    BootPhase phase;
    Blocker blocker;
    unsigned remaining;
    bool blocking() const {
        return phase==BootPhase::testing || phase==BootPhase::accepting || phase==BootPhase::reverting || phase==BootPhase::service;
    }
};
struct Startup {
    bool fallback,display,config,pins,bus,timing,storage;
    Install maintenance=Install::locked;
    Transfer transfer=Transfer::missing;
    Blocker check() const {
        if(!fallback) return Blocker::previous;
        if(!display) return Blocker::display;
        if(!config) return Blocker::config;
        if(!pins) return Blocker::outputs;
        if(maintenance==Install::plans) return Blocker::plans;
        if(maintenance!=Install::idle) return Blocker::pause;
        if(transfer==Transfer::missing) return Blocker::note;
        if(transfer!=Transfer::verified) return Blocker::changed;
        if(!bus) return Blocker::uart;
        if(!timing) return Blocker::timing;
        if(!storage) return Blocker::storage;
        return Blocker::none;
    }
};
struct Trial {
    static constexpr int64_t deadline=120000,qualification=15000;
    Firmware info{};
    int64_t start=-1,safe_since=-1,prior=-1;
    int choice=0;
    void begin(int64_t now) {
        start=prior=now;safe_since=-1;choice=0;
        info.phase=BootPhase::testing;info.blocker=Blocker::waiting;info.remaining=120;
    }
    bool choose(bool accept) {
        if(info.phase!=BootPhase::testing || choice ||
           (accept?info.blocker!=Blocker::none:info.blocker==Blocker::previous)) return false;
        choice=accept?1:-1;
        return true;
    }
    void tick(int64_t now,const Startup &health) {
        if(info.phase!=BootPhase::testing) return;
        if(now<prior || now-start>=deadline || choice<0) {
            info.phase=health.fallback?BootPhase::reverting:BootPhase::service;
            info.expired=now>=start && now-start>=deadline;
            info.remaining=0;return;
        }
        if(now-prior>2000) safe_since=-1;
        prior=now;
        info.remaining=unsigned((deadline-(now-start)+999)/1000);
        info.blocker=health.check();
        if(info.blocker!=Blocker::none) safe_since=-1;
        else {
            if(safe_since<0) safe_since=now;
            if(now-safe_since<qualification) info.blocker=Blocker::waiting;
        }
        if(choice>0 && info.blocker==Blocker::none) info.phase=BootPhase::accepting;
        choice=0;
    }
    void finish(bool success) {
        if(info.phase!=BootPhase::accepting && info.phase!=BootPhase::reverting) return;
        if(!success) info.phase=BootPhase::service;
        else info.phase=info.phase==BootPhase::accepting?BootPhase::accepted:BootPhase::restored;
    }
};
using BootChoice=bool(*)(bool);
void boot_listener(BootChoice listener);
}
