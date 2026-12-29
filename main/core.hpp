#pragma once
#include <stdint.h>
#include <stddef.h>

namespace hc {
constexpr int slots = 8, width = 5, history = 120;
enum class TimeBasis : uint8_t { legacy, unsynced, manual, network, estimated };
constexpr const char *basis_name(TimeBasis value) {
    switch(value) {
    case TimeBasis::manual:return "manual";
    case TimeBasis::network:return "network";
    case TimeBasis::estimated:return "estimated";
    case TimeBasis::unsynced:return "unsynced";
    default:return "legacy";
    }
}
enum class Protocol : uint8_t { none, ec, ph, corrosion };
enum class Status : uint8_t {
    waiting, valid, timeout, malformed, bad_crc, wrong_slave, exception, nonfinite, io, stale, orp, mode,
    suspended // display-only: the binding could not be confirmed
};
struct Metric {
    const char *key;
    const char *title;
    const char *unit;
};
struct Map {
    const char *name;
    uint16_t first;
    uint8_t count;
    Metric field[width];
};
const Map *lookup(Protocol p);
uint8_t register_count(Protocol p);
const char *describe(Status s);
struct Sensor {
    Protocol protocol;
    uint8_t address;
    uint8_t selected;
    uint8_t reserved;
    uint16_t period_s;
    uint16_t persist_s;
};
constexpr int channels=6,actions=8,plans=6,criteria=3;
enum class Load : uint8_t { unused,pump,valve,motor,lamp,other };
enum class Contact : uint8_t { unknown,no,nc,pwm };
enum class Guard : uint8_t { unknown,none,d1_open,d1_closed,d2_open,d2_closed };
struct Binding {
    Load load;
    Contact contact;
    Guard guard;
    char name[19]{}; // Optional field label, up to six CJK glyphs.
};
struct Command {
    uint8_t target; // one-based, zero = empty
    uint8_t duty;
    uint16_t seconds; // Total elapsed seconds, including the final truncated cycle.
    uint16_t on_s=0,off_s=0;
    constexpr bool patterned() const {return on_s || off_s;}
    constexpr unsigned cycle() const {return unsigned(on_s)+off_s;}
    unsigned next_edge(unsigned elapsed) const {
        if(!patterned() || elapsed>=seconds) return seconds;
        unsigned pos=elapsed%cycle();
        unsigned edge=elapsed-pos+(pos<on_s?on_s:cycle());
        return edge<seconds?edge:seconds;
    }
    unsigned active_seconds() const {
        if(!patterned()) return seconds;
        auto tail=seconds%cycle();
        return seconds/cycle()*on_s+(tail>on_s?on_s:tail);
    }
    unsigned last_on() const {
        if(!patterned() || !seconds) return seconds;
        unsigned tail=(seconds-1)%cycle()+1;
        return tail<on_s?tail:on_s;
    }
    unsigned starts() const {return patterned()?(seconds+cycle()-1)/cycle():unsigned(seconds!=0);}
};
// Existing records use codes 0 and 1. Never interpret an operator as a bool.
struct Comparison {
    uint8_t code;
    constexpr bool valid() const {return code<=3;}
    constexpr bool low() const {return (code&1)!=0;}
    constexpr bool strict() const {return (code&2)!=0;}
    constexpr bool accepts(int side) const {
        return code==0?side>=0:code==1?side<=0:code==2?side>0:code==3 && side<0;
    }
    constexpr bool matches(float value,float threshold) const {
        return code==0?value>=threshold:code==1?value<=threshold:
               code==2?value>threshold:code==3 && value<threshold;
    }
    constexpr const char *ascii() const {return code==0?">=":code==1?"<=":code==2?">":code==3?"<":"?";}
    constexpr const char *symbol() const {return code==0?"≥":code==1?"≤":ascii();}
    constexpr const char *title() const {return code==0?"不低于":code==1?"不高于":code==2?"大于":code==3?"小于":"?";}
};
struct Condition {
    uint8_t address;
    Protocol protocol;
    uint8_t metric;
    uint8_t comparison;
    constexpr Comparison op() const {return {comparison};}
    float trip,recover;
};
enum class Trigger : uint8_t { unused,all,any,daily,interval };
constexpr uint8_t max_hourly=12;
// A start day names the whole half-open UTC window, even across midnight.
struct Hours {
    uint16_t start,span;
    uint8_t days; // Monday = bit 0. Zero means unrestricted.
    bool valid() const {
        return days ? days<=127 && start<1440 && span && span<=1440 : !start && !span;
    }
    // Test before granting the entire group. A late condition cannot deliver a partial dose.
    bool fits(int64_t minute,unsigned within_ms,unsigned seconds,uint32_t wait_ms=0) const {
        if(!days) return true;
        if(within_ms>=60000 || !contains(minute)) return false;
        unsigned elapsed=(unsigned(minute%1440)+1440-start)%1440;
        return 1000LL*seconds+within_ms+wait_ms <= 60000LL*(span-elapsed);
    }
    bool contains(int64_t minute) const {
        if(!valid()) return false;
        if(!days) return true;
        if(minute<0) return false;
        auto day=minute/1440;
        int elapsed=int(minute%1440)-start;
        if(elapsed<0) { elapsed+=1440; --day; }
        return elapsed<span && (days&(1u<<unsigned((day+3)%7)));
    }
};
// 0 = current poll. Groups 1..3, 4..6, 7..9 = mean, min, max over 3/5/10 polls.
struct Reduction {
    uint8_t code;
    // V17 codes 10..12 compare the exact sum of the displayed decimals.
    constexpr bool valid() const {return code<=12;}
    constexpr bool displayed() const {return code>=10 && valid();}
    constexpr unsigned kind() const {return displayed()?1:(code+2)/3;}
    constexpr unsigned count() const {return !code?1:code%3==1?3:code%3==2?5:10;}
    constexpr bool legacy_mean() const {return code>=1 && code<=3;}
    constexpr const char *basis() const {return displayed()?" · 十进制":"";}
    constexpr const char *key() const {return displayed()?"decimal_mean":!code?"latest":kind()==1?"mean":kind()==2?"min":"max";}
    constexpr const char *title() const {
        constexpr const char *names[]={"最新值","3 次均值 · 旧","5 次均值 · 旧","10 次均值 · 旧","3 次最低","5 次最低","10 次最低","3 次最高","5 次最高","10 次最高","3 次均值","5 次均值","10 次均值"};
        return valid()?names[code]:"未知";
    }
};
struct Plan {
    Trigger trigger;
    uint8_t enabled, mask, count;
    uint16_t minute,cooldown_s;
    Condition when[criteria];
    uint16_t sustain_s;
    uint8_t weekdays; // UTC, bit zero = Monday. 0 means every day.
    uint32_t interval_s; // Rest from the end of the entire group, monotonic seconds.
    uint32_t once_day; // UTC days since 1970; zero means recurring.
    uint16_t sequence,pause_s; // 0 = parallel. Positive rank orders the selected action IDs.
    uint8_t hourly; // Maximum group starts in a sliding hour, zero disables this limit.
    Hours hours;
    Reduction reduction;
    char name[19]{}; // Display only. Slot and recorded evidence identify historical runs.
    // Seconds before steps 3..6, plus one. Zero inherits the first gap.
    // A constant schedule retains exactly the older representation.
    uint16_t gaps[channels-2]{};
    // Zero for the legacy permutation encoding. Six packed action IDs, one
    // nibble per occurrence (1..8), low nibble first. No physical outputs.
    uint32_t visits=0;
    // Timed runs may reserve the group before the first command. A tail
    // holds the same reservation with every command off, before cooldown.
    uint16_t lead_s=0,tail_s=0;
    bool bordered() const {return lead_s || tail_s;}
    bool varied() const {
        for(auto g:gaps) if(g) return true;
        return false;
    }
    unsigned before(int index) const {
        if(!sequence || index<=0 || index>=channels) return 0;
        return index>=2 && gaps[index-2]?gaps[index-2]-1u:pause_s;
    }
    int64_t appointment() const {return int64_t(once_day)*1440+minute;}
};
inline bool scheduled_day(const Plan &plan,int64_t utc_minute) {
    if(utc_minute<0) return false;
    if(plan.once_day) return utc_minute/1440==plan.once_day;
    unsigned weekday=unsigned((utc_minute/1440+3)%7); // 1970-01-01 was Thursday.
    return !plan.weekdays || (plan.weekdays&(1u<<weekday));
}
inline int64_t next_due_minute(const Plan &plan,int64_t utc_minute) {
    if(plan.trigger!=Trigger::daily || utc_minute<0 || utc_minute>INT64_MAX-12960) return -1;
    if(plan.once_day) return plan.appointment()>utc_minute?plan.appointment():-1;
    int64_t candidate=utc_minute-utc_minute%1440+plan.minute;
    if(candidate<=utc_minute) candidate+=1440;
    for(int d=0;d<7;d++,candidate+=1440) if(scheduled_day(plan,candidate)) return candidate;
    return -1;
}
enum class LowLevel:uint8_t {unused,open,closed};
inline int guarded_tank(Guard g) {
    return g==Guard::d1_open || g==Guard::d1_closed?0:g==Guard::d2_open || g==Guard::d2_closed?1:-1;
}
inline bool stops_open(Guard g) {return g==Guard::d1_open || g==Guard::d2_open;}
inline bool held_for_tank(Guard g,unsigned verify) {
    int i=guarded_tank(g);
    return i>=0 && (verify&(1u<<i));
}
struct Config {
    uint32_t baud;
    Sensor sensors[slots];
    Binding bindings[channels];
    Command commands[actions];
    Plan rules[plans];
    LowLevel tank[2];
    char input_name[2][19];
};
// No trusted elapsed time after power loss. Count the tail and cooldown once per channel.
inline uint32_t boot_guard(const Config &cfg,int k) {
    uint32_t seconds=0;
    for(const auto &r:cfg.rules) if(r.enabled) {
        uint32_t len=unsigned(r.tail_s)+unsigned(r.cooldown_s);
        for(int j=0;j<actions;j++) if((r.mask&(1u<<j)) && cfg.commands[j].target==k+1 && len>seconds)
            seconds=len;
    }
    return seconds;
}
constexpr Config defaults() { Config c{}; c.baud=9600; return c; }
enum class Error { ok, bad_speed, bad_address, duplicate, bad_model, no_parameters, bad_window, overloaded, binding, command, plan, reference, conflict, threshold, tank };
Error validate_sensor(const Sensor &s);
Error validate(const Config &cfg);
// Shortest interval that fits the shared bus. Zero means no feasible change here.
uint16_t minimum_period(const Config &cfg,int index);
Error validate_control(const Config &cfg);
struct References {uint8_t commands,enabled,disabled;};
References references(const Config &cfg,int port,int command=-1);
bool protected_edit(const Config &before,const Config &after);
unsigned source_locks(const Config &before,const Config &after);
int source(const Config &cfg,const Condition &c);
const char *describe(Error e);
// One completed periodic poll, separate from archival samples and maintenance operations.
struct Telegram {
    uint8_t tx[8],rx[64];
    uint8_t size;
    bool transport_error;
    uint32_t duration;
    void finish(int count,int64_t elapsed) {
        transport_error=count<0 || count>64;
        size=transport_error?0:uint8_t(count);
        duration=elapsed<0?0:elapsed>UINT32_MAX?UINT32_MAX:uint32_t(elapsed);
    }
};
struct Sample {
    Status status;
    uint8_t exception;
    uint16_t warning,mode;
    bool mode_observed;
    int64_t ms;
    float values[width];
    uint32_t skipped; // Nominal polls skipped at this completion, not failed replies.
};
uint16_t crc(const uint8_t *data, size_t size);
bool request(const Sensor &sensor, uint8_t (&packet)[8]);
Sample decode(const Sensor &sensor, const uint8_t *buf, size_t size, int64_t now_ms);
Status freshness(const Sample &sample, const Sensor &sensor, int64_t now);
// pH register 07 is a status word, never a floating-point measurement.
struct AlarmWindow {
    uint32_t received,nonzero;
    uint16_t last,last_nonzero;
    bool known,tracked;
    void add(const Sample &s) {
        if(s.mode_observed) tracked=true;
        known=s.mode_observed;
        last=known?s.warning:0;
        if(known) ++received;
        if(last) {++nonzero;last_nonzero=last;}
    }
    unsigned rows() const {return unsigned(tracked)+unsigned(nonzero!=0);}
};
struct Window {
    int64_t start_ms;
    uint32_t good, errors;
    double sum[width];
    float low[width], high[width], last[width];
    AlarmWindow alarm;
    void add(const Sample &s, uint8_t mask);
};
struct Point { int64_t ms; float value; bool valid; };
// One accepted poll advances all enabled fields of this meter together.
// Pointers belong only to short-lived readers, never to a copied Display.
struct TraceView {
    const int64_t *times;
    const float *values;
    const bool *valid;
    int head,used;
    Point at(int i) const {
        if(i<0 || i>=used) return {};
        const int k=(head+history-used+i)%history;
        return {times[k],values[k],valid[k]};
    }
    Point preceding(int64_t at_ms,uint16_t period_s) const {
        for(int i=used-1;i>=0;--i) {
            auto point=at(i);
            if(point.ms>at_ms) continue;
            if(!point.valid || at_ms-point.ms>=int64_t(period_s)*1000) break;
            return point;
        }
        return {};
    }
};
struct MeterHistory {
    int64_t times[history];
    float values[width][history];
    bool valid[history];
    int head,used;
    uint8_t selected;
    void push(const Sample &sample,uint8_t fields);
    TraceView operator[](int field) const {
        if(field<0 || field>=width || !(selected & (1u<<field))) return {};
        return {times,values[field],valid,head,used};
    }
};
static_assert(sizeof(MeterHistory)<=3504,"Check the two complete display snapshots");
struct Slot {
    Sample latest;
    Window window;
    int64_t due_ms;
};
struct Snapshot {
    int index;
    Sensor sensor;
    Window window;
    int64_t end_ms;
};
using Flush = void (*)(const Snapshot &, void *);
class Poller {
    Config cfg_{};
    Slot data_[slots]{};
    int next_ = 0;
    // Only the first interval may be shorter after synchronization or a
    // configuration change. Avoid a 64-bit division on each idle tick.
    int64_t epoch_at_boot_=-1;
    uint32_t first_ms_[slots]{};
    void reset_window(int i,int64_t now);
    friend class App;
    // App has closed the old window and verified that only persistence changes.
    void roll_archive(int i,uint16_t seconds,int64_t now) {
        cfg_.sensors[i].persist_s=seconds;
        reset_window(i,now);
    }
public:
    // -1 selects relative windows. Pass the old clock to flush until this
    // call succeeds. A sample at the transition requires a later cut.
    bool window_clock(int64_t now,int64_t utc,Flush flush,void *ctx,bool split=false);
    Error configure(const Config &config, int64_t now);
    const Slot &slot(int i) const { return data_[i]; }
    const Config &config() const { return cfg_; }
    int due(int64_t now) const;
    bool record(int index, const Sample &s, Flush flush, void *ctx);
    void advance(int64_t now, Flush flush, void *ctx);
};
}
