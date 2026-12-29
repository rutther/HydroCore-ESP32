#pragma once
#include "storage.hpp"
#include "config_gate.hpp"
#include "identity.hpp"
#include "light.hpp"
#include "supervision.hpp"
#include "control.hpp"
#include "output_check.hpp"
#include "tank.hpp"
#include "contact_test.hpp"
#include "audit.hpp"
#include "lan.hpp"
#include "archive_clock.hpp"
#include "archive_timing.hpp"
#include "zone.hpp"
#include "trend.hpp"
#include "probe.hpp"
#include "quality.hpp"
#include "trial.hpp"

namespace hc {
// Transport belongs to the worker task. Only copied values cross the UI boundary.
enum class SaveState { idle, pending, ok, invalid, failed, locked };
enum class PowerReset { none, brownout, glitch };
struct Health {
    uint32_t stamp;
    int cpu,heap,psram;
    uint64_t disk_used,disk_total;
    PowerReset reset=PowerReset::none;
};
struct PinObservation {
    int64_t ms=-1;
    uint8_t mask=0;
    int current(int64_t now) const {
        return ms>=0 && now>=ms && now-ms<=Contacts::limit_ms?int(mask):-1;
    }
};
struct Display {
    Identity identity;
    Lighting lighting;
    LightSave light_state;
    IdentityState identity_state;
    Health health;
    Firmware firmware;
    Config config;
    Result decision;
    int64_t protected_until[channels]{};
    ResumeTimer resume_timer[plans]{};
    int64_t paused_calendar_through=-1;
    DecisionLog log;
    PastDecisions past;
    Hold hold;
    Zone zone;
    ArchiveTiming timing;
    ZoneState zone_state;
    Network network;
    Discovery probe;
    CopyStatus download;
    Sample samples[slots];
    Telegram wire[slots];
    Quality quality[slots];
    MeterHistory traces[slots];
    int64_t now;
    bool storage, simulated;
    Media medium;
    int8_t levels[2],last_stable[2];
    uint32_t changes[2];
    // Loss of a qualified contact is distinct from a stable edge. A display
    // snapshot may skip all the intermediate samples during debouncing.
    uint32_t input_losses[2];
    Tank tanks[2];
    ContactTest inputs;
    SaveState save;
    bool config_fault,recoverable;
    // Plans observed running just before this write stopped scheduling.
    // Receipt only. No inference about physical output or current state.
    uint8_t interrupted, running_at_save;
    uint8_t cooling_from[channels];
    // For the operator's old vs attempted comparison only. Never a poll
    // source, persistent setting or evidence about the physical meter.
    struct { uint32_t baud; Sensor sensors[slots]; } attempted;
    uint8_t review_object=0;
    bool gate_refused=false,release_failed=false;
    uint8_t pin_fault; // Latched for this boot, even if readback recovers.
    PinObservation pin_sample;
    uint32_t updates,config_revision,chart_revision;
    uint32_t records, lost, unconfirmed, missed, queued;
    bool backlogged;
    enum class StopRead:uint8_t {ok,incomplete,additional} stop_read=StopRead::ok;
    ReadHealth reader=ReadHealth::ready;
    bool calendar_fault=false;
    uint64_t log_accounted;
    Point live_at(int i,int field,int64_t at) const {
        auto point=traces[i][field].preceding(at,config.sensors[i].period_s);
        // HCW2 can represent one instantaneous sample. Keep an exact
        // observation made on the cut tick, never carry an older one across.
        if(samples[i].status==Status::suspended && at>=samples[i].ms &&
           (at!=samples[i].ms || point.ms!=at)) return {};
        return point;
    }
    uint64_t waiting_log() const {
        return log.produced>log_accounted?log.produced-log_accounted:0;
    }
    bool local_copy_ready() const {return medium==Media::writable && !backlogged && !isolated();}
    bool waiting_storage() const {return queued || waiting_log();}
    bool power_warning() const {return backlogged || (medium==Media::isolated && waiting_storage());}
    bool storage_issue() const {return isolated() || medium!=Media::writable || (waiting_log() && past.state==AuditState::failed);}
    bool stable_stop() const {
        return hold.write==PauseWrite::idle && hold.requested==hold.reason &&
            hold.reason!=Pause::active && hold.reason!=Pause::unreadable;
    }
    RestartReceipt receipt() const {return {missed,unconfirmed,past.lost,uint8_t(isolated()?Media::isolated:medium)};}
    bool accept_update(const Update &u,Request request,const RestartReceipt &seen) const {
        return u.allows(request,waiting_storage(),restart_risk()) &&
            (request!=Request::acknowledge || receipt().matches(seen));
    }
    bool restart_risk() const {return lost || past.lost || storage_issue();}
    // On a display snapshot only. Never mutate the controller when a reader times out.
    void as_of(int64_t at) {
        now=at;
        if(pin_sample.current(at)>=0) return;
        for(int i=0;i<2;i++) {levels[i]=-1;tanks[i].observe(-1,at);}
        if(inputs.active()) inputs.error=ContactTest::inhibited;
    }
};
// Carry the displayed action across the UI/controller lock boundary. A
// delayed stop cannot turn into a retry of a previously failed resume.
struct HoldIntent {
    Pause target;
    Hold expected;
    uint32_t revision;
    uint8_t review=0;
    bool stopped;
    // A touch grants the displayed scope only. Match even an excursion
    // which returned to its old level between two LVGL frames.
    uint8_t guarded[2]{};
    uint32_t epoch[2]{};
    static bool linked(const Config &cfg,int i) {
        for(auto &r:cfg.rules) if(r.enabled && required_contact(cfg,r,i)) return true;
        return false;
    }
    static uint8_t status(const Display &d,int i) {
        return uint8_t(1+(d.levels[i]+1)+(d.tanks[i].pending()?4:0));
    }
    constexpr HoldIntent():target{},expected{},revision{},stopped{}{}
    HoldIntent(const Display &d,Pause action):target(action),expected(d.hold),
        revision(d.config_revision),review(d.review_object),stopped(d.decision.stopped) {
        if(action==Pause::active) for(int i=0;i<2;++i) if(linked(d.config,i)) {
            guarded[i]=status(d,i);
            epoch[i]=d.changes[i]+d.input_losses[i];
        }
    }
    bool current_inputs(const Display &d) const {
        for(int i=0;i<2;++i) if(guarded[i] && (guarded[i]!=status(d,i) ||
            epoch[i]!=d.changes[i]+d.input_losses[i])) return false;
        return true;
    }
    bool matches(const Display &d) const {
        const auto &h=d.hold;
        return revision==d.config_revision && review==d.review_object && stopped==d.decision.stopped &&
            h.write==expected.write && h.reason==expected.reason &&
            h.requested==expected.requested && h.previous_pins==expected.previous_pins;
    }
};
inline Install maintenance_state(const Display &d) {
    for(auto &r:d.config.rules) if(r.enabled) return Install::plans;
    if(d.hold.reason!=Pause::manual || d.hold.requested!=Pause::manual ||
       d.hold.write!=PauseWrite::idle || !d.decision.stopped) return Install::pause;
    return Install::idle;
}
inline Install maintenance_ready(const Display &d,const Firmware &f,const Health &metrics,bool sharing,bool busy) {
    if(!f.signed_update) return Install::locked;
    if(!f.known || f.blocking() || d.config_fault ||
       d.pin_fault) return Install::locked;
    if(metrics.reset!=PowerReset::none) return Install::power;
    if(d.medium!=Media::writable) return Install::storage;
    if(sharing) return Install::sharing;
    if(busy || d.timing.state==TimingState::saving || d.zone_state==ZoneState::saving || d.save==SaveState::pending ||
       d.light_state==LightSave::saving || d.identity_state==IdentityState::saving) return Install::busy;
    return maintenance_state(d);
}
enum class EditEffect { none, preserve_control, restart };
EditEffect edit_effect(const Config &current,const Config &next);
struct PendingWindow { Snapshot sample; int64_t stamp; TimeBasis basis; bool extra=false; };
enum class Submission : uint8_t {edit,adopt,restore};
inline bool rebound(const Sensor &old,const Sensor &next) {
    return old.protocol!=Protocol::none && next.protocol!=Protocol::none &&
           (old.protocol!=next.protocol || old.address!=next.address);
}
class App {
    Saved saved_{defaults(),0,-1};
    ConfigStamp stamp_{};
    uint32_t commit_crc_=0;
    Poller poller_{};
    ArchiveClock archive_clock_{};
    Display screen_{};
    Engine engine_{};
    PollHistory polls_{};
    CalendarGuard calendar_{};
    OutputCheck outputs_{};
    Config candidate_{};
    ChannelGuard retained_{};
    bool uncertain_=false,repair_stage_=false,preserve_control_=false;
    bool restoring_=false;
    uint32_t restore_epoch_=0;
    unsigned closing_=0,extra_=0,ordinary_=Recorder::pending_capacity;
    unsigned closing_slots(bool committed) const;
    int64_t (*timestamp_)(int64_t)=nullptr;
public:
    void start(const Record (&banks)[2], bool unreadable, bool simulated, int64_t now, BootEvidence evidence={});
    ConfigStamp stamp() const {return stamp_;}
#ifdef ESP_PLATFORM
private:
#endif
    bool queue(const Config &next,bool adopt=false);
private:
    bool queue_submission(Discovery &bus,const Config &cfg,bool adopt);
public:
    bool begin_probe(Discovery &bus,const Probe &p,int64_t now) const;
    bool submit_config(Discovery &bus,const Config &cfg,Submission kind,int64_t now);
    bool submit_config(Discovery &bus,const Config &cfg) {
        return submit_config(bus,cfg,Submission::edit,screen_.now);
    }
    bool pending() const {return screen_.save==SaveState::pending;}
    // Single writer. While pending, queue() rejects edits. Flash I/O touches only writer-owned data.
    bool commit(WriteBank write,ReadBank read,void *ctx,uint8_t subject=0) {
        if(restoring_ && (isolated() || Journal::epoch()!=restore_epoch_)) return false;
        return save_checked(saved_,candidate_,write,read,ctx,&uncertain_,&retained_,restoring_?&restore_epoch_:nullptr,subject,&commit_crc_);
    }
    // Both platform writers use the same ordering. App::apply runs with
    // the model lock held. Flash access here never holds that lock.
    bool commit_guarded(ConfigGate &gate,WriteBank write,ReadBank read,void *ctx);
    void apply(bool ok,int64_t now,Flush partial,void *ctx,const Clock *clock=nullptr,const ConfigGate *gate=nullptr);
    void persist(WriteBank write, ReadBank read, void *ctx, int64_t now, Flush partial=nullptr,const Clock *clock=nullptr);
    bool accept(int i, const Sample &s, Flush flush, void *ctx,const Telegram *packet=nullptr);
    const Display &screen() const {return screen_;}
    // Project paused timers only at panel cadence, using the very clock
    // snapshot shown to the operator. Caller holds the controller lock.
    const Display &panel_screen(const Network &net) {
        if(screen_.decision.stopped) {
            auto utc=net.synced && !net.expired ? net.utc_ms : -1;
            auto minute=utc<0?-1:utc/60000;
            auto part=utc<0?0:unsigned(utc%60000);
            for(int i=0;i<plans;i++)
                screen_.resume_timer[i]=engine_.preview(screen_.config,i,screen_.now,minute,part);
        }
        return screen_;
    }
    const Poller &poller() const {return poller_;}
    const Clock &archive_clock() const {return archive_clock_.projection();}
    // Freeze the timestamp with the original sensor and counts. The writer
    // may drain this after a clock correction or a later configuration.
    PendingWindow pending_window(const Snapshot &s) const {
        const auto &source=archive_clock();
        auto at=source.date(s.end_ms);
        return {s,at<0?0:at,source.basis(s.end_ms)};
    }
    // Called under the same guard as the sole dequeue. Normal submissions
    // may reuse ordinary slots even when reserved entries are in the FIFO.
    void ordinary_limit(unsigned n) { if(!screen_.queued && n) ordinary_=n; }
    template<class Push> void offer_window(const Snapshot &s,bool available,Push push) {
        if(available && !isolated() && screen_.medium!=Media::isolated && screen_.medium!=Media::missing) {
            auto item=pending_window(s);
            item.extra=screen_.queued-extra_>=ordinary_;
            bool eligible=s.index>=0 && s.index<slots && (closing_&(1u<<s.index));
            if((!item.extra || (eligible && extra_<slots)) && push(item)) {
                if(item.extra) ++extra_;
                if(eligible) closing_&=~(1u<<s.index);
                archive_queued();
                return;
            }
        }
        stored(false);
    }
    bool sync_archive(const Clock &clock,int64_t now,Flush flush,void *ctx) {
        bool ok=archive_clock_.observe(poller_,clock,now,screen_.timing.wall,flush,ctx);
        screen_.timing.active=archive_clock_.aligned();
        return ok;
    }
    bool close_archive(int64_t now,Flush flush,void *ctx) {
        // Keep the clock projection of the samples, including on an aborted restart.
        auto stamp=archive_clock_.aligned()?archive_clock().date(now):-1;
        return poller_.window_clock(now,stamp,flush,ctx,true);
    }
    ArchiveTiming &timing() {return screen_.timing;}
    void set_zone(Zone z,ZoneState state) {screen_.zone=z;screen_.zone_state=state;}
    void restore_marker(uint32_t value,bool partial=false) {
        screen_.stop_read=partial?Display::StopRead::incomplete:Display::StopRead::ok;
        screen_.review_object=value==Hold::word(Pause::configuration)?
            uint8_t(ConfigGate::several):Hold::review_in(value);
        restore_hold(Hold::decode(value),Hold::pins_in(value));
    }
    // A pending trip can supersede an unread boot record. Merge the
    // durable pins and subject before writing either key, under the lock.
    void retain_stop(const HoldJournal::Evidence &seen) {
        auto &h=screen_.hold;
        if(h.write!=PauseWrite::pending || h.requested==Pause::active || seen.stop==HoldJournal::run) return;
        const auto current=HoldJournal::tagged(hold_target(),screen_.review_object);
        const auto merged=HoldJournal::combine(current,seen.stop);
        if(merged==current) return;
        screen_.review_object=Hold::review_in(merged);
        const auto reason=Hold::decode(merged);
        if(reason==Pause::pins || reason==Pause::command || reason==Pause::gap)
            h.reason=h.requested=reason;
        if(reason==Pause::pins) h.previous_pins|=Hold::pins_in(seen.stop);
    }
    bool verify_resume(uint32_t prior,const HoldJournal::Evidence &observed) {
        if(screen_.hold.write!=PauseWrite::pending || hold_target()!=HoldJournal::run) return false;
        if(!observed.readable) {
            confirm_marker(HoldJournal::run,false);
            return false;
        }
        if(observed.stop!=HoldJournal::run) {
            const auto merged=HoldJournal::combine(prior,observed.stop);
            if(merged!=prior) {
                // The operator has never seen this additional stop. The
                // original consent cannot cover it. Don't write any keys.
                restore_marker(merged);
                screen_.stop_read=Display::StopRead::additional;
                return false;
            }
        }
        return true;
    }
    void restore_hold(Pause reason,uint8_t pins=0) {
        screen_.hold.restore(reason,pins);
        if(reason!=Pause::active) halt(true);
    }
    void timestamp(int64_t (*provider)(int64_t)) {timestamp_=provider;}
    void past(const PastDecisions &snapshot) {screen_.past=snapshot;}
    void audit_state(AuditState state,uint64_t lost) {screen_.past.state=state;screen_.past.lost=lost;}
    void observe_outputs(uint8_t deviations,int64_t observed) {
        screen_.pin_sample={observed,deviations};
        latch_outputs(deviations);
    }
    // Boot/update spot checks can catch a fault but cannot refresh the paired DI sample.
    void latch_outputs(uint8_t deviations) {
        screen_.pin_sample.mask|=deviations;
        if(!deviations) return;
        const auto seen=screen_.pin_fault;
        screen_.pin_fault|=deviations;
        if(seen==screen_.pin_fault) return;
        auto &h=screen_.hold;
        if(h.reason!=Pause::pins || h.write!=PauseWrite::idle ||
           (screen_.pin_fault & ~h.previous_pins)) h.request(Pause::pins);
        if(!seen) halt(true);
    }
    uint32_t hold_target() const {return screen_.hold.target(screen_.pin_fault);}
    // A failed compensating write or an unreadable boot record must
    // require a stop retry. Do not override a newer queued interlock.
    void unconfirmed_stop() {
        auto &h=screen_.hold;
        if(!screen_.decision.stopped || h.reason==Pause::active ||
            (h.write==PauseWrite::pending && h.requested!=Pause::active)) return;
        h.requested=h.reason==Pause::unreadable?Pause::manual:h.reason;
        h.write=PauseWrite::failed;
    }
    void confirm_marker(uint32_t word,bool ok) {
        // A later deviation can expand a pending mask while NVS is outside the lock.
        if(word==hold_target()) confirm_hold(screen_.hold.requested,ok);
    }
    void set_hold(Pause request,int64_t observed=-1) {
        if(request==Pause::active && screen_.hold.reason==Pause::pins &&
           screen_.pin_sample.current(observed<0?screen_.now:observed)!=0) return;
        if(screen_.pin_fault && request!=Pause::pins) return;
        if((screen_.config_fault && request!=Pause::pins) || !screen_.hold.request(request)) return;
        if(request!=Pause::active) halt(true,observed);
    }
    bool request_hold(const HoldIntent &intent,int64_t observed=-1) {
        if(!intent.matches(screen_) || !intent.current_inputs(screen_) || screen_.hold.write==PauseWrite::pending) return false;
        const Hold &h=screen_.hold;
        if(intent.target==Pause::active && (!screen_.decision.stopped || pending() ||
            (h.write==PauseWrite::failed && h.requested!=Pause::active))) return false;
        set_hold(intent.target,observed);
        return screen_.hold.write==PauseWrite::pending;
    }
    void supervision_gap(int64_t observed=-1) {
        auto &h=screen_.hold;
        if(screen_.decision.stopped && (h.write!=PauseWrite::pending || h.requested!=Pause::active)) return;
        if(h.reason==Pause::pins) {set_hold(Pause::pins,observed);return;}
        for(auto &r:screen_.config.rules) if(r.enabled) {
            set_hold(Pause::gap,observed);return;
        }
        // The old bank can have no enabled plan while the transaction
        // under review is enabling its first one.
        if(pending()) for(auto &r:candidate_.rules) if(r.enabled) {
            set_hold(Pause::gap,observed);return;
        }
    }
    bool configuration_ready(int64_t now,int64_t last) {
        if(last<0 || now<last || now-last>Contacts::limit_ms) {
            supervision_gap(now);
            return false;
        }
        return screen_.hold.write==PauseWrite::idle;
    }
    void confirm_hold(Pause written,bool ok) {
        if(screen_.hold.confirm(written,ok) && !screen_.config_fault && !screen_.pin_fault) {
            screen_.review_object=0;screen_.release_failed=false;screen_.stop_read=Display::StopRead::ok;
            halt(false);
        }
    }
    void halt(bool stop,int64_t observed=-1) {
        if((screen_.config_fault || screen_.pin_fault) && !stop) return;
        if(stop) calendar_.withdraw();
        polls_.clear();
        // The input task observes pins and can halt before decide() advances
        // the display timestamp. Never backdate a release to the previous poll.
        if(observed<screen_.pin_sample.ms) observed=screen_.pin_sample.ms;
        if(observed>screen_.now) screen_.now=observed;
        engine_.quiesce(screen_.config,screen_.now,stop);
        publish(false);
    }
    LogicalFrame shadow(int64_t ms) const {return outputs_.at(ms);}
    void publish(bool editing) {
        if(editing || engine_.result().stopped) outputs_.clear(Engine::valid_time(screen_.now)?screen_.now:-1);
        screen_.log.record(screen_.config,screen_.decision,engine_.result(),screen_.levels,screen_.now,editing,screen_.pin_fault?Pause::pins:screen_.hold.reason,timestamp_?timestamp_(screen_.now):0,screen_.samples,&polls_);
        screen_.decision=engine_.result();
        if(screen_.decision.stopped) {
            screen_.paused_calendar_through=calendar_.unavailable_through();
            screen_.calendar_fault=calendar_.faulted();
        }
        // Preserve secondary limits in the display snapshot even when
        // the engine rejected a plan before the hourly check. Never use
        // these explanatory times to grant or schedule an operation.
        for(int i=0;i<plans;i++) {
            auto &r=screen_.config.rules[i];
            auto d=screen_.decision.state[i];
            if(!screen_.decision.stopped && r.once_day && d==Decision::clock)
                screen_.resume_timer[i].window=engine_.past_on_clock(r,i)?ResumeTimer::closed_date:ResumeTimer::open;
            // Inspection also consumes limit_wait between display frames.
            if(r.hourly && d!=Decision::running && !screen_.decision.limit_wait[i])
                screen_.decision.limit_wait[i]=engine_.hourly_left(r,i,screen_.now);
        }
        for(int k=0;k<channels;k++) {
            screen_.protected_until[k]=engine_.protected_until(k);
            screen_.cooling_from[k]=engine_.release_slot(k);
        }
    }
    bool confirm_tank(int i,uint32_t revision) {
        if(i<0 || i>=2 || screen_.config_fault || screen_.pin_fault || pending() ||
           screen_.levels[i]!=screen_.tanks[i].last) return false;
        return screen_.tanks[i].confirm(revision,screen_.now);
    }
    bool can_test_inputs() const {
        if(screen_.config_fault || screen_.pin_fault || pending() || screen_.hold.write==PauseWrite::pending) return false;
        if(!screen_.decision.stopped)
            for(auto &plan:screen_.config.rules) if(plan.enabled) return false;
        return true;
    }
    bool input_test(bool start) {
        if(!start) {screen_.inputs.close();return true;}
        if(!can_test_inputs() || !screen_.inputs.can_restart(screen_.levels[0],screen_.levels[1])) return false;
        screen_.inputs.start(screen_.now);
        return true;
    }
    void restore_calendar(uint64_t a,uint64_t b,bool ok) {calendar_.restore(a,b,ok);}
    int64_t calendar_request() const {return calendar_.pending();}
    void confirm_calendar(int64_t minute,bool ok) {calendar_.confirm(minute,ok);}
    void decide(int64_t ms,int64_t minute,unsigned within_ms=0) {
        screen_.now=ms;
        auto &test=screen_.inputs;
        if(test.active() && !can_test_inputs()) test.error=ContactTest::inhibited;
        test.observe(ms,screen_.levels[0],screen_.levels[1]);
        uint8_t check=0;
        for(int i=0;i<2;i++) {
            auto &t=screen_.tanks[i];
            t.observe(screen_.levels[i],ms);
            if(t.pending()) check|=1u<<i;
        }
        auto ticket=calendar_.observe(screen_.config,minute,!engine_.result().stopped && (!pending() || preserve_control_));
        auto &r=engine_.evaluate(screen_.config,screen_.samples,screen_.levels,ms,minute,check,ticket,within_ms,&polls_);
        if(!r.stopped && !outputs_.observe(screen_.config,r,screen_.samples,screen_.levels,ms,minute,!screen_.simulated,check,ticket,within_ms,&polls_)) {
            set_hold(Pause::command);
            if(!engine_.result().stopped) halt(true);
            return;
        }
        publish(false);
    }
    void advance(int64_t ms,Flush flush,void *ctx) {
        poller_.advance(ms,flush,ctx);
    }
    void tick(int64_t ms, Flush flush, void *ctx, int64_t minute=-1,unsigned within_ms=0) {
        advance(ms,flush,ctx);
        decide(ms,minute,within_ms);
    }
    void level(int i,int8_t v) {
        if(i<0 || i>=2) return;
        auto &h=screen_.hold;
        if(h.write==PauseWrite::pending && h.requested==Pause::active &&
           screen_.levels[i]!=(v==0||v==1?v:-1) && HoldIntent::linked(screen_.config,i)) {
            // Also cancel during readback. A concurrent commit will be
            // withdrawn by the writer before resuming the engine.
            h.confirm(Pause::active,false);
        }
        if(screen_.levels[i]>=0 && v!=0 && v!=1) ++screen_.input_losses[i];
        screen_.levels[i]=(v==0||v==1)?v:-1;
        if(screen_.levels[i]<0) return;
        if(screen_.last_stable[i]>=0 && screen_.last_stable[i]!=v) ++screen_.changes[i];
        screen_.last_stable[i]=v;
    }
    void light(Lighting v,LightSave state) {screen_.lighting=v;screen_.light_state=state;}
    void identify(const Identity &v,IdentityState state) {screen_.identity=v;screen_.identity_state=state;}
    void probe(const Discovery &d) {screen_.probe=d;}
    void firmware(const Firmware &v) {screen_.firmware=v;}
    void health(Health h) {screen_.health=h;}
    void network(Network n) { screen_.network=n; }
    void copied(CopyStatus f) {screen_.download.replace(f);}
    void storage(Media m) {
        screen_.medium=m;screen_.storage=readable(m);
        if(screen_.queued && m!=Media::writable) screen_.backlogged=true;
    }
    void accounted(uint64_t count) {screen_.log_accounted=count;}
    void archive_queued() {
        ++screen_.queued;
        if(screen_.medium!=Media::writable) screen_.backlogged=true;
    }
    void archive_done(AppendResult result,bool extra=false) {
        if(!screen_.queued || keep_queued(result)) return;
        if(extra && extra_) --extra_;
        if(!--screen_.queued && screen_.backlogged) {
            // A fixed range read while blocked may now have new rows.
            // Also retire in-flight reads if the UI skipped the transition.
            ++screen_.chart_revision;
            screen_.backlogged=false;
        }
        stored(archived(result),result==AppendResult::uncertain);
    }
    void stored(bool ok,bool uncertain=false) {
        auto &count=ok?screen_.records:uncertain?screen_.unconfirmed:screen_.missed;
        if(count<UINT32_MAX) ++count;
        // Retain the old aggregate for startup validation and bench logs.
        if(!ok && screen_.lost<UINT32_MAX) ++screen_.lost;
    }
};
using Submit = bool (*)(const Config &,Submission);
using Halt=void(*)(HoldIntent);
using SimContact=void(*)(int);
#ifdef _WIN32
bool reveal_csv(const CopyStatus &);
#endif
void view_start(Submit submit,Halt halt,NetworkRequest network=nullptr,CopyRequest copy=nullptr,QueryRequest request=nullptr,ProbeRequest scan=nullptr,SetClock clock=nullptr,SaveIdentity identity=nullptr,SimContact contact=nullptr,bool (*server)(TimeSource)=nullptr,SaveZone zone=nullptr,TankConfirm confirm=nullptr,ContactRequest inputs_request=nullptr,SaveTiming save_timing=nullptr);
bool view_touch(int count,int x1,int y1,int x2,int y2);
#ifdef ESP_PLATFORM
Display *allocate_view_frame();
#endif
void view_refresh(const Display &screen);
#ifdef _WIN32
void preview_example();
#endif
}
