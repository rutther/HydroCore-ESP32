#include "core.hpp"
#include "catalog.hpp"
#include <math.h>
#include <string.h>

namespace hc {
static constexpr Map tables[] = {
    {"电导率仪", 0, 5, {{"ec_value","电导率","mS/cm"}, {"resistivity_value","电阻率","Ω·cm"},
        {"temperature","温度","°C"}, {"tds_value","TDS","mg/L"}, {"salinity","盐度","mg/L"}}},
    {"pH 仪", 1, 3, {{"measurement","pH",""}, {"temperature","温度","°C"}, {"current_output","电流输出","mA"}}},
    {"腐蚀率仪", 0, 2, {{"corrosion_rate","腐蚀率","mm/a"}, {"mv_value","电位","mV"}}}
};
static_assert(width==5 && tables[unsigned(Protocol::ph)-1].count==3,
              "A701 uses the two reserved measurement slots in pH records");
const Map *lookup(Protocol p) {
    if(auto d=instrument(p)) return &d->map;
    unsigned index = static_cast<unsigned>(p) - 1u;
    return index < sizeof(tables)/sizeof(tables[0]) ? &tables[index] : nullptr;
}
uint8_t register_count(Protocol p) {
    auto m=lookup(p);
    if(auto d=instrument(p)) return d->words;
    // The pH instrument multiplexes pH/ORP in the same float. Include registers 7 and 8.
    return m?uint8_t(m->count*2+(p==Protocol::ph?2:0)):0;
}
const char *describe(Status s) {
    static const char *names[] = {"等待读取","正常","无响应","报文错误","校验失败","地址不符","仪表异常","数值无效","串口故障","数据过期","ORP 模式","模式未知","采集已停"};
    int i = static_cast<int>(s);
    return i < int(sizeof(names)/sizeof(*names)) ? names[i] : "未知";
}
const char *describe(Error e) {
    static const char *names[] = {"已保存","波特率无效","地址范围 1–247","总线上已有此地址","请选择仪表型号","至少选择一个有效参数","采样周期 1–3600 秒，入库不早于采样","总线忙，请延长采样周期",
        "请确认接线与联锁","请检查动作通道、时长和占空比","请选择计划条件和动作","计划引用了该仪表、参数或动作",
        "组合动作不能重复使用同一通道","请检查阈值与恢复值","输入报警须与执行器阻止条件一致"};
    unsigned i = static_cast<unsigned>(e);
    return i < sizeof(names)/sizeof(*names) ? names[i] : "配置无效";
}
Error validate_sensor(const Sensor &s) {
    auto map=lookup(s.protocol);
    if(!map || s.reserved) return Error::bad_model;
    if(!s.address || s.address>247) return Error::bad_address;
    if(!s.selected || s.selected>=(1u<<map->count)) return Error::no_parameters;
    if(!s.period_s || s.period_s>3600 || s.persist_s<s.period_s || s.persist_s>36000)
        return Error::bad_window;
    return Error::ok;
}
// Budget for an unanswered request as well as a successful one.
static constexpr double budget=0.85;
static double share(uint32_t baud,unsigned seconds) {
    return (12.0*11/baud+0.5)/seconds;
}
uint16_t minimum_period(const Config &cfg,int index) {
    if(!cfg.baud || index<0 || index>=slots || !lookup(cfg.sensors[index].protocol)) return 0;
    auto fits=[&](unsigned seconds) {
        double used=0;
        for(int i=0;i<slots;i++) {
            const auto &s=cfg.sensors[i];
            if(s.protocol==Protocol::none) continue;
            unsigned span=i==index?seconds:s.period_s;
            if(!span) return false;
            used+=share(cfg.baud,span);
        }
        return used<=budget;
    };
    int lo=1,hi=3600;
    if(!fits(hi)) return 0;
    while(lo<hi) {
        int mid=(lo+hi)/2;
        if(fits(mid)) hi=mid;else lo=mid+1;
    }
    return uint16_t(lo);
}
Error validate(const Config &cfg) {
    for(auto &name:cfg.input_name) if(!valid_field(name,sizeof name,6,false) ||
        (*name && (!valid_field(name,sizeof name,6,true) || terminal_label(name)))) return Error::binding;
    if(cfg.input_name[0][0] && same_label(cfg.input_name[0],cfg.input_name[1])) return Error::binding;
    switch (cfg.baud) {
    case 1200: case 2400: case 4800: case 9600: case 19200: case 38400: case 57600: case 115200: break;
    default: return Error::bad_speed;
    }
    bool occupied[248]{};
    double load = 0;
    for (auto &s : cfg.sensors) {
        if (s.protocol == Protocol::none) continue;
        auto valid=validate_sensor(s);
        if(valid!=Error::ok) return valid;
        if (occupied[s.address]) return Error::duplicate;
        occupied[s.address] = true;
        load += share(cfg.baud,s.period_s);
    }
    return load > budget ? Error::overloaded : validate_control(cfg);
}
uint16_t crc(const uint8_t *data, size_t size) {
    uint16_t v = 0xffff;
    for (size_t i = 0; i < size; ++i) {
        v ^= data[i];
        for (int k = 0; k < 8; ++k) v = (v & 1) ? (v >> 1) ^ 0xa001 : v >> 1;
    }
    return v;
}
bool request(const Sensor &s, uint8_t (&packet)[8]) {
    auto m = lookup(s.protocol);
    if (!m || !s.address || s.address > 247) return false;
    packet[0] = s.address;
    packet[1] = function_code(s.protocol);
    packet[2] = uint8_t(m->first>>8);packet[4]=0;
    packet[3] = m->first;
    packet[5] = register_count(s.protocol);
    uint16_t value = crc(packet, 6);
    packet[6] = uint8_t(value);
    packet[7] = uint8_t(value >> 8);
    return true;
}
Sample decode(const Sensor &s, const uint8_t *b, size_t n, int64_t now) {
    Sample r{};
    r.ms = now;
    auto failure = [&](Status state) { r.status = state; return r; };
    auto m = lookup(s.protocol);
    if (!n) return failure(Status::timeout);
    if (!m || !b || n < 5 || n > 256 || !s.address || s.address > 247) return failure(Status::malformed);
    if (crc(b, n)) return failure(Status::bad_crc);
    if (b[0] != s.address) return failure(Status::wrong_slave);
    auto fc=function_code(s.protocol);
    if (b[1] == (fc|128) && n == 5 && b[2]) {
        r.exception = b[2];
        return failure(Status::exception);
    }
    if (b[1] != fc || b[2] != register_count(s.protocol)*2 || n != size_t(5 + b[2])) return failure(Status::malformed);
    if(s.protocol==Protocol::ph) {
        r.warning=uint16_t((b[15]<<8)|b[16]);
        r.mode=uint16_t((b[17]<<8)|b[18]);
        r.mode_observed=true;
        if(r.mode) return failure(r.mode==1?Status::orp:Status::mode);
    }
    if(auto custom=instrument(s.protocol)) {
        for(int i=0;i<m->count;i++) {
            r.values[i]=custom->fields[i].read(b+3,custom->order);
            if((s.selected&(1<<i)) && !isfinite(r.values[i])) return failure(Status::nonfinite);
        }
        return failure(Status::valid);
    }
    static_assert(sizeof(float)==4);
    for (int i=0; i<m->count; ++i) {
        auto d = b + 3 + 4*i;
        uint32_t bits = (uint32_t(d[2])<<24) | (uint32_t(d[3])<<16) | (uint32_t(d[0])<<8) | d[1];
        memcpy(&r.values[i], &bits, 4);
        if ((s.selected & (1u << i)) && !isfinite(r.values[i])) return failure(Status::nonfinite);
    }
    return failure(Status::valid);
}
Status freshness(const Sample &sample, const Sensor &s, int64_t now) {
    if (sample.status != Status::valid) return sample.status;
    if (now < sample.ms || now - sample.ms > 2LL*s.period_s*1000) return Status::stale;
    return Status::valid;
}
void Window::add(const Sample &s, uint8_t mask) {
    alarm.add(s);
    if (s.status != Status::valid) { ++errors; return; }
    for (int i=0; i<width; ++i) if (mask & (1<<i)) {
        float v = s.values[i];
        if (!good || v < low[i]) low[i] = v;
        if (!good || v > high[i]) high[i] = v;
        last[i] = v;
        sum[i] += v;
    }
    ++good;
}
void MeterHistory::push(const Sample &sample,uint8_t fields) {
    if(selected!=fields) {
        selected=fields;
        used=head=0;
    }
    if(!fields) return;
    times[head]=sample.ms;
    valid[head]=sample.status==Status::valid;
    for(int j=0;j<width;++j)
        if(fields & (1u<<j)) values[j][head]=sample.values[j];
    head = (head + 1) % history;
    if (used < history) ++used;
}
void Poller::reset_window(int i,int64_t now) {
    auto &w=data_[i].window;
    w={};w.start_ms=now;
    const auto span=cfg_.sensors[i].persist_s*1000u;
    first_ms_[i]=epoch_at_boot_<0 || !span?0:span-uint32_t((uint64_t(now)+epoch_at_boot_)%span);
}
bool Poller::window_clock(int64_t now,int64_t utc,Flush flush,void *ctx,bool split) {
    if(now<0 || (utc!=-1 && (utc<1704067200000LL || utc>=4102444800000LL || now>utc))) return false;
    const int64_t origin=utc==-1?-1:utc-now;
    if(!split && epoch_at_boot_==origin) return true;
    // Preflight the entire transition before publishing any partial windows.
    for(int i=0;i<slots;++i) {
        if(!lookup(cfg_.sensors[i].protocol)) continue;
        auto &d=data_[i];
        if(d.window.start_ms>now || ((d.window.good || d.window.errors) && (!flush || d.latest.ms>=now)))
            return false;
    }
    advance(now,flush,ctx);
    for(int i=0;i<slots;++i) {
        const auto &w=data_[i].window;
        if(w.good || w.errors) flush({i,cfg_.sensors[i],w,now},ctx);
    }
    const bool keep_deadline=epoch_at_boot_<0 && origin<0;
    epoch_at_boot_=origin;
    for(int i=0;i<slots;++i) {
        const auto length=first_ms_[i]?first_ms_[i]:cfg_.sensors[i].persist_s*1000u;
        const auto elapsed=now-data_[i].window.start_ms;
        reset_window(i,now);
        if(keep_deadline && elapsed>=0 && elapsed<length) first_ms_[i]=length-uint32_t(elapsed);
    }
    return true;
}
Error Poller::configure(const Config &cfg, int64_t now) {
    auto err = validate(cfg);
    if (err != Error::ok) return err;
    for (int i=0; i<slots; ++i) {
        if (cfg.baud == cfg_.baud && !memcmp(&cfg.sensors[i], &cfg_.sensors[i], sizeof(Sensor))) continue;
        data_[i] = {};
        data_[i].due_ms = now;
        cfg_.sensors[i]=cfg.sensors[i];
        reset_window(i,now);
    }
    cfg_ = cfg;
    return Error::ok;
}
int Poller::due(int64_t now) const {
    int found = -1;
    for (int k=0; k<slots; ++k) {
        int i = (k + next_) % slots;
        if (lookup(cfg_.sensors[i].protocol) && now >= data_[i].due_ms &&
            (found < 0 || data_[i].due_ms < data_[found].due_ms)) found = i;
    }
    return found;
}
void Poller::advance(int64_t now, Flush flush, void *ctx) {
    for (int i=0; i<slots; ++i) {
        auto &s = cfg_.sensors[i];
        auto &w = data_[i].window;
        if (!lookup(s.protocol)) continue;
        int64_t span = s.persist_s * 1000LL;
        const int64_t length=first_ms_[i]?first_ms_[i]:span;
        if (now - w.start_ms < length) continue;
        const int64_t end=w.start_ms+length;
        if ((w.good || w.errors) && flush) flush({i,s,w,end},ctx);
        first_ms_[i]=0;
        int64_t start = now - (now - end) % span;
        w = {};
        w.start_ms = start;
    }
}
bool Poller::record(int i, const Sample &sample, Flush flush, void *ctx) {
    if (i<0 || i>=slots || !lookup(cfg_.sensors[i].protocol) || sample.ms < data_[i].due_ms ||
        sample.ms < data_[i].window.start_ms) return false;
    advance(sample.ms, flush, ctx);
    auto &item = data_[i];
    auto &s = cfg_.sensors[i];
    int64_t delta = s.period_s * 1000LL;
    const int64_t missed=(sample.ms-item.due_ms)/delta;
    item.due_ms += (1+missed)*delta;
    item.latest = sample;
    item.latest.skipped=missed>UINT32_MAX?UINT32_MAX:uint32_t(missed);
    item.window.add(sample,s.selected);
    if(s.protocol==Protocol::ph && !item.window.good) item.window.alarm.tracked=true;
    next_ = (i+1) % slots;
    return true;
}
}
