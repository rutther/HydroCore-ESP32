#pragma once
#include "core.hpp"
#include "calendar_guard.hpp"
#include "order.hpp"
#include "poll_history.hpp"
namespace hc {
// Decision model only. No reference to GPIO, drivers or the UI.
enum class Decision : uint8_t {
    off,waiting,ready,running,complete,interlock,invalid,occupied,cooldown,clock,stopped,configuration,calendar,skipped,expired,limited,outside,too_late,contradiction,collecting
};
const char *describe(Decision d);
struct ConditionConflict {
    int first,second; // 1-based row numbers. first==0 means feasible.
    bool recovery;
};
// Optimistic duration in seconds at the configured cadence. Advisory, not an admission test.
unsigned first_cycle_seconds(const Config &,const Plan &);
ConditionConflict condition_conflict(const Plan &);
bool same_point(const Condition &,const Condition &);
float recovery_value(const Plan &,int row);
enum class Interlock { unbound,not_set,nc,unknown,blocked,pass,bypassed };
Interlock check_guard(const Binding &b,const int8_t (&values)[2]);
// Required contact state. 0: unrelated, 1: closed, 2: open, 3: impossible combination.
unsigned required_contact(const Config &,const Plan &,int di);
const char *conflicting_contact(const Config &);
inline uint8_t command_duty(const Command &cmd,int64_t elapsed_ms) {
    if(elapsed_ms<0 || elapsed_ms>=int64_t(cmd.seconds)*1000) return 0;
    if(cmd.patterned() && unsigned(elapsed_ms/1000)%cmd.cycle()>=cmd.on_s) return 0;
    return cmd.duty;
}
// A stopped plan's advisory readout, packed into the old 4-byte timer slot.
// Never pass a preview back to the scheduler or grant output from it.
struct ResumeTimer {
    enum Window:uint32_t { open,outside,clock,too_short,first_blocked,cadence,closed_date };
    uint32_t seconds:29;
    Window window:3;
};
static_assert(sizeof(ResumeTimer)==4);
struct Result {
    int64_t started_ms[plans]; // Only meaningful for a running group.
    uint8_t duty[channels];
    uint16_t before_left[plans],after_left[plans]; // Group reservations, in seconds. Never a command.
    uint8_t step[plans]; // 1-based active occurrence, zero during waits and for parallel plans.
    uint8_t resting; // Per-channel commanded rest, excluding step delays and completed branches.
    uint8_t qualified[plans]; // Which conditions finished qualifying on the start tick.
    Decision state[plans];
    uint8_t finished; // Calendar groups that reached the end in their own due minute.
    uint32_t boot_wait[plans];
    uint16_t limit_wait[plans];
    uint16_t qualifying[plans]; // Seconds of evidence still needed, zero when idle.
    uint32_t interval_left[plans]; // Seconds remaining, rounded up.
    float compared[plans][criteria];
    int8_t trip_side[plans][criteria]; // Rounded means may equal a limit despite a nonzero difference.
    int8_t recovery_side[plans][criteria];
    uint8_t gathered[plans]; // Minimum across the selected inputs.
    bool stopped;
    uint8_t verify;
    uint8_t missed; // Due in this UTC minute but never started, even if the interlock still has priority.
    uint8_t missed_now; // Newly observed omission, for the decision log only.
};
class Engine {
    // Preserve even when editing or temporarily disabling a rule.
    struct History {
        int64_t starts[max_hourly]{},unknown_until=0;
        unsigned next=0,used=0;
        void charge(int64_t now) {
            starts[next]=now; next=(next+1)%max_hourly;
            if(used<max_hourly) ++used;
        }
        int64_t limit_until(uint8_t cap) const {
            if(!cap) return 0;
            auto until=unknown_until;
            if(used>=cap) {
                auto expiry=starts[(next+max_hourly-cap)%max_hourly]+3600000;
                if(expiry>until) until=expiry;
            }
            return until;
        }
        uint16_t remaining(int64_t now,uint8_t cap) const {
            auto until=limit_until(cap);
            return until>now?uint16_t((until-now+999)/1000):0;
        }
    } history[plans]{};
    struct Progress {
        bool active,armed,initialized,skipped,finished;
        struct Evidence {
            int64_t first,last;
            bool tracking;
            void observe(bool met,int64_t ms,int64_t gap) {
                if(!met) {tracking=false;return;}
                if(!tracking || ms<last || ms-last>gap) first=ms;
                last=ms;tracking=true;
            }
        } evidence[criteria];
        int64_t started,allow_after,interval_due,tail_until,window_from;
        int64_t last_minute;
        int64_t observed_minute=-1; // Evidence can advance during startup inhibit, never grants a start.
    } progress[plans]{};
    MeanCalculation means_[plans][criteria]{};
    Result result_{};
    int64_t previous=0;
    int64_t last_window[plans]{};
    int64_t release[channels]{};
    uint8_t released_by[channels]{}; // Last slot that extended this channel's hold. Diagnostic only.
    int64_t startup[channels]{};
    static int64_t interval_start(const Progress &p,int64_t from,uint32_t seconds) {
        auto due=(from>p.tail_until?from:p.tail_until)+1000LL*seconds;
        return due>p.allow_after?due:p.allow_after;
    }
    void retire(const Config &cfg,int index,int64_t now);
public:
    void reset();
    // Leave room for one maximum interval following a maximum trailing wait.
    static constexpr bool valid_time(int64_t now) {return now>=0 && now<=INT64_MAX-608400000;}
    void on_boot(const Config &,int64_t now);
    void stop();
    // Earliest permitted by timers only. Not an authorization or prediction of a start.
    ResumeTimer preview(const Config &,int i,int64_t now,int64_t minute,unsigned within_ms) const;
    uint32_t resume_wait(const Config &cfg,int i,int64_t now) const {
        return preview(cfg,i,now,-1,0).seconds;
    }
    bool past_on_clock(const Plan &r,int i) const {
        if(!r.once_day || i<0 || i>=plans) return false;
        const auto &p=progress[i];
        return r.appointment()<=p.observed_minute || (p.initialized && r.appointment()<=p.last_minute);
    }
    uint16_t hourly_left(const Plan &r,int i,int64_t now) const {
        return i>=0 && i<plans && r.enabled && r.hourly && r.hourly<=max_hourly && valid_time(now)?
               history[i].remaining(now,r.hourly):0;
    }
    // Reconfigure or pause without allowing a second dose during a pending cooldown.
    void quiesce(const Config &old,int64_t now,bool stopped,const Config *next=nullptr);
    int64_t protected_until(int k) const {
        return (k<0 || k>=channels)?0:startup[k]>release[k]?startup[k]:release[k];
    }
    uint8_t release_slot(int k) const {
        return k>=0 && k<channels && release[k]>=startup[k]?released_by[k]:0;
    }
    void extend_startup(int k,int64_t until) {
        if(k>=0 && k<channels && startup[k]<until) startup[k]=until;
    }
    int64_t cooldown(int i,int64_t now) const {
        if(i<0 || i>=plans || progress[i].allow_after<=now) return 0;
        return (progress[i].allow_after-now+999)/1000;
    }
    const Result &result() const { return result_; }
    // minute counts UTC minutes since the epoch. -1 means untrusted.
    const Result &evaluate(const Config &cfg,const Sample (&samples)[slots],const int8_t (&levels)[2],
                           int64_t now,int64_t utc_minute=-1,uint8_t verify=0,CalendarStep calendar=CalendarStep::allow,unsigned within_ms=0,const PollHistory *polls=nullptr);
};
}
