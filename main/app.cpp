#include "app.hpp"
#include "installation.hpp"
#include <string.h>

namespace hc {
HC7_COMPACT void App::start(const Record (&banks)[2],bool unreadable,bool simulated,int64_t now,BootEvidence evidence) {
    set_zone({},ZoneState::idle);
    saved_={defaults(),0,-1};uncertain_=repair_stage_=preserve_control_=false;
    outputs_.clear();engine_.reset();screen_.decision=engine_.result();screen_.log={};screen_.past={};
    identify({"HydroCore / 7B","",""},IdentityState::idle);
    screen_.review_object=0;screen_.gate_refused=screen_.release_failed=false;screen_.stop_read=Display::StopRead::ok;
    screen_.interrupted=screen_.running_at_save=0;
    for(auto &from:screen_.cooling_from) from=0;
    screen_.save=SaveState::idle;screen_.hold={};screen_.attempted={};
    screen_.log_accounted=0;
    closing_=extra_=0;
    screen_.chart_revision=0;
    screen_.backlogged=false;
    screen_.records=screen_.missed=screen_.lost=screen_.unconfirmed=screen_.queued=screen_.updates=screen_.config_revision=0;
    storage(Media::starting);light({},LightSave::idle);
    for(int i=0;i<slots;i++) {
        screen_.samples[i]={};screen_.wire[i]={};screen_.quality[i]={};
        screen_.traces[i].used=screen_.traces[i].head=0;
        screen_.traces[i].selected=0;
    }
    polls_.clear();
    // saved_ still holds defaults here. Configure copies them before
    // recover() may replace saved_, including when recovery fails closed.
    poller_.configure(saved_.cfg,now);
    archive_clock_={};screen_.timing={};
    poller_.window_clock(now,-1,nullptr,nullptr);
    bool found=recover(banks,saved_);
    stamp_=found?ConfigStamp::read(saved_,banks[saved_.bank]):ConfigStamp{};
    screen_.simulated=simulated;
    restore_calendar(0,0,simulated);
    screen_.now=now;
    for(auto &t:screen_.protected_until) t=0;
    screen_.levels[0]=screen_.levels[1]=-1;
    screen_.last_stable[0]=screen_.last_stable[1]=-1;
    screen_.changes[0]=screen_.changes[1]=0;
    screen_.pin_fault=0;screen_.pin_sample={};
    screen_.inputs={};
    ChannelGuard uncertain_hold{};
    auto integrity=assess(banks,saved_,evidence,&uncertain_hold);
    screen_.recoverable=found && integrity==Integrity::review;
    screen_.config_fault=integrity!=Integrity::clean || (!found && unreadable);
    screen_.config=saved_.cfg;
    if(screen_.config_fault) for(auto &plan:screen_.config.rules) plan.enabled=0;
    for(int i=0;i<2;i++) {
        screen_.tanks[i]={};
        screen_.tanks[i].configure(saved_.cfg.tank[i]);
    }
    engine_.on_boot(saved_.cfg,now);
    // No trusted elapsed duration across a power loss. A second boot may
    // extend an existing hold, but must never shorten it.
    if(!Engine::valid_time(now)) {
        screen_.config_fault=true;screen_.recoverable=false;
        screen_.now=0;halt(true);return;
    }
    if(found) {
        auto guard=recovered_guard(banks[saved_.bank]);
        for(int k=0;k<channels;k++) if(guard.seconds[k])
            engine_.extend_startup(k,now+1000LL*guard.seconds[k]);
    }
    for(int k=0;k<channels;k++) {
        if(uncertain_hold.seconds[k]) engine_.extend_startup(k,now+1000LL*uncertain_hold.seconds[k]);
        screen_.protected_until[k]=engine_.protected_until(k);
    }
    if(screen_.config_fault) {
        for(int i=0;i<slots;i++) if(lookup(screen_.config.sensors[i].protocol))
            screen_.samples[i].status=Status::suspended;
        halt(true);return;
    }
    poller_.configure(saved_.cfg,now);
}
bool App::begin_probe(Discovery &bus,const Probe &p,int64_t now) const {
    if(p.mode==ProbeMode::cancel) return bus.start(p,now);
    if(pending() || now<0 || (screen_.config_fault && p.mode!=ProbeMode::scan)) return false;
    const auto &cfg=screen_.config;
    switch(p.mode) {
        case ProbeMode::scan: return allow_scan(p,cfg) && bus.start(p,now);
        case ProbeMode::read: return allow_trial(p,cfg) && bus.start(p,now);
        case ProbeMode::parameter: return registered(p,cfg) && bus.start(p,now);
        case ProbeMode::recheck:
        case ProbeMode::assign: return allow_address(p,cfg) && bus.start(p,now);
        default: return false;
    }
}
bool App::submit_config(Discovery &bus,const Config &cfg,Submission kind,int64_t now) {
    if(bus.busy || pending()) return false;
    const auto &old=screen_.config;
    // Recheck the actual request under the bus lock, not the last rendered frame.
    switch(kind) {
        case Submission::edit:
            for(int i=0;i<slots;i++)
                if(rebound(old.sensors[i],cfg.sensors[i]) &&
                   !bus.matches(cfg.sensors[i],cfg.baud,now)) return false;
            break;
        case Submission::restore: {
            const auto *b=installations;
            if(!screen_.storage || isolated() || !b || b->step()!=InstallationJob::checked || b->source!=Journal::epoch() || b->index<0 || b->index>=installation_slots ||
               b->slot[b->index]!=CopySlot::good || &b->item[b->index].cfg!=&cfg ||
               enabled_plan(old) || screen_.pin_fault) return false;
            if(!queue_submission(bus,b->item[b->index].paused(),false)) return false;
            if(pending()) {restoring_=true;restore_epoch_=b->source;}
            return true;
        }
        case Submission::adopt: break; // queue verifies exact, disabled recovery image
        default: return false;
    }
    return queue_submission(bus,cfg,kind==Submission::adopt);
}
bool App::queue_submission(Discovery &bus,const Config &cfg,bool adopt) {
    const auto &old=screen_.config;
    if(!queue(cfg,adopt)) return false;
    if(!pending()) return true;
    bool changed=adopt || cfg.baud!=old.baud;
    for(int i=0;i<slots;i++) {
        const auto &a=old.sensors[i],&b=cfg.sensors[i];
        changed|=a.address!=b.address || a.protocol!=b.protocol;
    }
    // Invalidate before releasing the writer lock, including on uncertain writes.
    // A stop/rename or a schedule-only edit leaves the physical bus unchanged.
    if(changed) {
        const auto token=bus.version+1u;
        bus={};bus.version=token;
    }
    return true;
}
// Explicit allowlist. Every other change, including a mixed write, retains
// normal stop/re-evaluation semantics. Only called on validated proposals.
[[gnu::noinline]] EditEffect edit_effect(const Config &current,const Config &next) {
    Config normalized=next;
    bool changed=false;
    for(int i=0;i<plans;i++) {
        auto &name=normalized.rules[i].name;
        const auto &existing=current.rules[i].name;
        changed|=memcmp(name,existing,sizeof name)!=0;
        memcpy(name,existing,sizeof name);
    }
    changed|=memcmp(normalized.input_name,current.input_name,sizeof normalized.input_name)!=0;
    memcpy(normalized.input_name,current.input_name,sizeof normalized.input_name);
    for(int i=0;i<slots;i++) {
        changed|=next.sensors[i].persist_s!=current.sensors[i].persist_s;
        normalized.sensors[i].persist_s=current.sensors[i].persist_s;
    }
    if(!same_config(current,normalized)) return EditEffect::restart;
    return changed?EditEffect::preserve_control:EditEffect::none;
}
bool App::queue(const Config &next,bool adopt) {
    if(screen_.save==SaveState::pending) return false;
    screen_.interrupted=screen_.running_at_save=0;
    if(adopt) {
        if(!screen_.recoverable || !screen_.config_fault || screen_.pin_fault || uncertain_) return false;
        if(!same_config(screen_.config,next)) return false;
        for(auto &plan:next.rules) if(plan.enabled) return false;
    } else if(screen_.config_fault) {screen_.save=SaveState::locked;return false;}
    if(protected_edit(screen_.config,next)) {screen_.save=SaveState::locked;return false;}
    // Reject new enable requests. Keep older, inhibited slots editable and permit disarming.
    for(int i=0;i<plans;i++) if(next.rules[i].enabled && condition_conflict(next.rules[i]).first &&
                                 (!screen_.config.rules[i].enabled || !condition_conflict(screen_.config.rules[i]).first)) {
        screen_.save=SaveState::invalid;return false;
    }
    if(validate(next)!=Error::ok || conflicting_contact(next)) {screen_.save=SaveState::invalid;return false;}
    for(int i=0;i<2;i++) if(screen_.config.tank[i]!=next.tank[i]) {
        for(auto &r:screen_.config.rules) if(r.enabled && required_contact(screen_.config,r,i)) {
            screen_.save=SaveState::locked;return false;
        }
    }
    // Opening and saving unchanged settings must not interrupt another plan.
    // Never elide a first save, adoption or repair of an unconfirmed stage.
    auto effect=adopt || saved_.bank<0?EditEffect::restart:edit_effect(screen_.config,next);
    preserve_control_=effect!=EditEffect::restart;
    if(effect==EditEffect::none && !repair_stage_) {
        screen_.save=SaveState::ok;
        return true;
    }
    restoring_=false;
    candidate_=next;
    // The old scheduler may still start a final cycle during the flash write.
    // Keep the greater of its worst case and any earlier unexpired hold.
    // Do not extend runtime waits just because someone saved an edit.
    retained_={};
    for(int k=0;k<channels;k++) {
        auto need=boot_guard(screen_.config,k);
        auto until=engine_.protected_until(k);
        if(!Engine::valid_time(screen_.now) || until==INT64_MAX) {screen_.save=SaveState::locked;return false;}
        auto remaining=until-screen_.now;
        if(remaining>1000LL*need) need=uint32_t((remaining+999)/1000);
        if(need>boot_guard(candidate_,k)) retained_.seconds[k]=need;
    }
    // If the last resume failed, reassert the actual stop before taking
    // a new bank lock. A save must never retry the release implicitly.
    if(screen_.decision.stopped && screen_.hold.write==PauseWrite::failed &&
       screen_.hold.requested==Pause::active) screen_.hold.unconfirmed_config();
    screen_.save=SaveState::pending;
    return true;
}
void App::persist(WriteBank write,ReadBank read,void *ctx,int64_t now,Flush partial,const Clock *clock) {
    if(pending()) apply(commit(write,read,ctx),now,partial,ctx,clock);
}
static bool same_poll(const Config &old,const Config &next,int i) {
    const auto &a=old.sensors[i],&b=next.sensors[i];
    return old.baud==next.baud && a.address==b.address && a.protocol==b.protocol &&
           a.selected==b.selected && a.period_s==b.period_s;
}
unsigned App::closing_slots(bool committed) const {
    if(!committed && !uncertain_) return 0;
    unsigned mask=0;
    const auto &old=poller_.config();
    for(int i=0;i<slots;i++) if(lookup(old.sensors[i].protocol) &&
       (!same_poll(old,candidate_,i) || (committed && old.sensors[i].persist_s!=candidate_.sensors[i].persist_s)))
        mask|=1u<<i;
    return mask;
}
uint8_t ConfigGate::identify(const Config &old,const Config &next) {
    // A tag is a locator, never proof of what was committed. Fall back to
    // a full review on any ambiguity, including multiple edited objects.
    uint8_t id=old.baud!=next.baud?serial:0;
    auto add=[&](unsigned n) {id=id?uint8_t(several):uint8_t(n);};
    auto diff=[&](const auto &a,const auto &b,unsigned n) {
        for(unsigned i=0;i<sizeof(a)/sizeof(a[0]);++i)
            if(memcmp(&a[i],&b[i],sizeof(a[0]))) add(n+i);
    };
    diff(old.sensors,next.sensors,sensor);
    diff(old.bindings,next.bindings,binding);
    diff(old.commands,next.commands,command);
    diff(old.rules,next.rules,plan);
    for(unsigned i=0;i<2;i++) if(old.tank[i]!=next.tank[i] || strcmp(old.input_name[i],next.input_name[i]))
        add(contact+i);
    return id?id:uint8_t(several);
}
HC7_COMPACT bool App::commit_guarded(ConfigGate &gate,WriteBank write,ReadBank read,void *ctx) {
    const auto subject=ConfigGate::identify(saved_.cfg,candidate_);
    bool disable_only=false;
    if(subject>=ConfigGate::plan && subject<ConfigGate::plan+plans) {
        const unsigned i=subject-ConfigGate::plan;
        auto before=saved_.cfg.rules[i];
        if(before.enabled && !candidate_.rules[i].enabled) {
            before.enabled=false;
            disable_only=!memcmp(&before,&candidate_.rules[i],sizeof before);
        }
    }
    if(!gate.prepare(subject,disable_only)) {
        gate.refused=true;
        return false;
    }
    const bool ok=commit(write,read,ctx,gate.object);
    if(!uncertain_) gate.settle(ok,(uint64_t(saved_.generation)<<32)|commit_crc_);
    return ok;
}
HC7_COMPACT void App::apply(bool ok,int64_t now,Flush partial,void *ctx,const Clock *clock,const ConfigGate *gate) {
    if(!pending()) return;
    closing_=closing_slots(ok);
    struct Reset {unsigned &mask;~Reset(){mask=0;}} reset{closing_};
    if(clock) sync_archive(*clock,now,partial,ctx);
    // The flash transaction may have crossed the archive boundary. Close
    // elapsed windows on the old configuration before flushing short ones.
    if(partial) poller_.advance(now,partial,ctx);
    // Freeze receipt state on the worker. The next UI tick may see a different decision.
    static_assert(plans<=8);
    for(int i=0;i<plans;i++) if(screen_.decision.state[i]==Decision::running) {
        const auto start=screen_.decision.started_ms[i];
        if(start>=0 && now>=start &&
           now-start<1000LL*Schedule(screen_.config,screen_.config.rules[i]).total)
            screen_.running_at_save|=1u<<i;
    }
    screen_.gate_refused=gate && gate->refused;screen_.release_failed=false;
    if(gate && (gate->armed || gate->release_failed)) {
        screen_.review_object=gate->object;
        if(gate->release_failed || uncertain_ || gate->prior) {
            screen_.release_failed=gate->release_failed;
            screen_.interrupted=screen_.running_at_save;
            if(screen_.hold.reason==Pause::active && gate->armed)
                screen_.hold.restore(Pause::configuration);
            else screen_.hold.unconfirmed_config();
            if(!uncertain_ && !screen_.decision.stopped) halt(true,now);
        }
    }
    repair_stage_=!ok;
    if(!ok) {
        if(uncertain_) {
            screen_.config_fault=true;screen_.recoverable=false;
            screen_.save=SaveState::locked;
            screen_.hold.unconfirmed_config();
            screen_.interrupted=screen_.running_at_save;
            screen_.now=now;
            engine_.quiesce(screen_.config,now,true);
            publish(true);
            // This process and a fresh boot could now disagree about the
            // source. Keep only unambiguous, previously polled bindings.
            // A different archive interval alone cannot move a sensor.
            const auto &prior=poller_.config();
            screen_.attempted.baud=candidate_.baud;
            memcpy(screen_.attempted.sensors,candidate_.sensors,sizeof candidate_.sensors);
            Sensor keep[slots]{};
            for(int i=0;i<slots;++i) {
                const auto &a=prior.sensors[i];
                if(lookup(a.protocol) && same_poll(prior,candidate_,i)) keep[i]=a;
            }
            // Reuse the failed draft instead of putting a third Config on
            // the RTU task's stack. An invalid subset must fail closed.
            candidate_=defaults();
            candidate_.baud=prior.baud;
            memcpy(candidate_.sensors,keep,sizeof keep);
            if(validate(candidate_)!=Error::ok) candidate_=defaults();
            for(int i=0;i<slots;++i) {
                const auto &a=prior.sensors[i];
                if(!lookup(a.protocol) || lookup(candidate_.sensors[i].protocol)) continue;
                const auto &w=poller_.slot(i).window;
                if(w.good || w.errors) {
                    if(partial) partial({i,a,w,now},ctx);
                    else stored(false);
                }
                screen_.samples[i]={};screen_.samples[i].status=Status::suspended;
                screen_.samples[i].ms=now; // cutoff, not an acquired sample
                auto missed=screen_.quality[i].skipped;
                screen_.wire[i]={};screen_.quality[i]={};
                screen_.quality[i].skipped=missed;
                // Previously captured points retain their original times.
            }
            polls_.clear();
            poller_.configure(candidate_,now);
            ++screen_.updates;
        } else screen_.save=SaveState::failed;
        return;
    }
    // A phone may still be receiving an older trace. Detect even a
    // remove/restore pair without invalidating cursors on timing edits.
    for(int i=0;i<slots;i++) {
        const auto &a=screen_.config.sensors[i],&b=saved_.cfg.sensors[i];
        if(a.address!=b.address || a.protocol!=b.protocol || a.selected!=b.selected) {
            ++screen_.chart_revision;
            break;
        }
    }
    ++screen_.config_revision;
    stamp_={saved_.generation,commit_crc_,uint8_t(saved_.bank+1),gate?gate->object:uint8_t(0)};
    for(int i=0;i<slots;i++) {
        if(candidate_.baud==screen_.config.baud &&
           !memcmp(&candidate_.sensors[i],&screen_.config.sensors[i],sizeof(Sensor))) continue;
        const auto &w=poller_.slot(i).window;
        if(w.good || w.errors) {
            if(partial) partial({i,screen_.config.sensors[i],w,now},ctx);
            else stored(false);
        }
        if(preserve_control_) {
            poller_.roll_archive(i,saved_.cfg.sensors[i].persist_s,now);
            continue;
        }
        screen_.samples[i]={};screen_.wire[i]={};screen_.quality[i]={};
        screen_.traces[i]={};
    }
    if(preserve_control_) {
        screen_.config=saved_.cfg;
        poller_.configure(saved_.cfg,now);
        screen_.save=SaveState::ok;
        ++screen_.updates;
        return;
    }
    polls_.clear();
    screen_.interrupted=screen_.running_at_save;
    engine_.quiesce(screen_.config,now,screen_.decision.stopped,&saved_.cfg);
    screen_.now=now;
    publish(true);
    screen_.config=saved_.cfg;
    for(int i=0;i<2;i++) screen_.tanks[i].configure(saved_.cfg.tank[i]);
    poller_.configure(saved_.cfg,now);
    if(screen_.recoverable) {
        for(auto &s:screen_.samples) if(s.status==Status::suspended) s={};
        screen_.recoverable=screen_.config_fault=false;
        halt(screen_.hold.reason!=Pause::active || screen_.pin_fault);
    }
    screen_.save=SaveState::ok;
    ++screen_.updates;
}
bool App::accept(int i,const Sample &s,Flush flush,void *ctx,const Telegram *packet) {
    if(s.status==Status::suspended) return false;
    if(!poller_.record(i,s,flush,ctx)) return false;
    screen_.samples[i]=poller_.slot(i).latest;
    polls_.record(i,screen_.config.sensors[i],screen_.samples[i]);
    screen_.wire[i]=packet?*packet:Telegram{};
    screen_.quality[i].add(screen_.samples[i],packet);
    if(s.ms>screen_.now) screen_.now=s.ms;
    const auto &sensor=screen_.config.sensors[i];
    screen_.traces[i].push(s,sensor.selected);
    ++screen_.updates;
    return true;
}
}
