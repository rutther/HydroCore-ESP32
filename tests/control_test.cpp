#include "control.hpp"
#include "rehearsal.hpp"
#include "app.hpp"
#include "inspection.hpp"
#include "action_test.hpp"
#include "installation.hpp"
#include "meters.hpp"
#include "decisions.hpp"
#include "storage.hpp"
#include <stdio.h>
#include <assert.h>
#include <math.h>
using namespace hc;
static void pattern_tests() {
    Config c=defaults(),read{};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[4]={Load::motor,Contact::pwm,Guard::none};
    c.commands[0]={1,100,11,2,3};
    auto &r=c.rules[0];r.enabled=r.mask=1;r.trigger=Trigger::interval;r.interval_s=1;
    auto &other=c.rules[1];other=r;other.interval_s=4;
    auto &a=c.commands[0];assert(validate(c)==Error::ok);
    assert(a.active_seconds()==5 && a.starts()==3);
    auto bytes=pack(c,49);uint32_t generation=0;
    assert(bytes.size()==436 && bytes.bytes[4]==12 && unpack(bytes,read,generation));
    assert(generation==49 && read.commands[0].off_s==3 && read.commands[0].on_s==2);
    for(size_t i=0;i<bytes.size();i++) {
        bytes.bytes[i]^=0x08;assert(!unpack(bytes,read,generation));bytes.bytes[i]^=0x08;
    }
    Installation v{};v.cfg=c;auto copy=InstallImage::encode(v);Installation reread{};
    assert(copy.body_size()+4==477 && copy.decode(reread) && same_config(reread.cfg,c));
    auto ordinary=c;ordinary.commands[0]={1,100,11};
    assert(protected_edit(c,ordinary));
    auto old=pack(ordinary,48);assert(old.size()==404 && old.bytes[4]==6);
    Record banks[2]={old,bytes};Saved latest{};
    assert(recover(banks,latest) && latest.generation==49 && latest.cfg.commands[0].cycle()==5);
    assert(assess(banks,latest,{&bytes,false,3})==Integrity::clean);
    a={1,100,43200,1800,1800};
    assert(validate(c)==Error::ok && a.active_seconds()==21600 && a.starts()==12);
    assert(unpack(pack(c,50),read,generation) && read.commands[0].seconds==43200);
    auto expect_bad=[&](Command cmd) {
        a=cmd;assert(validate(c)!=Error::ok && !unpack(pack(c,50),read,generation));
    };
    expect_bad({1,100,43201,1,1});expect_bad({1,100,20,0,3});expect_bad({1,100,20,3,0});
    expect_bad({1,100,3,2,1});expect_bad({1,100,43200,3599,2});expect_bad({5,75,10,1,2});
    c.bindings[0].contact=Contact::nc;expect_bad({1,100,12,2,3});
    c.bindings[0].contact=Contact::no;a={1,100,11,2,3};
    ActionTest drill;drill.select(c,0);drill.level(0);assert(drill.start() && drill.duty()==100);
    drill.advance(2);assert(drill.stage==ActionTest::running && !drill.duty());
    drill.advance(3);assert(drill.duty()==100);drill.advance(2);drill.level(1);
    drill.level(0);drill.advance(3);assert(!drill.duty() && drill.stage==ActionTest::cut);
    Engine e;OutputCheck check;Sample samples[slots]{};int8_t di[2]={0,0};
    auto tick=[&](int64_t t) {
        auto out=e.evaluate(c,samples,di,t);
        assert(check.observe(c,out,samples,di,t,-1,false));
        assert(check.at(t).relay_n[0]==!out.duty[0]);
        return out;
    };
    tick(0);
    for(int t=1000;t<12000;t+=100) {
        auto frame=tick(t);assert(frame.state[0]==Decision::running);
        bool on=(t<3000 || (t>=6000 && t<8000) || t>=11000);
        assert(bool(frame.duty[0])==on && frame.resting==unsigned(!on));
        if(t==2900 || t==7900) assert(check.at(t+100).empty());
        if(t==5900 || t==10900) assert(check.at(t+100).empty());
        if(t==4000 || t==8000) assert(frame.state[1]==Decision::occupied);
        for(unsigned bit=1;bit<=128;bit<<=1) {
            auto altered=frame;
            altered.resting^=bit;
            auto guard=check;
            assert(!guard.observe(c,altered,samples,di,t,-1,false));
            assert(guard.at(t).empty() && !guard.observe(c,frame,samples,di,t,-1,false));
        }
        if(t==3100) {
            auto bad=check;frame.duty[0]=100;
            assert(!bad.observe(c,frame,samples,di,t,-1,false));
        }
    }
    assert(tick(12000).state[0]==Decision::complete);
    other.enabled=0;e.reset();check.clear();
    tick(0);tick(1000);assert(!tick(3000).duty[0]);
    di[0]=1;assert(tick(3500).state[0]==Decision::interlock && !e.result().resting);
    di[0]=0;assert(!tick(6000).duty[0]);
    // Per-millisecond reference. The second pulse ends in a rest, followed by
    // either a step delay or a still-running PWM branch.
    c.bindings[1]=c.bindings[0];
    c.commands[1]={2,100,8,1,2};
    c.commands[2]={5,67,13};
    r.mask=7;r.interval_s=60;
    for(unsigned serial=0;serial<2;serial++) {
        r.sequence=serial;r.pause_s=serial?2:0;
        assert(validate(c)==Error::ok);
        e.reset();check.clear();tick(0);
        for(int t=0;t<=36000;t++) {
            auto out=tick(60000+t);
            int second=t-(serial?13000:0),motor=t-(serial?23000:0);
            bool k1=t<11000 && (t<2000 || (t>=5000 && t<7000) || t>=10000);
            bool k2=second>=0 && second<8000 && (second<1000 ||
                    (second>=3000 && second<4000) || (second>=6000 && second<7000));
            unsigned rest=(t<11000 && !k1?1:0) | (second>=0 && second<8000 && !k2?2:0);
            auto image=check.at(60000+t);
            assert(out.resting==rest && image.relay_n[0]==!k1 && image.relay_n[1]==!k2);
            assert(image.pwm[0]==(motor>=0 && motor<13000?67:0));
            assert(image.relay_n[2] && image.relay_n[3] && !image.pwm[1]);
            if(t==4999 || (serial && (t==12999 || t==22999))) assert(check.at(60001+t).relay_n[t==12999?1:0]);
            if(serial && t==22999) assert(!check.at(60001+t).pwm[0]);
        }
    }
    puts("PASS: 72002 ms checks of simultaneous and serial relay rests, deadlines, PWM and gaps");
    puts("PASS: V12 relay cycles, truncated pulse, backups, protected changes, conflict, independent cut and no resumption");
}
static void reduction_tests() {
    Config cfg=defaults(),read{};
    cfg.sensors[0]={Protocol::ph,9,7,0,1,10};
    cfg.bindings[0]={Load::lamp,Contact::no,Guard::none};
    cfg.commands[0]={1,100,2};
    auto &p=cfg.rules[0];p.count=1;p.mask=p.enabled=1;
    p.trigger=Trigger::all;
    p.when[0]={9,Protocol::ph,0,0,8,7.5f};
    auto &interval=cfg.rules[1];interval.trigger=Trigger::interval;interval.mask=1;interval.interval_s=350;
    auto &daily=cfg.rules[2];daily.trigger=Trigger::daily;daily.mask=1;daily.minute=998;daily.weekdays=10;
    uint32_t generation=0;
    PollHistory h;Sample s[slots]{};auto &x=s[0];x.status=Status::valid;
    auto &sensor=cfg.sensors[0];
    for(int i=1;i<=17;i++) {x.ms=1000*i;x.values[0]=float(i);h.record(0,sensor,x);}
    p.hours={125,360,23};p.hourly=7;p.sustain_s=10;
    for(uint8_t k=1;k<=9;k++) {
        p.reduction.code=k;
        auto bytes=pack(cfg,33);
        assert(bytes.bytes[4]==11 && unpack(bytes,read,generation) && generation==33);
        auto &t=read.rules[0];assert(t.reduction.code==k && t.hours.days==23 && t.hours.start==125);
        assert(t.sustain_s==10 && t.hourly==7 && read.rules[1].interval_s==350 && read.rules[2].weekdays==10);
        float out=0;
        auto n=int(t.reduction.count());
        assert(h.read(0,sensor,x,0,t.reduction,0,out)==n);
        assert(out==(k<=3?17.f-(n-1)*.5f:k<=6?18.f-n:17.f));
        assert(h.read(0,sensor,x,0,t.reduction,16000,out)==2);
    }
    p.reduction.code=13;assert(validate(cfg)==Error::plan && !unpack(pack(cfg,34),read,generation));
    p.reduction.code=1;p.sustain_s=p.hourly=0;p.hours={};
    interval.reduction.code=1;assert(validate(cfg)==Error::plan);interval.reduction.code=0;
    static App app;
    Record banks[2]={pack(cfg,1),{}};app.start(banks,false,true,0);
    assert(!app.screen().config_fault);
    auto poll=[&](int t,float value,Status state=Status::valid) {
        x.ms=t;x.values[0]=value;x.status=state;
        assert(app.accept(0,x,nullptr,nullptr));app.decide(t,-1);
        return app.screen().decision.state[0];
    };
    assert(poll(0,7)==Decision::collecting);
    for(int t=1;t<1000;t++) app.decide(t,-1);
    assert(app.screen().decision.gathered[0]==1);
    assert(poll(1000,7)==Decision::collecting && poll(2000,7)==Decision::ready);
    assert(poll(3000,9)==Decision::ready && poll(4000,8)==Decision::running);
    auto &live=app.screen();
    assert(live.decision.compared[0][0]==8 && !app.shadow(4000).empty());
    assert(poll(5000,7,Status::timeout)==Decision::invalid && app.shadow(5000).empty());
    assert(poll(6000,7)==Decision::collecting && poll(7000,7)==Decision::collecting);
    assert(poll(9000,7)==Decision::collecting && live.decision.gathered[0]==1);
    assert(poll(10000,7)==Decision::collecting && poll(11000,7)==Decision::ready);
    assert(poll(12000,8)==Decision::ready && poll(13000,9)==Decision::running);
    const auto &proof=live.log.at(0).proof;
    assert(proof.reduction.code==1 && proof.last(0)==9 && proof.inputs[0][0]==7 && proof.inputs[0][1]==8 && proof.row[0].value==8);
    h.clear();
    for(int i=0;i<3;i++) {x.ms=11000+1000*i;x.values[0]=float(i+7);h.record(0,sensor,x);}
    auto bad=live.decision;bad.compared[0][0]=9;
    OutputCheck check;
    assert(!check.observe(cfg,bad,s,live.levels,13000,-1,true,0,CalendarStep::closed,0,&h));
    check.clear();
    assert(check.observe(cfg,live.decision,s,live.levels,13000,-1,true,0,CalendarStep::closed,0,&h));
    puts("PASS: V11 mixed triggers, 9 rolling reductions, repeated ticks, missing polls, raw vs decision, independent veto");
}
static void joint_tests() {
    Config cfg=defaults();
    cfg.sensors[0]={Protocol::ph,9,7,0,1,10};
    cfg.bindings[0]={Load::pump,Contact::no,Guard::none};
    cfg.commands[0]={1,100,1};
    auto &p=cfg.rules[0];p.count=2;p.mask=p.enabled=1;
    p.trigger=Trigger::all;
    p.when[0]={9,Protocol::ph,0,0,8,7.5f};
    p.when[1]={9,Protocol::ph,0,1,6.5f,7};
    Engine e;
    int8_t di[2]{};
    Sample s[slots]{};
    auto feed=[&](int t,float v) {
        s[0].ms=t;s[0].status=Status::valid;s[0].values[0]=v;
        return e.evaluate(cfg,s,di,t);
    };
    assert(condition_conflict(p).first==1 && !condition_conflict(p).recovery);
    assert(feed(0,7).state[0]==Decision::contradiction);
    auto other=p;other.when[1].metric=1;assert(!condition_conflict(other).first);
    other.when[1].metric=0;other.when[1].address=8;assert(!condition_conflict(other).first);
    other.when[1].address=9;other.when[1].protocol=Protocol::ec;assert(!condition_conflict(other).first);
    auto old=cfg;
    p.trigger=Trigger::any;
    p.when[1].recover=7.6f;
    assert(condition_conflict(p).recovery && feed(1,7).state[0]==Decision::contradiction);
    p.when[1].recover=7.5f;
    assert(!condition_conflict(p).first && feed(2,7.5f).state[0]==Decision::ready);
    assert(feed(3,8).qualified[0]==1 && feed(1003,7.5f).state[0]==Decision::complete);
    assert(feed(1004,7.5f).state[0]==Decision::ready && feed(1005,6.5f).qualified[0]==2);
    auto same=p;same.when[1]={9,Protocol::ph,0,0,9,7};
    assert(recovery_value(same,0)==7 && recovery_value(same,1)==7);
    static App device;
    Record banks[2]={pack(cfg,1),{}};device.start(banks,false,true,0);
    assert(!device.queue(old));
    banks[0]=pack(old,1);device.start(banks,false,true,0);
    device.decide(1,-1);
    assert(!device.screen().config_fault && device.screen().decision.state[0]==Decision::contradiction);
    old.rules[0].enabled=0;assert(device.queue(old));
    puts("PASS: same point AND vs OR, common reset, other measurements, prior conflicting plan can be disabled");
}
static void time_estimates() {
    auto c=defaults();
    c.sensors[0]={Protocol::ph,9,7,0,10,10};
    c.sensors[1]={Protocol::ec,10,31,0,3,10};
    c.commands[0]={1,100,4};c.commands[1]={2,100,2};
    auto &r=c.rules[0];r.trigger=Trigger::all;r.mask=3;
    r.count=1;r.when[0]={9,Protocol::ph,0,0,8,7};
    assert(first_cycle_seconds(c,r)==14);
    r.reduction.code=3;assert(first_cycle_seconds(c,r)==104);
    r.sustain_s=11;assert(first_cycle_seconds(c,r)==124);
    r.count=2;r.when[1]={10,Protocol::ec,0,0,2,1};
    assert(first_cycle_seconds(c,r)==124);
    r.trigger=Trigger::any;assert(first_cycle_seconds(c,r)==106);
    r.sequence=1;r.pause_s=3;assert(first_cycle_seconds(c,r)==111);
    r.when[1].address=247;assert(!first_cycle_seconds(c,r));
    r.trigger=Trigger::interval;r.interval_s=40;
    assert(first_cycle_seconds(c,r)==49);
    puts("PASS: work hours budget accounts for recovery, cadence, sustained evidence and step pauses");
}
static void adjacent_windows() {
    constexpr int64_t monday=28401120,shift=monday+1440+480;
    Config c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,4};
    c.sensors[0]={Protocol::ph,9,7,0,1,10};
    auto &p=c.rules[0];p.trigger=Trigger::all;p.mask=p.count=p.enabled=1;
    p.when[0]={9,Protocol::ph,0,0,8,7};p.hours={480,1440,3};
    Engine e;Sample s[slots]{};int8_t di[2]{};PollHistory h{};
    auto tick=[&](int t,int64_t minute,unsigned part,float v=7) {
        s[0].status=Status::valid;s[0].ms=t;s[0].values[0]=v;
        h.record(0,c.sensors[0],s[0]);
        return e.evaluate(c,s,di,t,minute,0,CalendarStep::allow,part,&h);
    };
    assert(tick(0,shift-1,55000).state[0]==Decision::ready);
    assert(tick(5000,shift,0,8).state[0]==Decision::waiting);
    assert(tick(6000,shift,1000).state[0]==Decision::ready);
    assert(tick(7000,shift,2000,8).state[0]==Decision::running);
    e.reset();h.clear();p.reduction.code=1;
    for(int i=0;i<3;i++) tick(i*1000,shift-1,50000+i*1000);
    auto cold=tick(3000,shift,0,11);
    assert(cold.state[0]==Decision::collecting && cold.gathered[0]==1);
    e.reset();h.clear();p.reduction={};
    tick(0,shift-1,50000);
    auto active=tick(1000,shift-1,51000,8);
    assert(active.duty[0]);
    OutputCheck veto;
    assert(veto.observe(c,active,s,di,1000,shift-1,true,0,CalendarStep::allow,51000));
    assert(!tick(1010,shift,0,8).duty[0]);
    assert(!veto.observe(c,active,s,di,1010,shift,true,0,CalendarStep::allow,0));
    e.reset();h.clear();tick(0,monday+1439,50000);
    tick(1000,monday+1439,51000,8);
    assert(tick(1010,monday+1440,0,8).duty[0]); // midnight, same shift
    e.reset();p.trigger=Trigger::interval;p.count=0;p.interval_s=5;
    assert(tick(0,shift-1,46000).interval_left[0]==5);
    auto renewed=tick(1000,shift,0);
    assert(renewed.interval_left[0]==5 && !renewed.duty[0]);
    assert(tick(6000,shift,5000).duty[0]);
    // A shift boundary must not reset a rolling limit or bypass the cooldown.
    e.reset();p.hourly=1;
    tick(0,shift-1,46000);assert(tick(5000,shift-1,51000).duty[0]);
    tick(9000,shift-1,55000);
    assert(tick(14000,shift,0).state[0]==Decision::limited);
    e.reset();p.hourly=0;p.cooldown_s=60;
    tick(0,shift-1,46000);tick(5000,shift-1,51000);
    assert(tick(9000,shift-1,55000).state[0]==Decision::complete);
    assert(tick(14000,shift,0).state[0]==Decision::cooldown);
    assert(e.cooldown(0,14000)==55);
    e.reset();p.cooldown_s=0;p.hours={};
    tick(0,shift-1,56000);
    assert(tick(5000,shift,1000).duty[0]);
    puts("PASS: adjacent 24-hour shifts separate recovery, aggregate, group output and interval wait");
}
static void window_tests() {
    constexpr int64_t monday=28401120; // 2024-01-01
    Hours night{1350,180,1};
    assert(night.contains(monday+1350) && !night.contains(monday+1349));
    assert(night.contains(monday+1529) && !night.contains(monday+1530));
    assert(!night.contains(monday+1440+1350));
    assert(night.fits(monday+1529,56000,4) && !night.fits(monday+1529,56001,4));
    assert(!night.fits(monday+1529,60000,1));
    assert(night.fits(monday+1350,0,10800) && !night.fits(monday+1350,0,10801));
    Hours sunday{1380,120,64};
    assert(sunday.contains(monday+59) && !sunday.contains(monday+60));
    Hours day{0,1440,31};
    assert(day.contains(monday+5*1440-1) && !day.contains(monday+5*1440));
    Config c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.bindings[1]={Load::valve,Contact::no,Guard::none};
    c.commands[0]={1,100,4};c.commands[1]={2,100,3};
    c.sensors[0]={Protocol::ph,9,7,0,1,10};
    auto &p=c.rules[0];p.trigger=Trigger::all;p.mask=p.count=p.enabled=1;
    p.when[0]={9,Protocol::ph,0,0,8,7};p.hours=night;
    auto &q=c.rules[1];q.trigger=Trigger::interval;q.interval_s=2;q.mask=3;q.sequence=2;
    q.pause_s=3600;q.hours=day;q.hourly=12;
    auto &d=c.rules[2];d.trigger=Trigger::daily;d.mask=1;d.weekdays=67;
    auto &t=c.rules[3];t=p;t.enabled=0;t.count=3;t.sustain_s=3600;t.hourly=8;
    t.when[1]={9,Protocol::ph,1,1,2.5f,3};t.when[2]={9,Protocol::ph,2,0,5.5f,3};
    Config read{};uint32_t gen=0;
    for(int mask=1;mask<128;mask++) {
        t.hours={1439,1440,uint8_t(mask)};
        auto packed=pack(c,99);
        assert(validate(c)==Error::ok && packed.bytes[4]==10 && unpack(packed,read,gen));
        const auto &rr=read.rules[3];
        assert(rr.hours.days==mask && rr.hours.span==1440 && rr.hours.start==1439);
        assert(rr.hourly==8 && rr.sustain_s==3600 && rr.when[1].op().low() && rr.when[2].metric==2);
        assert(rr.when[1].trip==2.5f && rr.when[2].trip==5.5f && source(read,rr.when[2])==0);
        assert(read.rules[2].weekdays==67 && read.rules[1].sequence==2 && read.rules[1].interval_s==2);
        auto again=pack(read,99);assert(!memcmp(&again,&packed,sizeof(Record)));
    }
    d.hours=day;assert(validate(c)==Error::plan);d.hours={};
    p.hours={1,0,1};assert(validate(c)==Error::plan);p.hours=night;
    Engine engine; Sample samples[slots]{};int8_t di[2]={0,0};
    auto tick=[&](int ms,int64_t minute,float ph=7){
        samples[0].status=Status::valid;samples[0].ms=ms;samples[0].values[0]=ph;
        return engine.evaluate(c,samples,di,ms,minute).state[0];
    };
    assert(tick(0,-1)==Decision::clock && tick(1,monday+1349)==Decision::outside);
    assert(engine.evaluate(c,samples,di,2,monday+1350).state[0]==Decision::waiting);
    assert(tick(3,monday+1350,8)==Decision::waiting);
    assert(tick(4,monday+1350)==Decision::ready && tick(5,monday+1350,8)==Decision::running);
    assert(tick(6,monday+1349)==Decision::clock && !engine.result().duty[0]);
    assert(tick(7,monday+1529)==Decision::clock);
    assert(tick(8,monday+1529)==Decision::ready && tick(9,monday+1529,8)==Decision::running);
    OutputCheck check;
    assert(!check.observe(c,engine.result(),samples,di,9,monday+1530));
    assert(tick(10,monday+1530)==Decision::outside && !engine.result().duty[0]);
    engine.reset();p.enabled=0;q.enabled=1;q.hours=night;
    assert(tick(0,monday+1349)==Decision::off && engine.result().state[1]==Decision::outside);
    tick(100,monday+1350);assert(engine.result().interval_left[1]==2);
    tick(2100,monday+1350);assert(engine.result().duty[1]);
    tick(2200,-1);assert(engine.result().state[1]==Decision::clock && !engine.result().duty[1]);
    engine.reset();auto &limit=c.rules[1];limit.hours=night;
    tick(0,monday+1529);assert(engine.result().state[1]==Decision::too_late);
    assert(!engine.result().duty[1]);
    // 3607 seconds for both steps and the pause, then include 2s BEFORE starting.
    auto left=[&](int ms,unsigned part) -> const Result& {
        return engine.evaluate(c,samples,di,ms,monday+1469,0,CalendarStep::allow,part);
    };
    engine.reset();engine.quiesce(c,0,true);
    auto preview=[&](unsigned part){return engine.preview(c,1,0,monday+1469,part);};
    assert(preview(51000).window==ResumeTimer::open && preview(51000).seconds==2);
    assert(preview(51001).window==ResumeTimer::too_short && preview(60000).window==ResumeTimer::clock);
    assert(engine.preview(c,1,0,monday+1530,0).window==ResumeTimer::outside);
    assert(engine.result().stopped && !engine.result().duty[1]);
    engine.reset();assert(left(0,51001).state[1]==Decision::too_late && !engine.result().interval_left[1]);
    engine.reset();assert(left(0,51000).interval_left[1]==2);
    assert(left(1999,52999).interval_left[1]==1);
    assert(left(2000,53000).state[1]==Decision::running);
    engine.reset();left(0,51000);assert(left(2001,53001).state[1]==Decision::too_late);
    limit.hours={0,60,127};assert(validate(c)==Error::plan);
    limit.hours=night;p.hours={0,60,1};p.sustain_s=3596;
    assert(validate(c)==Error::plan);p.sustain_s--;assert(validate(c)==Error::ok);
    puts("PASS: V10 windows, all weekday masks, overnight cutoff, stale samples, discontinuity, trip and interval");
}
static void overlap_timing_tests() {
    // At 00:00:40: a 15 s own cooldown, 10 s fresh evidence and 2 s command.
    Config c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,2};c.sensors[0]={Protocol::ph,9,7,0,1,10};
    auto &p=c.rules[0];p.trigger=Trigger::all;p.mask=p.count=p.enabled=1;
    p.when[0]={9,Protocol::ph,0,0,8,7};p.hours={0,1,127};
    p.sustain_s=10;p.cooldown_s=15;
    auto &q=c.rules[1];q.trigger=Trigger::interval;q.interval_s=10;q.mask=1;q.hours=p.hours;
    assert(validate(c)==Error::ok);
    Engine e;Sample a[slots]{};int8_t di[2]={0,0};
    const int64_t day=20444*1440LL;
    auto tick=[&](int sec,int within,float ph) -> const Result& {
        a[0].ms=sec*1000;a[0].status=Status::valid;a[0].values[0]=ph;
        return e.evaluate(c,a,di,sec*1000,day,0,CalendarStep::allow,within);
    };
    assert(tick(0,28000,7).state[0]==Decision::ready);
    for(int i=1;i<=11;i++) tick(i,28000+i*1000,8);
    assert(e.result().duty[0]);
    e.quiesce(c,12000,true);
    auto own=e.preview(c,0,12000,day,40000);
    q.enabled=1;p.enabled=0;
    auto shared=e.preview(c,1,12000,day,42000);
    e.quiesce(c,12000,false);
    assert(tick(12,42000,7).interval_left[1]==10);
    assert(tick(22,52000,7).state[1]==Decision::cooldown);
    assert(tick(23,53000,7).state[1]==Decision::too_late && !e.result().duty[0]);
    e.reset();p.enabled=1;q.enabled=0;p.sustain_s=0;p.reduction.code=1;c.sensors[0].period_s=10;
    assert(validate(c)==Error::ok && first_cycle_seconds(c,p)==32);
    e.quiesce(c,0,true);
    auto polls=e.preview(c,0,0,day,45000);
    printf("preview: own=%u shared=%u cadence=%u\n",unsigned(own.window),unsigned(shared.window),unsigned(polls.window));
    fflush(stdout);
    assert(own.window==ResumeTimer::too_short);
    assert(shared.window==ResumeTimer::first_blocked && shared.seconds==15);
    p.sustain_s=0;p.hours={};p.trigger=Trigger::daily;p.minute=1;p.once_day=20444;
    p.count=0;p.reduction.code=0;
    assert(validate(c)==Error::ok);
    e.reset();e.evaluate(c,a,di,0,day+2);
    e.quiesce(c,10,true);
    assert(e.preview(c,0,10,day,0).window==ResumeTimer::closed_date);
    e.quiesce(c,20,false);
    assert(e.evaluate(c,a,di,20,day).state[0]==Decision::clock);
    assert(e.evaluate(c,a,di,60020,day+1).state[0]==Decision::clock && !e.result().duty[0]);
    e.reset();p.trigger=Trigger::all;p.minute=0;p.once_day=0;p.count=1;p.hours={0,1,127};p.reduction.code=1;
    e.quiesce(c,0,true);
    assert(polls.window==ResumeTimer::cadence);
    assert(e.preview(c,0,0,day,28000).window==ResumeTimer::open);
    assert(e.preview(c,0,0,day,28001).window==ResumeTimer::cadence);
}
static void resume_timing_tests() {
    overlap_timing_tests();
    {
        Config c=defaults();
        c.bindings[0]={Load::pump,Contact::no,Guard::none};
        c.commands[0]={1,100,2};c.sensors[0]={Protocol::ph,9,7,0,10,10};
        auto &p=c.rules[0];p.trigger=Trigger::all;p.mask=p.count=p.enabled=1;
        p.when[0]={9,Protocol::ph,0,0,8,7};p.hours={0,1,127};
        p.sustain_s=1;p.cooldown_s=25;
        constexpr int64_t day=20444*1440LL;
        assert(validate(c)==Error::ok);
        Engine e;e.on_boot(c,0);e.quiesce(c,0,true);
        auto preview=e.preview(c,0,0,day,30000);
        p.hourly=1;Record banks[2]={pack(c,1),{}};
        App ui;ui.start(banks,false,true,0);ui.halt(true);
        auto wait=[&](){return Inspection::capture(ui.screen(),{}).result.limit_wait[0];};
        ui.decide(1000,day,1000);auto prior=wait();
        ui.panel_screen(ui.screen().network);auto on=wait();
        ui.decide(1010,day,1010);auto after=wait();
        printf("panel sampling: cadence=%u wait=%u/%u/%u\n",unsigned(preview.window),prior,on,after);
        fflush(stdout);
        assert(prior==3599 && on==prior && after==prior);
        ui.halt(false);ui.observe_outputs(0,1020);ui.decide(1020,day,1020);
        assert(Inspection::capture(ui.screen(),{},10000).result.limit_wait[0]==0);
        printf("after resume: state=%u wait=%u\n",unsigned(ui.screen().decision.state[0]),wait());
        fflush(stdout);
        assert(wait()==3599);
        assert(preview.window==ResumeTimer::cadence);
    }
    Config c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.commands[0]={1,100,2};
    auto &p=c.rules[0];p.trigger=Trigger::interval;p.interval_s=10;
    p.mask=1;p.enabled=1;p.cooldown_s=65535;
    assert(validate(c)==Error::ok);
    Engine e;
    Sample samples[slots]{};int8_t levels[2]={0,0};
    auto tick=[&](int64_t ms){return e.evaluate(c,samples,levels,ms).state[0];};
    assert(tick(0)==Decision::waiting);
    e.quiesce(c,5000,true);assert(tick(24000)==Decision::stopped);
    assert(e.resume_wait(c,0,25000)==10);
    e.quiesce(c,25000,false);assert(tick(25000)==Decision::waiting);
    assert(e.result().interval_left[0]==10 && p.cooldown_s==65535);
    assert(tick(34000)==Decision::waiting && tick(34999)==Decision::waiting);
    assert(tick(35000)==Decision::running && e.result().duty[0]);
    e.quiesce(c,36000,true);
    assert(e.resume_wait(c,0,36000)==65535 && e.resume_wait(c,0,37000)==65534);
    e.quiesce(c,37000,false);
    const auto end=36000+65535LL*1000;
    assert(e.protected_until(0)==end);
    assert(tick(37000)==Decision::cooldown && !e.result().duty[0]);
    assert(tick(47000)==Decision::cooldown && !e.result().duty[0]);
    assert(tick(end-1)==Decision::cooldown && tick(end)==Decision::running);
    e.on_boot(c,0);e.quiesce(c,1000,true);
    assert(e.resume_wait(c,0,1000)==65544);
    e.quiesce(c,1000,false);
    assert(tick(65534999)==Decision::cooldown && tick(65535000)==Decision::waiting);
    assert(tick(65544999)==Decision::waiting && tick(65545000)==Decision::running);
    p.hourly=1;p.cooldown_s=5;e.on_boot(c,0);e.quiesce(c,1000,true);
    assert(e.resume_wait(c,0,1000)==3609);
    e.quiesce(c,1000,false);
    assert(tick(3599999)==Decision::limited && tick(3600000)==Decision::waiting);
    assert(tick(3609999)==Decision::waiting && tick(3610000)==Decision::running);
    puts("PASS: resume before first start fires after 10 s, interrupted run retains 65535 s channel protection");
}
static void hourly_tests() {
    Config c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.commands[0]={1,100,1};
    c.sensors[0]={Protocol::ph,9,7,0,1,10};
    auto &p=c.rules[0];p.trigger=Trigger::interval;p.interval_s=1;p.mask=1;p.enabled=1;
    auto &b=c.rules[1];b.trigger=Trigger::daily;b.mask=1;b.weekdays=126;
    auto &t=c.rules[2];t.trigger=Trigger::all;t.count=t.mask=1;t.sustain_s=3600;
    t.when[0]={9,Protocol::ph,0,0,8,7};
    Config read{};uint32_t generation;
    for(int k=1;k<=12;k++) {
        p.hourly=k;t.hourly=13-k;
        auto bytes=pack(c,33);
        assert(bytes.bytes[4]==9 && unpack(bytes,read,generation));
        assert(read.rules[0].hourly==k && read.rules[1].weekdays==126);
        assert(read.rules[2].hourly==13-k && read.rules[2].sustain_s==3600);
    }
    b.hourly=1;
    assert(validate(c)==Error::plan && !unpack(pack(c,33),read,generation));
    b.hourly=0;p.hourly=13;assert(validate(c)==Error::plan);
    p.hourly=2;
    Engine engine;
    Sample samples[slots]{};int8_t levels[2]={0,0};
    auto at=[&](int64_t ms){return engine.evaluate(c,samples,levels,ms).state[0];};
    assert(at(0)==Decision::waiting && at(1000)==Decision::running);
    levels[0]=1;assert(at(1010)==Decision::interlock);
    levels[0]=0;assert(at(1020)==Decision::waiting && at(2020)==Decision::running);
    assert(at(2600)==Decision::running && at(3020)==Decision::complete);
    assert(at(3100)==Decision::limited && engine.result().limit_wait[0]==3598);
    engine.quiesce(c,3110,true);engine.quiesce(c,3120,false);
    assert(at(3600999)==Decision::limited && at(3601000)==Decision::waiting);
    assert(at(3602000)==Decision::running);
    engine.on_boot(c,10000);
    assert(at(10000)==Decision::limited && at(3609999)==Decision::limited && at(3610000)==Decision::waiting);
    engine.reset();p.hourly=0;
    for(int i=0;i<30;i++) {
        at(i*2000);assert(at(i*2000+1000)==Decision::running);
    }
    engine.quiesce(c,60000,false);p.hourly=12;
    assert(at(60010)==Decision::limited && at(3636999)==Decision::limited && at(3637000)==Decision::waiting);
    engine.reset();p=t;p.sustain_s=0;p.hourly=p.enabled=1;
    auto ph=[&](int64_t ms,float v){
        samples[0].ms=ms;samples[0].status=Status::valid;samples[0].values[0]=v;
        return at(ms);
    };
    assert(ph(0,6)==Decision::ready && ph(1,9)==Decision::running);
    assert(ph(1001,9)==Decision::complete && ph(2000,6)==Decision::limited);
    assert(ph(3600001,9)==Decision::waiting && ph(3600002,6)==Decision::ready && ph(3600003,9)==Decision::running);
    puts("PASS: rolling group starts, partial stops, edits, reboot hold, expiry and rearming");
}
static void repeated_tests() {
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,2};
    c.commands[1]={2,100,3};
    c.commands[2]={1,100,1};
    auto &r=c.rules[0];r.trigger=Trigger::interval;r.interval_s=2;r.mask=7;r.sequence=1023;
    r.visits=0x3121; // 01 K1 → 02 K2 → 01 K1 → 03 K1
    r.gaps[1]=4;r.cooldown_s=30;r.enabled=1;
    assert(validate(c)==Error::ok);
    Record rec=pack(c,33);
    Config check{};uint32_t gen=0;assert(rec.bytes[4]==19 && unpack(rec,check,gen) && gen==33 && same_config(c,check));
    assert(rec.size()==route_size);
    for(size_t n=0;n<route_size;n++) {
       auto broken=rec;broken.bytes[n]^=1;
       assert(!unpack(broken,check,gen));
    }
    Installation install{},read{};install.cfg=c;strcpy(install.code,"B22");
    auto img=InstallImage::encode(install);assert(img.header[7]=='7' && img.decode(read) && same_config(c,read.cfg));
    c=read.cfg;
    Engine e{};OutputCheck monitor{};
    Sample s[slots]{};int8_t di[2]={};unsigned n=0;
    for(int ms=0;ms<=14000;ms++){
       auto &o=e.evaluate(c,s,di,ms);
       bool on1=(ms>=2000 && ms<4000)||(ms>=7000 && ms<9000)||(ms>=12000 && ms<13000);
       bool on2=ms>=4000 && ms<7000;
       assert(o.duty[0]==100*on1 && o.duty[1]==100*on2);
       assert(o.step[0]==(on2?2:!on1?0:ms<4000?1:ms<9000?3:4));
       assert(monitor.observe(c,o,s,di,ms,-1));
       auto frame=monitor.at(ms);assert(frame.relay_n[0]==!on1 && frame.relay_n[1]==!on2);
       if(ms==6999 || ms==11999) assert(monitor.at(ms+1).empty());
       if(ms>2000 && ms<13000 && ms%125==0){
         auto mut=c;mut.rules[0].gaps[1]=3;
         auto shadow=monitor;assert(!shadow.observe(mut,o,s,di,ms,-1));
         auto clone=e;int8_t missing[2]={-1,0};
         auto stop=clone.evaluate(c,s,missing,ms+1);
         assert(stop.state[0]==Decision::interlock && !stop.duty[0] && !stop.duty[1]);
         auto ret=clone.evaluate(c,s,di,ms+2);
         assert(!ret.duty[0] && !ret.duty[1]);n++;
       }
    }
    r.gaps[1]=0;assert(validate(c)!=Error::ok);
    r.gaps[1]=4;r.visits=0x30121;assert(validate(c)!=Error::ok);
    assert(n==87);
}
static void reassign_tests() {
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,2};
    c.commands[1]={2,100,3};
    c.commands[2]={1,100,1};
    auto &r=c.rules[0];r.trigger=Trigger::interval;r.interval_s=2;r.mask=5;r.sequence=1023;
    r.visits=0x13;r.pause_s=1;assert(validate(c)==Error::ok);
    c.commands[2].target=2;
    normalize_reassigned(c,2);assert(r.visits==0 && r.sequence==2 && r.pause_s==1 && validate(c)==Error::ok);
    c.commands[2].target=1; normalize_reassigned(c,2);
    assert(r.visits==0x13 && r.sequence==Order::explicit_steps && r.pause_s==1 && validate(c)==Error::ok);
    r.pause_s=0;assert(validate(c)==Error::conflict);
    r.visits=0;r.sequence=0;normalize_reassigned(c,2);
    assert(!r.visits && !r.sequence && validate(c)==Error::conflict);
}

static void transition_tests() {
    reassign_tests();
    repeated_tests();
    auto c=defaults();
    for(int i=0;i<channels;i++){
        c.bindings[i]={Load::pump,i<4?Contact::no:Contact::pwm,Guard::d1_open};
        c.commands[i]={uint8_t(i+1),uint8_t(i>=4?50+i:100),uint16_t(i+1)};
    }
    c.commands[0].seconds=7;c.commands[0].on_s=1;c.commands[0].off_s=2;
    auto &p=c.rules[0];
    p.trigger=Trigger::interval;p.mask=63;p.interval_s=1;p.enabled=1;p.cooldown_s=60;
    p.gaps[0]=4;p.gaps[1]=2;p.gaps[2]=0;p.gaps[3]=3;
    unsigned waits[]={0,0,3,1,0,2};
    unsigned long n=0,probes=0;
    for(int rank=1;rank<=720;++rank){
        p.sequence=rank; assert(validate(c)==Error::ok);
        Order list(p);
        Sample samples[slots]{};int8_t di[]={int8_t(0),int8_t(0)};
        Engine e{};OutputCheck monitor{};
        e.evaluate(c,samples,di,0);
        int starts[6],end=1000;
        for(int k=0;k<6;k++){end+=1000*waits[k];starts[list.id[k]]=end;end+=c.commands[list.id[k]].seconds*1000;}
        for(int t=1000;t<=end;t+=125){
            const auto &v=e.evaluate(c,samples,di,t);
            assert(monitor.observe(c,v,samples,di,t,-1));
            auto image=monitor.at(t);
            for(int j=0;j<6;j++) {
                int at=t-starts[j];bool in=at>=0 && at<c.commands[j].seconds*1000;
                bool on=in && (j || (at%3000)<1000);
                assert(v.duty[j]==(on?c.commands[j].duty:0));
                assert((j<4?image.relay_n[j]==0:image.pwm[j-4]!=0)==on);
                if(t+125==starts[j]){
                    auto bad=monitor;auto future=v;future.duty[j]=c.commands[j].duty;
                    assert(!bad.observe(c,future,samples,di,t,-1) && bad.at(t).empty());
                    auto stale=monitor.at(t+125);
                    assert(j<4?stale.relay_n[j]:!stale.pwm[j-4]);
                    ++probes;
                }
            }
            if(t<end && t%1000==0){
                auto broken=e;int8_t missing[]={int8_t(-1),int8_t(0)};
                auto loss=broken.evaluate(c,samples,missing,t+1);
                assert(loss.state[0]==Decision::interlock);
                auto retry=broken.evaluate(c,samples,di,t+2);
                for(auto duty:retry.duty) assert(!duty);
            }
            n++;
        }
    }
    assert(n==190800 && probes==3600);
    puts("PASS: 190800 timeline checks and 3600 early transitions blocked");
}

static void sequence_tests() {
    transition_tests();
    Config c=defaults();
    for(int k=0;k<channels;k++) {
        c.bindings[k]={Load::pump,k<4?Contact::no:Contact::pwm,k?Guard::none:Guard::d1_open};
        c.commands[k+1]={uint8_t(k+1),uint8_t(k<4?100:40),uint16_t(k+1)};
    }
    auto &p=c.rules[0];
    p.trigger=Trigger::interval;p.interval_s=1;p.mask=126;p.enabled=1;
    Config read{};uint32_t generation;
    p.pause_s=3600;
    for(int rank=1;rank<=720;rank++) {
        p.sequence=rank;
        Order list(p);
        assert(list.rank()==rank && list.count==6);
        unsigned bits=0;
        for(int i=0;i<6;i++) bits|=1u<<list.id[i];
        assert(bits==126 && Schedule(c,p).total==18021);
        auto bytes=pack(c,3);
        assert(bytes.bytes[4]==8 && unpack(bytes,read,generation));
        assert(read.rules[0].sequence==rank && read.rules[0].pause_s==3600);
    }
    p.sequence=721;assert(validate(c)==Error::plan && !unpack(pack(c,4),read,generation));
    p.sequence=2;p.pause_s=3601;assert(validate(c)==Error::plan);
    p.sequence=0;p.pause_s=1;assert(validate(c)==Error::plan);
    p.mask=2;p.sequence=1;assert(validate(c)==Error::plan);
    p.mask=34;p.sequence=2;p.pause_s=2;
    auto &b=c.rules[1];b=p;b.mask=2;b.sequence=0;b.pause_s=0;b.interval_s=7;
    c.rules[2]=p;c.rules[2].trigger=Trigger::daily;c.rules[2].interval_s=0;
    c.rules[2].minute=1439;c.rules[2].once_day=21242;c.rules[2].enabled=0;
    assert(unpack(pack(c,5),read,generation) && read.rules[2].minute==1439 &&
           read.rules[2].once_day==21242 && read.rules[2].sequence==2);
    Installation source{};source.cfg=c;
    Installation restored{};
    auto image=InstallImage::encode(source);
    assert(image.decode(restored));
    auto inactive=restored.paused();
    assert(inactive.rules[0].sequence==2 && inactive.rules[0].pause_s==2 && !inactive.rules[0].enabled);
    assert(inactive.rules[2].once_day==21242);
    auto damaged=image.data;
    damaged.bytes[16+slots*8+channels*4+actions*4+5]|=0x80;
    uint32_t crc=checksum(damaged.bytes,config_size-4);
    for(int j=0;j<4;j++) damaged.bytes[config_size-4+j]=uint8_t(crc>>(8*j));
    assert(!unpack(damaged,read,generation));
    Engine e;Sample s[slots]{};int8_t di[2]={0,0};
    OutputCheck shadow;
    auto tick=[&](int64_t now)->const Result& {
        auto &out=e.evaluate(c,s,di,now);
        assert(shadow.observe(c,out,s,di,now,-1,false));
        return out;
    };
    tick(0);
    assert(tick(1000).duty[4]==40 && !e.result().duty[0]);
    assert(shadow.at(1000).pwm[0]==40 && shadow.at(1000).relay_n[0]);
    assert(tick(6000).state[0]==Decision::running && shadow.at(6000).empty());
    assert(tick(7000).state[1]==Decision::occupied);
    tick(7999);assert(shadow.at(8000).empty());
    auto wrong_phase=e.result();wrong_phase.resting=1;
    auto wait_guard=shadow;assert(!wait_guard.observe(c,wrong_phase,s,di,7999,-1));
    auto forged=e.result();forged.duty[0]=100;
    auto bad=shadow;assert(!bad.observe(c,forged,s,di,7999,-1));
    assert(tick(8000).duty[0]==100 && !e.result().duty[4] && !shadow.at(8000).relay_n[0]);
    assert(tick(9000).state[0]==Decision::complete && shadow.at(9000).empty());
    tick(10000);di[0]=1;
    assert(tick(15200).state[0]==Decision::interlock && shadow.at(15200).empty());
    di[0]=0;assert(!tick(17000).duty[0]);
    p.pause_s=0;e.reset();shadow.clear();tick(0);tick(1000);
    assert(tick(5999).duty[4]==40 && shadow.at(6000).empty());
    assert(tick(6000).duty[0]==100 && !e.result().duty[4]);
    e.quiesce(c,6001,true);assert(tick(7000).stopped && shadow.at(7000).empty());
    puts("PASS: 720 orders, V8, step gaps, stale shadow, occupancy, boundary and interlock");
}
static void split_tests() {
    for(int base=0;base<4;++base) {
        ContactTest t;
        int64_t time=0;
        auto sample=[&](int bits,int ticks=1) {
            for(int i=0;i<ticks;i++,time+=10)
                t.observe(time,bits<0?-1:bits&1,bits<0?-1:bits>>1);
        };
        t.start(0);
        sample(base,50);assert(t.step==0);
        sample(base);assert(t.step==1 && t.base==base);
        sample(-1,7);sample(base^1,49);sample(base,52);assert(t.step==1);
        sample(base^1,51);assert(t.step==2);
        sample(base,51);assert(t.step==3);
        sample(base^2,51);assert(t.step==4 && !t.passes);
        sample(base,51);assert(t.step==5 && t.passes==1 && t.completed_start==0);
        sample(base,100);assert(t.passes==1);
        t.start(time);sample(base,51);sample(base^2);assert(t.error==ContactTest::wrong);
        assert(!t.can_restart(base&1,(base>>1)^1) && !t.can_restart(-1,-1));
        assert(t.can_restart(base&1,base>>1));
        t.start(time);sample(base,51);sample(base^3);assert(t.error==ContactTest::coupled);
        t.start(time);sample(base,51);sample(base^1,51);sample(base^3);assert(t.error==ContactTest::coupled);
        t.start(time);sample(base,51);time+=251;sample(base);assert(t.error==ContactTest::gap);
        t.start(time);sample(base,51);sample(-1,110);assert(t.error==ContactTest::unstable);
        t.start(time);sample(base,18001);assert(t.error==ContactTest::timeout);
        t.start(time);t.close();sample(base,120);assert(!t.active() && t.passes==1);
    }
    puts("PASS: separate contact travel and return, all polarities, wrong and parallel switch, noise and timeouts");
}
static void tank_tests() {
    time_estimates();
    adjacent_windows();
    window_tests();
    resume_timing_tests();
    hourly_tests();
    sequence_tests();
    split_tests();
    Tank t;
    t.observe(1,0);assert(t.state(5)==TankState::unused);
    t.configure(LowLevel::open);t.observe(-1,10);assert(t.state(20)==TankState::unstable);
    t.observe(1,20);assert(t.state(25)==TankState::alarm && !t.confirm(t.revision,9999));
    t.observe(0,30);assert(t.state(2029)==TankState::settling && !t.confirm(t.revision,2029));
    auto rev=t.revision;assert(t.state(2030)==TankState::verify);
    t.observe(-1,2031);t.observe(0,2032);
    assert(!t.confirm(rev,5000) && t.confirm(t.revision,5000) && !t.pending());
    assert(!t.confirm(t.revision,5001));
    t.observe(1,6000);t.observe(0,6010);assert(t.pending());
    puts("PASS: dry-contact tank recovery, exact two-second boundary, stale confirmation and relapse");
    auto c=defaults();
    c.sensors[0]={Protocol::ph,9,7,0,1,10};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::pump,Contact::no,Guard::d2_closed};
    c.bindings[4]={Load::motor,Contact::pwm,Guard::none};
    c.commands[0]={1,100,5};c.commands[1]={2,100,5};c.commands[2]={5,50,5};
    for(int i=0;i<2;i++) {
        auto &r=c.rules[i];r.enabled=1;r.mask=i?2:5;r.count=1;r.trigger=Trigger::all;
        r.when[0]={9,Protocol::ph,0,0,8,7};
    }
    {
        Config x=c;
        x.rules[1]={};
        Plan &cycle=x.rules[0];cycle={};
        cycle.enabled=1;cycle.trigger=Trigger::interval;cycle.mask=5;
        assert(validate(x)==Error::plan);
        cycle.interval_s=604801;assert(validate(x)==Error::plan);
        cycle.interval_s=10;cycle.cooldown_s=2;
        assert(validate(x)==Error::ok);
        cycle.count=1;assert(validate(x)==Error::plan);cycle.count=0;
        x.commands[0].seconds=2;
        Engine e;
        Sample samples[slots]{};int8_t levels[2]={0,0};
        auto go=[&](int64_t t)->const Result&{return e.evaluate(x,samples,levels,t,-1);};
        e.on_boot(x,0);
        assert(go(0).boot_wait[0]==2);
        assert(go(2000).interval_left[0]==10);
        assert(go(11999).interval_left[0]==1);
        assert(go(12000).duty[0] && e.result().duty[4]==50);
        assert(!go(14000).duty[0] && e.result().duty[4]==50);
        assert(go(17000).state[0]==Decision::complete);
        assert(go(18000).state[0]==Decision::cooldown && e.result().interval_left[0]==9);
        assert(go(26999).interval_left[0]==1);
        assert(go(27000).duty[0]);
        levels[0]=1;
        assert(go(27010).state[0]==Decision::interlock);
        levels[0]=0;
        assert(go(28000).interval_left[0]==10);
        assert(!go(37999).duty[0]);
        assert(go(38251).interval_left[0]==10); // missed, never catch up
        assert(go(48251).duty[0]);
        e.quiesce(x,48252,true);assert(go(59000).stopped);
        e.quiesce(x,59001,false);assert(go(59002).interval_left[0]==10);
        assert(!go(69001).duty[0]);
        assert(go(69002).duty[0]);
        e.reset();cycle.cooldown_s=20;
        go(0);assert(go(10000).duty[0]);
        go(15000);assert(go(25000).interval_left[0]==10);
        assert(go(35000).duty[0]);
        e.reset();cycle.cooldown_s=0;x.rules[1]=cycle;
        go(0);assert(go(10000).duty[0] && e.result().state[1]==Decision::occupied);
        assert(go(10001).interval_left[1]==10);
        assert(!go(15000).duty[0]);
        assert(go(20000).state[1]==Decision::running);
        puts("PASS: interval arming, longest action, cooldown floor, missed tick, DI restart, resume, conflict");
    }
    auto old=pack(c,6);assert(old.bytes[4]==2);
    c.tank[0]=LowLevel::closed;assert(validate(c)==Error::tank);
    c.tank[0]=LowLevel::open;c.tank[1]=LowLevel::closed;
    Record banks[2]={old,pack(c,7)};
    assert(banks[1].bytes[4]==3);
    static App host;
    host.start(banks,false,false,0);
    assert(host.screen().config.tank[1]==LowLevel::closed);
    {
        static App rig;
        rig.start(banks,false,false,0);
        assert(!rig.input_test(true));
        rig.halt(true);rig.level(0,1);rig.level(1,0);
        assert(rig.input_test(true) && !rig.input_test(true));
        for(int i=0;i<=500;i+=10) rig.decide(i,-1);
        rig.level(1,1);rig.decide(510,-1);
        assert(rig.screen().inputs.error==ContactTest::wrong && !rig.input_test(true));
        rig.level(1,0);assert(rig.input_test(true));
        rig.halt(false);rig.decide(520,-1);
        assert(rig.screen().inputs.error==ContactTest::inhibited);
        assert(rig.input_test(false) && !rig.input_test(true));
    }
    auto invalid=c;invalid.tank[1]=LowLevel::unused;
    assert(!host.queue(invalid));
    {
        auto denied=[&](const Config &replacement) {
            assert(validate(replacement)==Error::ok);
            assert(!host.queue(replacement) && host.screen().save==SaveState::locked);
        };
        auto changed=c;changed.commands[2].duty=60;denied(changed);
        changed.rules[0].enabled=0;denied(changed);
        changed=c;changed.commands[0].seconds++;denied(changed);
        changed=c;changed.commands[0].target=2;denied(changed);
        changed=c;changed.bindings[0].load=Load::lamp;denied(changed);
        changed=c;changed.bindings[0].guard=Guard::none;denied(changed);
        changed=c;changed.bindings[0].contact=Contact::nc;denied(changed);
        changed=c;changed.rules[0].enabled=0;assert(!protected_edit(c,changed));
        auto locked=changed;locked.bindings[0].contact=Contact::nc;
        auto enabling=locked;enabling.rules[0].enabled=1;
        assert(protected_edit(locked,enabling) && !protected_edit(enabling,locked));
        assert(!protected_edit(changed,locked));
        auto updated=changed;updated.commands[2].duty=60;assert(!protected_edit(changed,updated));
        changed=c;changed.bindings[3]=c.bindings[0];assert(!protected_edit(c,changed));
        changed.commands[7]=changed.commands[0];changed.rules[5]=changed.rules[0];
        changed.rules[5].mask=128;changed.rules[5].enabled=0;
        auto refs=references(changed,0);assert(refs.commands==129 && refs.enabled==1 && refs.disabled==32);
        refs=references(changed,-1,7);assert(refs.commands==128 && !refs.enabled && refs.disabled==32);
        assert(!references(changed,3).commands);
        puts("PASS: terminal links, mixed plans, committed disarm before reassignment and unrelated edits");
    }
    host.level(0,0);host.level(1,1);
    auto feed=[&](int64_t ms,float ph) {
        Sample sample{};sample.ms=ms;sample.status=Status::valid;sample.values[0]=ph;
        assert(host.accept(0,sample,nullptr,nullptr));host.decide(ms,-1);
    };
    auto &d=host.screen();
    feed(0,7);feed(1000,8);feed(2000,7);
    assert(d.decision.verify==3 && d.decision.state[1]==Decision::interlock && d.log.at(0).verify==2);
    assert(host.confirm_tank(0,d.tanks[0].revision));host.decide(2001,-1);
    assert(d.decision.state[0]==Decision::ready && d.decision.state[1]==Decision::interlock);
    feed(3000,8);assert(!host.shadow(3000).relay_n[0] && host.shadow(3000).pwm[0]==50);
    host.level(0,1);host.decide(3010,-1);
    assert(host.shadow(3010).empty() && d.log.at(0).cause(0)==1 && !d.log.at(0).verify);
    host.level(0,0);host.decide(3020,-1);assert(d.log.at(0).verify==1);
    feed(4000,8);feed(5000,8);host.decide(5020,-1);
    assert(host.confirm_tank(0,d.tanks[0].revision));
    host.decide(5021,-1);assert(d.decision.state[0]==Decision::waiting && host.shadow(5021).empty());
    host.start(banks,false,false,0);host.level(0,0);host.level(1,1);
    feed(0,7);assert(d.decision.verify==3 && d.decision.state[0]==Decision::interlock);
    puts("PASS: legacy and tank records, conflicting polarity, one tank isolated, group cut, no replay, cold boot");
}
static void sustain_tests() {
    auto c=defaults();
    c.sensors[0]={Protocol::ph,9,7,0,2,10};
    c.sensors[1]={Protocol::ec,10,1,0,2,10};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.commands[0]={1,100,1};
    auto &r=c.rules[0];r.enabled=1;r.mask=1;r.count=1;r.trigger=Trigger::all;
    r.when[0]={9,Protocol::ph,0,0,8,7};r.sustain_s=3;
    r.when[1]={10,Protocol::ec,0,1,2,3};
    Engine e;Sample s[slots]{};int8_t di[2]={0,0};
    auto feed=[&](int64_t ms,float ph,float ec=3,int64_t delay=0) -> const Result & {
        s[0].status=s[1].status=Status::valid;
        s[0].values[0]=ph;s[0].ms=ms;
        s[1].values[0]=ec;s[1].ms=ms-delay;
        return e.evaluate(c,s,di,ms);
    };
    feed(0,7);feed(1000,8);
    s[0].skipped=1;
    assert(feed(4000,8).state[0]==Decision::collecting && !e.evaluate(c,s,di,4000).duty[0]);
    s[0].skipped=0;
    assert(feed(6000,8).state[0]==Decision::waiting && !feed(7000,8).duty[0]);
    feed(8000,7);feed(9000,8);
    assert(feed(11000,8).qualifying[0]==1 && feed(12000,8).duty[0]==100);
    // The independent shadow must also refuse a stale grant when the
    // acquisition marks a missed cycle, even with a plausible high value.
    OutputCheck outputs;
    s[0].skipped=1;
    assert(!outputs.observe(c,e.result(),s,di,12000,-1) && outputs.at(12000).empty());
    assert(feed(12001,8).state[0]==Decision::collecting && !e.result().duty[0]);
    s[0].skipped=0;
    e.reset();
    feed(0,7);assert(feed(1000,8).qualifying[0]==3);
    assert(e.evaluate(c,s,di,4000).qualifying[0]==3);
    assert(feed(4000,7.9f).qualifying[0]==0);
    assert(feed(5000,8).qualifying[0]==3);
    assert(feed(7999,8).qualifying[0]==1);
    assert(feed(8000,8).duty[0]==100);
    assert(!feed(9000,8).duty[0] && !feed(12000,8).duty[0]);
    feed(13000,7);feed(14000,8);
    assert(feed(18001,8).qualifying[0]==3);
    s[0].status=Status::timeout;assert(!e.evaluate(c,s,di,19000).qualifying[0]);
    assert(!feed(21001,8).duty[0]);
    feed(22000,7);feed(23000,8);
    di[0]=1;assert(feed(24000,8).state[0]==Decision::interlock);
    di[0]=0;assert(!feed(26000,8).duty[0]);
    feed(27000,7);feed(28000,8);e.quiesce(c,29000,false);assert(!feed(31000,8).duty[0]);
    e.reset();r.count=2;
    r.sustain_s=0;
    feed(0,7);feed(1000,8);
    // pH leaves the trip band just as EC enters its own. Neither sample may stand in for the other.
    assert(!feed(2000,7.9f,2).duty[0]);
    assert(!feed(3000,8,2.1f).duty[0]);
    assert(feed(4000,8,2).duty[0]==100);
    assert(!feed(5000,8,2).duty[0] && !feed(6000,7.9f,2.1f).duty[0]);
    assert(!feed(7000,8,2).duty[0]);
    feed(8000,7,3);assert(feed(9000,8,2).duty[0]==100);
    puts("PASS: AND uses simultaneous latest samples, hysteresis still governs rearming");
    e.reset();r.sustain_s=3;
    feed(0,7);feed(1000,8);feed(2000,8,2);
    assert(feed(4500,8,2).qualifying[0]==1);
    assert(feed(5000,8,2,500).qualifying[0]==1);
    assert(feed(5001,8,2).duty[0]==100);
    e.reset();r.trigger=Trigger::any;
    feed(0,7);feed(1000,8);
    assert(feed(3000,7,2).qualifying[0]==3);
    assert(feed(4000,7,2).qualifying[0]==2);
    auto accepted=feed(6000,7,2);
    assert(accepted.duty[0]==100 && accepted.qualified[0]==2);
    DecisionLog logs{};
    logs.record(c,{},accepted,di,6000,false,Pause::active,0,s);
    auto proof=logs.at(0).proof;
    assert(proof.count==2 && proof.met==2 && proof.row[1].value==2 && proof.sustain==3);
    r.when[1].trip=1.5f;s[1].values[0]=1.2f;
    assert(logs.at(0).proof.row[1].trip==2 && logs.at(0).proof.row[1].value==2);
    assert(!TriggerProof::capture(c,r,s,5999,2).count);
    assert(!TriggerProof::capture(c,r,s,6000,1).count);
    assert(!TriggerProof::capture(c,r,s,10001,2).count);
    r.when[1].trip=2;
    puts("PASS: triggered readings and qualified condition frozen before edits, invalid evidence rejected");
    puts("PASS: continuous per-sensor evidence, no repeated sample, overlap, alternating OR, interruption and exact threshold");
    Config restored{};uint32_t gen=0;
    for(int i=0;i<plans;i++) {c.rules[i]=r;c.rules[i].sustain_s=uint16_t(3600-i);}
    auto v4=pack(c,3);
    assert(v4.bytes[4]==4 && unpack(v4,restored,gen));
    for(int i=0;i<plans;i++) assert(restored.rules[i].sustain_s==3600-i);
    c.tank[0]=LowLevel::open;assert(unpack(pack(c,4),restored,gen));
    assert(restored.tank[0]==LowLevel::open && restored.rules[5].sustain_s==3595);
    r.sustain_s=3601;assert(validate(c)==Error::plan && !unpack(pack(c,4),restored,gen));
    r.sustain_s=3;r.trigger=Trigger::daily;r.count=0;assert(validate(c)==Error::plan);
    puts("PASS: V4 durations coexist with two tank fields, reject invalid duration or scheduled hold");
}
static void appointment_outcome_tests() {
    constexpr int64_t due=30000000;
    for(int once=0;once<2;once++) for(int conflict=0;conflict<2;conflict++)
    for(int prior=-1;prior<=1;prior++) for(int boundary=-1;boundary<=1;boundary++)
    for(int after=-1;after<=1;after++) for(int permit=0;permit<2;permit++) {
        auto c=defaults();
        c.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
        c.commands[0]={1,100,10};
        auto &r=c.rules[0];
        r.trigger=Trigger::daily;r.minute=due%1440;r.enabled=r.mask=1;
        if(once) r.once_day=due/1440;
        if(conflict) c.rules[1]=r;
        int8_t di[2]={int8_t(prior),-1};
        Sample samples[slots]{};
        Engine engine;engine.reset();
        DecisionLog log{};
        Result before{};
        auto visit=[&](int t,int level,int64_t minute){
            di[0]=int8_t(level);
            auto &current=engine.evaluate(c,samples,di,t,minute,0,permit?CalendarStep::allow:CalendarStep::closed);
            log.record(c,before,current,di,t,false,Pause::active,(minute*60000)+t);
            before=current;
            return current;
        };
        visit(0,prior,due-1);
        auto decision=visit(10,boundary,due);
        bool started=prior==1 && boundary==1 && permit;
        unsigned missed=((1u<<(1+conflict))-1u)-(started?1u:0u);
        assert(decision.missed_now==missed && decision.missed==missed);
        assert(decision.duty[0]==(started?100:0));
        auto middle=visit(20,after,due);
        assert(middle.missed==missed && !middle.missed_now);
        for(int t=30;t<=100;t+=10) {
            auto current=visit(t,1,due);
            assert(current.missed==missed && !current.missed_now);
            assert(current.duty[0]==(started && after==1?100:0));
            for(int i=0;i<=conflict;i++) assert((current.state[i]==Decision::skipped)==bool(missed&(1u<<i)));
        }
        unsigned recorded=0;
        for(int j=0;j<log.used;j++) {
            auto entry=log.at(j);assert(entry.mapping_valid());
            if(entry.result!=Decision::skipped) continue;
            unsigned bit=1u<<(entry.plan-1);
            assert(entry.ms==10 && !(recorded&bit));recorded|=bit;
        }
        assert(recorded==missed);
        auto later=visit(60010,1,due+1);
        assert(!later.missed && !later.missed_now && !later.duty[0]);
        visit(86340010,1,due+1439);
        auto next=visit(86400010,1,due+1440);
        assert(next.duty[0]==(!once && permit?100:0));
    }
    puts("PASS: 216 scheduled interlock, conflict, calendar and restart-of-day cases; exactly one skip per miss");
}
static void appointment_recovery_tests() {
    constexpr int64_t due=30000000;
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
    c.commands[0]={1,100,10};
    auto &r=c.rules[0];r.trigger=Trigger::daily;r.minute=due%1440;
    r.enabled=r.mask=1;
    for(int mode=0;mode<8;mode++) {
        Engine engine;
        Sample s[slots]{};
        Result before{};DecisionLog log{};
        int8_t di[]={int8_t(mode==5?0:1),int8_t(1)};
        bool boot=mode==2 || mode==4;
        r.cooldown_s=boot?10:0;
        engine.on_boot(c,0);
        auto visit=[&](int ms,int64_t minute){
            auto &v=engine.evaluate(c,s,di,ms,minute);
            log.record(c,before,v,di,ms);
            before=v;
            assert(!v.duty[0]);
            return v;
        };
        if(mode!=3) visit(0,due-1);
        di[0]=boot?1:0;
        auto edge=visit(10,due);
        assert(edge.missed_now==(mode==3?0:1));
        if(mode==0) {
            engine.quiesce(c,11,true);before=engine.result();
            engine.quiesce(c,12,false);before=engine.result();
        }
        if(mode==1) visit(20,-1);
        if(mode==5) {
            // Log the unchanged contact again at the due time, alongside the skip.
            assert(log.at(1).ms==10 && log.at(1).result==Decision::interlock && log.at(1).cause(0)==1);
        }
        if(mode==6) visit(20,due-1);
        di[0]=1;
        if(mode==4) {
            auto prior=visit(10000,due-1);
            assert(!prior.missed && prior.state[0]!=Decision::skipped);
        }
        if(mode==7) {
            auto next=c;next.rules[0].minute++;
            engine.quiesce(c,25,false,&next);
            c=next;before=engine.result();
        }
        auto final=visit(10001,due);
        assert((final.state[0]==Decision::skipped)==(mode!=3 && mode!=7));
        unsigned skips=0;
        for(int j=0;j<log.used;j++) if(log.at(j).result==Decision::skipped) {
            assert(log.at(j).ms==10);++skips;
        }
        assert(skips==(mode==3?0u:1u));
        r.minute=due%1440;
    }
    Rehearsal lab;
    r.cooldown_s=60;
    for(int stride=1;stride<=60;stride+=59) {
        lab.begin(c,0);lab.di[0]=1;lab.step(0);lab.step(60000);
        for(int i=0;i<60;i+=stride) lab.step(stride*1000);
        assert(lab.engine.cooldown(0,lab.time)==10 && lab.appointment==Rehearsal::Appointment::completed);
    }
    c.bindings[1]=c.bindings[0];
    c.commands[1]=c.commands[0];c.commands[1].target=2;
    for(int i=0;i<2;i++){c.commands[i].seconds=43200;c.commands[i].on_s=2;c.commands[i].off_s=1;}
    r.mask=3;r.sequence=1;r.pause_s=1;
    assert(validate(c)==Error::ok);
    lab.begin(c,0);lab.di[0]=1;lab.step(0);lab.step(60000);
    lab.step(86400000);
    auto &v=lab.engine.result();
    assert(v.state[0]==Decision::running && v.started_ms[0]==60000 && v.missed_now==1);
    lab.step(1000);
    assert(lab.appointment==Rehearsal::Appointment::skipped && !v.duty[0] && !v.duty[1]);
    puts("PASS: clock loss/rewind, pause, boot inhibit, edit, repeated grant, contact evidence, exact end and overnight overlap");
}
static void calendar_tests() {
    constexpr int64_t due=30000000;
    auto c=defaults();
    for(int i=0;i<3;i++) {
        c.bindings[i]={Load::pump,Contact::no,Guard::none};
        c.commands[i]={uint8_t(i+1),100,1};
        auto &r=c.rules[i];
        r.trigger=Trigger::daily;r.enabled=1;r.mask=1<<i;
        r.minute=(due+(i==2))%1440;
    }
    Record banks[2]={pack(c,1),{}};
    static App a;
    auto cold=[&](uint64_t x,uint64_t y,bool io=true){
        a.start(banks,false,false,0);
        a.restore_calendar(x,y,io);
        a.decide(0,due-1);
    };
    auto encoded=CalendarGuard::encode(due);
    // Committing a sampling edit must not create a late daily start.
    // Compare a normal tick before the boundary with the boundary falling
    // immediately after apply(), or inside the flash transaction.
    for(int change=0;change<3;++change) for(int phase=0;phase<3;++phase) {
        auto original=c;
        original.sensors[0]={Protocol::ph,9,7,0,3,10};
        Record baseline[2]={pack(original,1),{}};
        Record images[3]={baseline[0],{},{}};
        a.start(baseline,false,false,0);
        a.restore_calendar(0,0,true);
        a.decide(0,due-1);assert(a.calendar_request()==due);
        a.confirm_calendar(due,true);
        auto edit=original;
        if(change==0) ++edit.sensors[0].period_s;
        if(change==1) ++edit.sensors[0].persist_s;
        if(change==2) strcpy(edit.rules[0].name,"One");
        assert(a.queue(edit) && a.pending());
        if(phase==2) a.decide(10,due);
        a.persist([](int k,const Record &im,void *ctx) {static_cast<Record *>(ctx)[k]=im;return true;},
                  [](int k,Record &im,void *ctx) {im=static_cast<Record *>(ctx)[k];return true;},images,15);
        assert(a.screen().save==SaveState::ok);
        if(phase==0) a.decide(20,due-1);
        a.decide(30,due);
        auto &v=a.screen().decision;
        fprintf(stderr,"edit %d phase %d active %d missed %u\n",change,phase,!!v.duty[0],unsigned(v.missed));
        assert(bool(v.duty[0])==(change!=0 || phase==0));
        assert(bool(v.duty[1])==bool(v.duty[0]));
        assert(bool(v.missed&1)!=bool(v.duty[0]));
        a.decide(40,due);
        assert(bool(a.screen().decision.duty[0])==(change!=0 || phase==0));
    }
    cold(0,0);
    assert(a.calendar_request()==due);
    a.confirm_calendar(due,true);
    a.decide(10,due-1);
    assert(a.calendar_request()==-1);
    a.decide(20,due);
    assert(a.screen().decision.duty[0] && a.screen().decision.duty[1]);
    assert(a.calendar_request()==due+1);
    a.confirm_calendar(due+1,true);
    for(int i=30;i<1100;i+=10) a.decide(i,due);
    a.decide(1100,due+1);
    assert(a.screen().decision.duty[2] && !a.screen().decision.duty[0]);
    for(int k=0;k<4;++k) {
        cold(k&1?encoded:0,k&2?encoded:CalendarGuard::encode(due+(k==0?1:-1)));
        assert(a.calendar_request()<0);
        a.decide(10,due);
        assert(!a.screen().decision.duty[0] && a.screen().decision.state[0]==Decision::skipped);
        a.decide(20,due);
        assert(a.screen().decision.state[0]==Decision::skipped);
    }
    for(int b=0;b<64;b++) {
        cold(encoded^(1ULL<<b),encoded);
        assert(a.calendar_request()<0 && a.screen().decision.state[0]==Decision::calendar);
    }
    cold(0,0,false);
    assert(a.calendar_request()<0 && a.screen().decision.state[0]==Decision::calendar);
    cold(0,0);
    a.confirm_calendar(due,false);a.decide(10,due);
    assert(!a.screen().decision.duty[0] && a.screen().decision.state[0]==Decision::calendar);
    cold(0,0);a.decide(10,due);a.confirm_calendar(due,true);a.decide(20,due);
    assert(!a.screen().decision.duty[0] && a.screen().decision.state[0]==Decision::skipped);
    cold(0,0);a.confirm_calendar(due,true);a.decide(10,-1);a.decide(20,due-1);a.decide(30,due);
    assert(!a.screen().decision.duty[0]);
    cold(0,0);a.confirm_calendar(due,true);a.decide(10,due-2);a.decide(20,due-1);a.decide(30,due);
    assert(!a.screen().decision.duty[0]);
    cold(0,0);a.confirm_calendar(due,true);a.halt(true);a.decide(10,due-1);
    a.halt(false);a.decide(20,due-1);a.decide(30,due);
    assert(!a.screen().decision.duty[0]);
    // The stop and its confirmation can both fall between two scheduler calls.
    // A pre-stop appointment grant or delayed write ack must not survive either.
    int stale_grants=0;
    for(int ack=0;ack<3;ack++) {
        cold(0,0);
        if(!ack) a.confirm_calendar(due,true);
        a.halt(true);
        assert(a.screen().paused_calendar_through==due);
        if(ack==1) a.confirm_calendar(due,true);
        a.halt(false);a.decide(20,due-1);
        if(ack==2) a.confirm_calendar(due,true);
        a.decide(30,due);
        stale_grants+=a.screen().decision.duty[0]!=0;
        assert(a.calendar_request()==due+1);
        a.confirm_calendar(due+1,true);
        a.decide(40,due+1);
        assert(a.screen().decision.duty[2]);
    }
    fprintf(stderr,"calendar starts on a pre-stop grant or late ack: %d / 3\n",stale_grants);
    assert(!stale_grants);
    int after_rewind=0;
    const int jumps[]={1,2,1440};
    for(int span: jumps) for(int ack=0;ack<3;++ack) {
        cold(0,0);
        if(!ack) a.confirm_calendar(due,true);
        a.decide(10,due-1-span);
        if(ack==1) a.confirm_calendar(due,true);
        a.decide(20,due-1);
        if(ack==2) a.confirm_calendar(due,true);
        a.decide(30,due);
        after_rewind+=a.screen().decision.duty[0]!=0;
        assert(a.calendar_request()==due+1);
        a.confirm_calendar(due+1,true);
        a.decide(40,due+1);
        assert(a.screen().decision.duty[2]);
    }
    fprintf(stderr,"calendar starts across rewind: %d / 9\n",after_rewind);
    int starts[2]={};
    for(int crossed=0;crossed<2;crossed++) for(int ack=0;ack<3;ack++) {
        Clock clock;
        a.start(banks,false,false,0);
        a.restore_calendar(0,0,true);
        constexpr auto boundary=(due-1)*60000;
        auto tick=[&](int t) {
            Network n{};
            auto utc=clock.update(n,t);
            a.decide(t,clock.schedule_minute(utc),unsigned(utc%60000));
        };
        assert(clock.adjust(0,boundary,false));tick(0);tick(10);
        assert(a.calendar_request()==due);
        if(!ack) a.confirm_calendar(due,true);
        // Identical correction. Only the phase relative to the minute differs.
        const int at=crossed?20:50;
        assert(clock.adjust(at,boundary+at-30,false) && !clock.discontinuity);
        tick(at);
        if(ack==1) a.confirm_calendar(due,true);
        tick(at+10);
        if(ack==2) a.confirm_calendar(due,true);
        for(int i=at+20;i<=60030;i+=10) tick(i);
        starts[crossed]+=a.screen().decision.duty[0]!=0;
    }
    fprintf(stderr,"30 ms network correction: continuous %d/3, crossed minute %d/3\n",starts[0],starts[1]);
    assert(starts[0]==3 && !starts[1]);
    assert(!after_rewind);
    // A clock excursion can also cross the appointment before falling
    // back to its preparation minute. Test the guard independently of
    // the engine, whose own observed-minute check could hide a bad grant.
    int checks=0;
    const int excursion[]={-1440,-2,-1,0,1,2,1440};
    for(int offset:excursion) for(int ack=0;ack<5;ack++) for(int gap=0;gap<2;gap++) {
        CalendarGuard gate;
        gate.restore(0,0,true);
        assert(gate.observe(c,due-1,true)==CalendarStep::closed && gate.pending()==due);
        bool valid=!offset && !gap;
        for(int j=0;j<5;j++) {
            if(ack==j) gate.confirm(due,true);
            int64_t clock=j==1?(gap?-1:due-1+offset):due-1;
            auto step=gate.observe(c,clock,true);
            if(j==1 && offset==1 && !gap && ack<=1) assert(step==CalendarStep::allow);
            else assert(step==CalendarStep::closed);
        }
        assert(gate.unavailable_through()>=due);
        auto first=gate.observe(c,due,true);
        assert(first==(valid?CalendarStep::allow:CalendarStep::closed));
        assert(gate.observe(c,due,true)==CalendarStep::closed);
        if(gate.pending()==due+1) {
            gate.confirm(due+1,true);
            assert(gate.observe(c,due+1,true)==(offset==1 && !gap && ack<=1
                ?CalendarStep::closed:CalendarStep::allow));
        }
        ++checks;
    }
    fprintf(stderr,"clock excursion matrix %d cases\n",checks);
    auto &r=c.rules[0];r.once_day=due/1440;
    c.rules[1]=c.rules[2]={};
    assert(validate(c)==Error::ok && next_due_minute(r,due-1)==due);
    assert(next_due_minute(r,due)==-1 && !scheduled_day(r,due+1440));
    for(int paused=0;paused<=1;paused++) for(int gap=0;gap<=1;gap++) {
        Config boot=c;boot.rules[0].cooldown_s=1;
        Record bank[2]={pack(boot,2),pack(boot,1)};
        a.start(bank,false,false,0);
        a.restore_calendar(0,0,true);
        if(paused) a.halt(true);
        a.decide(0,due+1);
        if(!paused) assert(a.screen().decision.boot_wait[0]);
        if(paused) {
            assert(a.screen().paused_calendar_through>=due+1);
            a.halt(false);
        }
        if(gap) a.decide(5,-1);
        a.decide(10,due-1);
        assert(a.calendar_request()==-1);
        a.decide(1010,due-1);
        a.decide(1020,due);
        const auto &v=a.screen().decision;
        printf("startup rollback gap=%d state=%u duty=%d\n",gap,unsigned(v.state[0]),int(v.duty[0]));
        fflush(stdout);
        assert(!v.duty[0] && v.state[0]==(paused?Decision::skipped:Decision::clock));
    }
    // The gate must close all previously observed minutes without poisoning
    // the first new appointment. Cover pauses, loss of sync and time jumps.
    const int jumps_at_boot[]={0,1,2,1440};
    for(int shift:jumps_at_boot) for(int pause=0;pause<2;pause++) for(int gap=0;gap<2;gap++) {
        CalendarGuard gate;
        gate.restore(0,0,true);
        assert(gate.observe(c,due+shift,!pause)==CalendarStep::closed);
        if(gap) gate.observe(c,-1,true);
        assert(gate.observe(c,due-1,true)==CalendarStep::closed && gate.pending()<0);
        assert(gate.observe(c,due,true)==CalendarStep::closed);
        int64_t next=due+shift+2;
        auto forward=c;
        forward.rules[0].once_day=next/1440;forward.rules[0].minute=next%1440;
        assert(gate.observe(forward,next-1,true)==CalendarStep::closed && gate.pending()==next);
        gate.confirm(next,true);
        assert(gate.observe(forward,next,true)==CalendarStep::allow);
        assert(gate.observe(forward,next,true)==CalendarStep::closed);
    }
    puts("PASS: 16 startup/paused clock reversals reject the elapsed date and admit the next one once");
    auto v7=pack(c,99);Config copy{};uint32_t gen;
    assert(v7.bytes[4]==7 && unpack(v7,copy,gen) && gen==99 && copy.rules[0].appointment()==due);
    banks[0]=v7;cold(0,0);assert(a.screen().recoverable && a.calendar_request()==-1);
    banks[1]=pack(c,98);cold(0,0);assert(a.calendar_request()==due);
    a.confirm_calendar(due,true);a.decide(10,due);assert(a.screen().decision.duty[0]);
    a.decide(1010,due);assert(!a.screen().decision.duty[0]);
    a.decide(1011,due);assert(a.screen().decision.finished==1 && !a.screen().decision.missed);
    a.halt(true);assert(a.screen().decision.finished==1);
    a.halt(false);a.decide(1012,due);assert(a.screen().decision.finished==1);
    a.decide(1020,due+1);assert(a.screen().decision.state[0]==Decision::expired);
    assert(!a.screen().decision.finished);
    a.decide(1030,due+1439);assert(a.calendar_request()==-1);
    a.decide(1040,due+1440);assert(!a.screen().decision.duty[0]);
    cold(encoded,encoded);a.decide(10,due);assert(a.screen().decision.state[0]==Decision::skipped);
    cold(0,0);a.decide(10,due+2);a.confirm_calendar(due,true);
    assert(a.screen().decision.state[0]==Decision::expired);
    r.weekdays=32;assert(validate(c)==Error::plan);
    r.weekdays=0;r.once_day=1;assert(validate(c)==Error::plan);
    r.once_day=INT32_MAX;assert(validate(c)==Error::plan);
    puts("PASS: one-shot schedule, history, backup, missed minute, next day, invalid mixed recurrence");
    puts("PASS: mirrored calendar claims, simultaneous and adjacent minutes, restart, clock reversal, late and torn writes");
}
static void week_tests() {
    appointment_outcome_tests();
    appointment_recovery_tests();
    calendar_tests();
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,1};
    auto &r=c.rules[0];r.enabled=1;r.mask=1;r.trigger=Trigger::daily;
    Zone east{480};r.minute=east.universal(75);
    r.weekdays=east.utc_days(1,r.minute);
    assert(r.minute==1035 && r.weekdays==64 && east.local_days(64,r.minute)==1);
    Zone west{-210};
    assert(west.utc_days(64,60)==1 && west.local_days(1,60)==64);
    for(int m=-720;m<=840;m+=15) for(unsigned h=0;h<1440;h+=15) {
        Zone z{m};
        for(int mask=0;mask<127;mask++) {
            auto utc=z.universal(h);
            assert(z.local_days(z.utc_days(mask,utc),utc)==mask);
        }
    }
    // UTC Thursday through next Sunday. Only Sundays at 17:15 UTC can fire.
    Sample s[slots]{};int8_t di[2]={0,0};
    for(int day=0;day<=10;++day) {
        Engine engine;
        int t=day*1440+r.minute;
        assert(!engine.evaluate(c,s,di,0,t-1).duty[0]);
        assert(bool(engine.evaluate(c,s,di,1000,t).duty[0])==(day==3 || day==10));
        assert(!engine.evaluate(c,s,di,2000,t+1).duty[0]);
        assert(!engine.evaluate(c,s,di,3000,t).duty[0]);
    }
    Engine skipped;
    int sunday=3*1440+r.minute;
    assert(next_due_minute(r,sunday-1)==sunday && next_due_minute(r,sunday)==sunday+7*1440);
    assert(next_due_minute(r,sunday+2)==sunday+7*1440 && next_due_minute(r,-1)==-1);
    skipped.evaluate(c,s,di,0,sunday-2);
    assert(!skipped.evaluate(c,s,di,60000,sunday).duty[0]);
    Config restored{};uint32_t generation;
    auto packed=pack(c,123);assert(packed.bytes[4]==5 && unpack(packed,restored,generation));
    assert(restored.rules[0].weekdays==64 && generation==123);
    c.tank[1]=LowLevel::closed;
    c.sensors[0]={Protocol::ph,9,7,0,2,10};
    auto &other=c.rules[5];other.trigger=Trigger::any;other.count=1;other.mask=1;
    other.when[0]={9,Protocol::ph,0,0,8,7};other.sustain_s=3600;
    assert(unpack(pack(c,124),restored,generation) && restored.rules[5].sustain_s==3600);
    assert(restored.tank[1]==LowLevel::closed && restored.rules[0].weekdays==64);
    r.weekdays=127;assert(validate(c)==Error::plan && !unpack(pack(c,125),restored,generation));
    r.weekdays=0;other.weekdays=1;assert(validate(c)==Error::plan);
    puts("PASS: local weekly schedules across UTC midnight, DST-free quarter-hour offsets, skip and rollback");
}
static void comparison_tests() {
    Config c=defaults();
    c.sensors[0]={Protocol::ph,9,7,0,2,10};
    c.bindings[0]={Load::lamp,Contact::no,Guard::none};
    c.commands[0]={1,100,1};
    auto &r=c.rules[0];
    r.trigger=Trigger::all;r.enabled=r.count=r.mask=1;
    auto &x=r.when[0];
    for(uint8_t code=0;code<4;code++) {
        bool low=code&1,strict=code>1;
        x={9,Protocol::ph,0,code,8,low?9.f:7.f};
        assert(validate(c)==Error::ok);
        const float beyond=nextafterf(8.f,low?7.f:9.f);
        const float cases[]={x.recover,8.f,beyond};
        for(float v:cases) {
            bool success=v==beyond || (v==8 && !strict);
            assert(x.op().matches(v,8)==success);
            Sample s[slots]{};int8_t di[2]={0,0};Engine e{};OutputCheck check{};
            s[0].values[0]=x.recover;s[0].status=Status::valid;
            const auto &first=e.evaluate(c,s,di,0);
            assert(first.state[0]==Decision::ready && check.observe(c,first,s,di,0,-1,false));
            s[0].values[0]=v;s[0].ms=2000;
            auto out=e.evaluate(c,s,di,2000);
            assert(bool(out.duty[0])==success && check.observe(c,out,s,di,2000,-1,false));
            auto proof=TriggerProof::capture(c,r,s,2000,1);
            assert(bool(proof.count)==success);
            if(success) assert(proof.row[0].comparison==code && proof.valid(2000));
            if(v==8 && !strict) {
                x.comparison+=2;
                OutputCheck reject{};
                assert(!reject.observe(c,out,s,di,2000,-1,false));
                x.comparison=code;
            }
        }
        Rehearsal lab{};lab.begin(c,0);
        lab.target(x)=x.trip;lab.step(0);
        assert(bool(lab.engine.result().duty[0])==!strict);
        if(strict) {
            lab.target(x)=trial_trip(x);lab.step(0);
            assert(lab.fired==0 && lab.engine.result().duty[0] && lab.at_trigger!=8);
        }
        auto image=pack(c,17);Config restored{};uint32_t generation=0;
        assert(image.bytes[4]==(strict?strict_version:2));
        assert(unpack(image,restored,generation) && generation==17 && same_config(c,restored));
        assert(restored.rules[0].when[0].comparison==code);
        if(strict) {
            image.bytes[4]=input_version;
            auto crc=checksum(image.bytes,image.size()-4);
            for(int i=0;i<4;++i) image.bytes[image.size()-4+i]=uint8_t(crc>>(8*i));
            assert(!unpack(image,restored,generation));
        }
    }
    x.comparison=4;
    assert(validate(c)==Error::threshold && !x.op().matches(100,8));
    x={9,Protocol::ph,0,2,7.4999996f,7};
    assert(x.op().matches(7.5f,x.trip));
    r.enabled=0;r.count=3;r.reduction.code=3;r.sustain_s=120;
    r.when[1]={9,Protocol::ph,1,3,11,12};
    r.when[2]={9,Protocol::ph,2,2,2,1};
    Config restored{};uint32_t gen=0;
    for(int days=1;days<128;++days) {
        r.hours={1439,1440,uint8_t(days)};
        auto record=pack(c,91);
        assert(record.bytes[4]==strict_version && unpack(record,restored,gen));
        auto &z=restored.rules[0];
        assert(z.when[0].comparison==2 && z.when[1].comparison==3 && z.when[2].comparison==2);
        assert(z.hours.days==days && z.hours.span==1440 && z.hours.start==1439 && z.reduction.code==3);
    }
    puts("PASS: exact equality, adjacent floats, admission, evidence, rehearsal and 127 V16 calendars");
}
static void display_sum_tests() {
    Config cfg=defaults();
    cfg.sensors[0]={Protocol::ph,9,7,0,1,10};
    cfg.bindings[0]={Load::lamp,Contact::no,Guard::none};
    cfg.commands[0]={1,100,1};
    auto &r=cfg.rules[0];r.trigger=Trigger::all;r.enabled=r.count=r.mask=1;
    for(uint8_t mode=10;mode<=12;mode++) for(uint8_t op=0;op<4;op++) {
        r.reduction.code=mode;
        const bool low=op&1;
        r.when[0]={9,Protocol::ph,0,op,7.5f,low?8.f:7.f};
        auto &c=r.when[0];
        auto record=pack(cfg,51);
        Config copy{};uint32_t gen=0;
        assert(record.bytes[4]==decimal_version && unpack(record,copy,gen) && gen==51 && same_config(copy,cfg));
        record.bytes[4]=op>=2?strict_version:input_version;
        auto crc=checksum(record.bytes,record.size()-4);
        for(int j=0;j<4;++j) record.bytes[record.size()-4+j]=uint8_t(crc>>(8*j));
        assert(!unpack(record,copy,gen));
        int n=int(r.reduction.count());
        for(int dir=-1;dir<=1;dir++) {
            Sample s[slots]{};int8_t di[2]{};Engine e{};OutputCheck check{};PollHistory h{};
            s[0].status=Status::valid;
            int ms=0;
            auto poll=[&](float v) {
                ms+=1000;s[0].ms=ms;s[0].values[0]=v;
                h.record(0,cfg.sensors[0],s[0]);
                auto out=e.evaluate(cfg,s,di,ms,-1,0,CalendarStep::closed,0,&h);
                assert(check.observe(cfg,out,s,di,ms,-1,false,0,CalendarStep::closed,0,&h));
                return out;
            };
            for(int i=1;i<n;i++) assert(poll(c.recover).state[0]==Decision::collecting);
            auto near=poll(nextafterf(c.recover,7.5f));
            assert(near.state[0]==Decision::waiting && near.compared[0][0]==c.recover);
            for(int i=0;i<n;i++) poll(c.recover);
            assert(e.result().state[0]==Decision::ready);
            for(int i=1;i<n;i++) assert(poll(7.5f).state[0]==Decision::ready);
            auto out=poll(dir?nextafterf(7.5f,7.5f+dir):7.5f);
            bool hit=low?(op>=2?dir<0:dir<=0):(op>=2?dir>0:dir>=0);
            assert(out.trip_side[0][0]==dir && out.compared[0][0]==7.5f && bool(out.duty[0])==hit);
            assert(check.at(ms).empty()!=hit);
            auto proof=TriggerProof::capture(cfg,r,s,ms,1,out.compared[0],&h);
            assert(bool(proof.count)==hit);
            if(hit) {
                assert(proof.valid(ms) && proof.side(0)==dir);
                out.trip_side[0][0]=int8_t(dir?0:1);
                OutputCheck forged{};
                assert(!forged.observe(cfg,out,s,di,ms,-1,false,0,CalendarStep::closed,0,&h));
            }
        }
    }
    puts("PASS: V17 displayed decimal means, 36 exact directions with rounded-equal values, rearm and independent veto");
}
static void post_resume_readings() {
    static App app;
    for(int code=0;code<=12;++code) for(int mode=0;mode<7;++mode) {
        Config c=defaults();
        c.bindings[0]={Load::lamp,Contact::no,Guard::none};
        c.commands[0]={1,100,5};
        c.sensors[0]={Protocol::ph,9,1,0,3,60};
        auto &p=c.rules[0];p.trigger=Trigger::all;p.enabled=p.count=p.mask=1;
        p.when[0]={9,Protocol::ph,0,0,8,7.5f};p.reduction.code=uint8_t(code);
        if(mode==1) {
            c.sensors[1]={Protocol::ph,10,1,0,3,60};
            p.trigger=Trigger::any;p.count=2;
            p.when[1]={10,Protocol::ph,0,0,8,7.5f};
        }
        if(mode==2) p.sustain_s=3;
        if(mode==6) p.enabled=0;
        assert(validate(c)==Error::ok);
        Record banks[2]={pack(c,1),{}};
        app.start(banks,false,false,0);
        auto act=[&](Pause target) {
            assert(app.request_hold(HoldIntent(app.screen(),target)));
            app.confirm_hold(target,true);
            assert(app.screen().decision.stopped==(target!=Pause::active));
        };
        auto put=[&](int k,int t,float value) {
            Sample x{};x.ms=t;x.status=Status::valid;x.mode_observed=true;x.values[0]=value;
            assert(app.accept(k,x,nullptr,nullptr));
        };
        if(mode!=6) act(Pause::manual);
        for(int i=0;i<10;++i) for(int k=0;k<p.count;++k) put(k,i*3000,7);
        app.decide(27200,-1);
        if(mode==3) {
            assert(app.request_hold(HoldIntent(app.screen(),Pause::active)));
            app.confirm_hold(Pause::active,false);
            assert(app.screen().decision.stopped && app.shadow(27200).empty());
        }
        if(mode==6) {
            Record store[3]={banks[0],{},{}};
            p.enabled=1;
            assert(app.queue(c) && app.pending());
            app.persist([](int k,const Record &v,void *ctx){
                static_cast<Record*>(ctx)[k]=v;return true;
            },[](int k,Record &v,void *ctx){
                v=static_cast<Record*>(ctx)[k];return true;
            },store,27205);
            assert(app.screen().save==SaveState::ok && app.screen().config.rules[0].enabled);
        } else act(Pause::active);
        app.decide(27210,-1);
        const auto &screen=app.screen();
        assert(screen.samples[0].values[0]==7 && screen.samples[0].status==Status::valid);
        assert(screen.decision.state[0]==Decision::collecting && !screen.decision.gathered[0]);
        for(int t=27220;t<=129000;t+=10) {
            if(mode==4 && t==30200) {
                act(Pause::manual);
                act(Pause::active);
            }
            if(mode==5 && t==33000) {
                Sample bad{};bad.ms=t;bad.status=Status::timeout;
                assert(app.accept(0,bad,nullptr,nullptr));
            } else if(t%3000==0) {
                put(0,t,((t>=66000 && t<99000) || (mode==4 && t==30000))?7:8.5f);
                if(mode==1 && t>30000) put(1,t,7);
            }
            app.decide(t,-1);
            assert(!screen.decision.stopped);
            if(t<99000) {
                assert(!screen.decision.duty[0] && app.shadow(t).empty());
                if(t==30000 && mode==1) assert(screen.decision.state[0]==Decision::collecting);
            } else if(screen.decision.duty[0]) {
                assert(!app.shadow(t).empty() && screen.log.at(0).proof.valid(t));
                break;
            }
        }
        assert(screen.decision.duty[0]==100);
    }
    // An instantaneous result claimed by a caller without a new poll must
    // also fail at the independent verifier when wired to the app history.
    Config c=defaults();
    c.bindings[0]={Load::lamp,Contact::no,Guard::none};
    c.commands[0]={1,100,5};c.sensors[0]={Protocol::ph,9,1,0,3,60};
    auto &p=c.rules[0];p.trigger=Trigger::all;p.enabled=p.count=p.mask=1;
    p.when[0]={9,Protocol::ph,0,0,8,7.5f};
    Sample s[slots]{};int8_t di[2]{};Engine engine;PollHistory polls;
    s[0].status=Status::valid;s[0].values[0]=7;
    engine.evaluate(c,s,di,0);
    s[0].ms=3000;s[0].values[0]=8;
    auto out=engine.evaluate(c,s,di,3000);
    assert(out.duty[0]);
    OutputCheck denied,accepted;
    assert(!denied.observe(c,out,s,di,3000,-1,false,0,CalendarStep::closed,0,&polls));
    assert(denied.at(3000).empty());
    polls.record(0,c.sensors[0],s[0]);
    assert(accepted.observe(c,out,s,di,3000,-1,false,0,CalendarStep::closed,0,&polls));
    puts("PASS: post-resume observation required, 13 reductions x single/ANY/sustained/retry/re-pause/timeout/enable, fresh rearm and independent veto");
}
static Config edge_config(bool parallel=false) {
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,2};
    c.commands[1]={2,100,7};
    auto &r=c.rules[0];r.trigger=Trigger::interval;r.interval_s=1;r.enabled=1;
    r.lead_s=3;r.tail_s=5;r.cooldown_s=10;
    if(parallel) r.mask=3;
    else {r.mask=1;r.visits=0x11;r.sequence=1023;r.pause_s=3;}
    assert(validate(c)==Error::ok);
    assert(Schedule(c,r).total==15);
    return c;
}
static void edge_wait_tests() {
    Sample samples[slots]{};int8_t di[]={0,0};
    unsigned n=0,stops=0;
    for(int mode=0;mode<2;mode++){
        auto c=edge_config(mode);Engine e{};OutputCheck check{};
        for(int ms=0;ms<=16000;++ms) {
            auto &out=e.evaluate(c,samples,di,ms);
            int t=ms-1000;
            bool a=(t>=3000 && t<5000)||(!mode && t>=8000 && t<10000);
            bool b=mode && t>=3000 && t<10000;
            assert(out.before_left[0]==(t>=0 && t<3000?(3000-t+999)/1000:0));
            assert(out.after_left[0]==(t>=10000 && t<15000?(15000-t+999)/1000:0));
            assert(out.duty[0]==100*a && out.duty[1]==100*b);
            assert((out.state[0]==Decision::running)==(t>=0 && t<15000));
            assert(check.observe(c,out,samples,di,ms,-1));
            auto wire=check.at(ms);assert(wire.relay_n[0]==!a && wire.relay_n[1]==!b);
            if(t==2999||t==7999)assert(check.at(ms+1).relay_n[0]);
            if(t>=0 && t<14999 && t%37==0){
                auto z=e;int8_t missing[]={-1,0};
                auto r=z.evaluate(c,samples,missing,ms+1);
                assert(!r.duty[0] && !r.duty[1] && r.state[0]==Decision::interlock);
                r=z.evaluate(c,samples,di,ms+2);
                assert(!r.duty[0] && !r.duty[1] && r.state[0]!=Decision::running);
                auto v=check;auto other=c;other.rules[0].tail_s=4;
                assert(!v.observe(other,out,samples,di,ms,-1));
                auto w=check;auto forged=out;forged.duty[0]=a?0:100;
                assert(!w.observe(c,forged,samples,di,ms,-1));
                ++stops;
            }
            n++;
        }
        assert(e.result().state[0]==Decision::complete);
        assert(e.cooldown(0,16000)==10);
    }
    printf("lead/tail: %u checks, %u interlock interruptions and forged commands\n",n,stops);

    for(unsigned k=0;k<2;k++) {
        auto c=edge_config(k);
        auto rec=pack(c,25);
        assert(rec.size()==edge_size && rec.bytes[4]==20);
        Installation from{},to{};from.cfg=c;strcpy(from.code,"B22");
        auto copy=InstallImage::encode(from);assert(copy.header[7]=='8');
        assert(copy.decode(to) && same_config(to.cfg,c));
        auto &r=c.rules[0];
        Config back{};uint32_t g=0;
        for(size_t n=0;n<edge_size;n++) {
            auto b=rec;b.bytes[n]^=1;assert(!unpack(b,back,g));
        }
        r.lead_s=3601;assert(validate(c)!=Error::ok);r.lead_s=3;
        r.tail_s=3601;assert(validate(c)!=Error::ok);r.tail_s=5;
        r.hours={0,1,1};r.interval_s=45;assert(validate(c)==Error::plan);
        r.interval_s=44;assert(validate(c)==Error::ok);
        r.hours={};r.interval_s=1;
        for(int i=0;i<4;i++){
            r.lead_s=i&1?3600:0;r.tail_s=i&2?3600:0;
            rec=pack(c,25);assert(unpack(rec,back,g) && g==25 && same_config(back,c));
            assert((rec.bytes[4]==20)==(i!=0));
        }
    }
    printf("Two schedule modes, %u torn records, C08 roundtrip, time and bounds OK\n",unsigned(edge_size)*2);
    auto c=edge_config();auto &r=c.rules[0];r.tail_s=8;r.interval_s=10;r.cooldown_s=0;
    auto &b=c.rules[1];b.mask=1;b.trigger=Trigger::interval;b.enabled=1;b.interval_s=120;
    assert(validate(c)==Error::ok);
    int8_t missing[]={-1,0};
    Engine a{};OutputCheck w{};
    for(int t=0;t<=20000;t+=100){
        auto &v=a.evaluate(c,samples,di,t);
        assert(w.observe(c,v,samples,di,t,-1,false));
        if(t==14000){
            auto fault=a;fault.evaluate(c,samples,missing,t+1);
            for(int j=t+1001;j<=t+18001;j+=1000)
                assert((fault.evaluate(c,samples,di,j).state[0]==Decision::running)==(j==t+18001));
        }
    }
    assert(a.result().after_left[0]==8);
    Result f{};f.state[1]=Decision::running;f.started_ms[1]=20001;f.duty[0]=100;
    auto x=w;assert(!x.observe(c,f,samples,di,20001,-1,false));
    auto paused=w;paused.clear(20001);assert(!paused.observe(c,f,samples,di,20001,-1,false));
    assert(w.observe(c,Result{},samples,di,20001,-1,false));
    f.started_ms[1]=20002;
    x=w;assert(!x.observe(c,f,samples,di,20002,-1,false));
    f.started_ms[1]=28000;
    assert(w.observe(c,f,samples,di,28000,-1,false));
    auto next=c;next.rules[0].enabled=0;next.rules[1].interval_s=1;
    a.quiesce(c,21000,false,&next);
    for(int t=21000;t<=28000;t+=1000)
        assert(a.evaluate(next,samples,di,t).duty[0]==(t==28000?100:0));
    r.tail_s=3600;r.cooldown_s=65535;
    assert(validate(c)==Error::ok);
    a.on_boot(c,5);
    assert(a.evaluate(c,samples,di,5).boot_wait[1]==69135);
    assert(a.evaluate(c,samples,di,69135004).boot_wait[1]==1);
    puts("PASS: plan boundary holds survive loss of input, forged handoff, edit, stop and restart");
}
void control_tests() {
    edge_wait_tests();
    post_resume_readings();
    display_sum_tests();
    comparison_tests();
    pattern_tests();
    reduction_tests();
    joint_tests();
    week_tests();
    sustain_tests();
    tank_tests();
    Config cfg=defaults();
    cfg.sensors[0]={Protocol::ph,9,7,0,3,10};
    cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    cfg.bindings[4]={Load::motor,Contact::pwm,Guard::d2_closed};
    cfg.commands[0]={1,100,2};
    cfg.commands[1]={5,45,3};
    {
        ActionTest a;
        a.select(cfg,2);assert(a.index==-1 && !a.start());
        a.select(cfg,0);assert(a.input()==0 && !a.start());
        a.level(0);assert(a.start() && a.duty()==100);
        a.advance(1);assert(a.duty()==100 && !a.start() && a.elapsed==1);
        a.level(1);assert(a.stage==ActionTest::cut && !a.duty());
        a.level(0);assert(a.allowed() && !a.duty() && a.stage==ActionTest::cut);
        assert(a.start());a.stop();assert(!a.duty() && a.stage==ActionTest::stopped);
        assert(a.start());a.advance(2);assert(a.stage==ActionTest::ended && !a.duty());
        a.select(cfg,1);assert(a.input()==1 && !a.start());
        a.level(1);assert(a.start() && a.duty()==45);
        a.level(-1);assert(!a.duty() && a.stage==ActionTest::cut);
        a.level(1);assert(a.start());a.advance(UINT32_MAX);assert(a.elapsed==3 && !a.duty());
        auto second=cfg;
        second.bindings[0].contact=Contact::nc;
        a.select(second,0);a.level(0);assert(!a.start());
        second.bindings[4].guard=Guard::none;
        a.select(second,1);assert(a.input()==-1 && a.start());
        assert(command_duty(a.command,-1)==0 && command_duty(a.command,2999)==45 && !command_duty(a.command,3000));
        puts("PASS: isolated action steps, NC inhibit, PWM, stale DI, manual stop and command deadlines");
    }
    auto &r=cfg.rules[0];
    r.trigger=Trigger::all;r.mask=3;r.count=1;r.enabled=1;r.cooldown_s=10;
    r.when[0]={9,Protocol::ph,0,0,8,7.5f};
    {
        static App host;
        Record initial[2]={pack(cfg,1),{}};
        for(int success=0;success<2;success++) {
            host.start(initial,false,false,0);
            host.restore_hold(Pause::manual);
            host.supervision_gap();
            assert(host.screen().hold.reason==Pause::manual);
            host.set_hold(Pause::active);
            host.supervision_gap();
            host.confirm_hold(Pause::active,success);
            assert(host.screen().decision.stopped && host.screen().hold.write==PauseWrite::pending);
            host.confirm_hold(Pause::gap,true);
            assert(host.screen().hold.reason==Pause::gap && host.screen().hold.write==PauseWrite::idle);
            host.set_hold(Pause::active);
            host.confirm_hold(Pause::active,true);
            assert(!host.screen().decision.stopped);
            host.supervision_gap();
            assert(host.screen().decision.stopped && host.screen().hold.requested==Pause::gap);
        }
        host.start(initial,false,false,0);
        host.restore_hold(Hold::decode(Hold::word(Pause::pins)));
        assert(host.screen().decision.stopped && host.screen().hold.reason==Pause::pins);
        puts("PASS: supervision preempts in-flight and completed resumes on enabled plans");
    }
    auto &other=cfg.rules[1];other=r;other.mask=2;
    assert(validate(cfg)==Error::ok);
    assert(required_contact(cfg,r,0)==1 && required_contact(cfg,r,1)==2);
    assert(!conflicting_contact(cfg));
    cfg.bindings[4].guard=Guard::d1_closed;
    assert(required_contact(cfg,r,0)==3 && conflicting_contact(cfg));
    r.enabled=0;assert(!conflicting_contact(cfg));
    cfg.bindings[4].guard=Guard::d1_open;r.enabled=1;
    assert(required_contact(cfg,r,0)==1 && required_contact(cfg,r,1)==0 && !conflicting_contact(cfg));
    cfg.bindings[4].guard=Guard::d2_closed;
    puts("PASS: incompatible contact requirements rejected on enable, disabled drafts preserved");
    Config checked{};uint32_t gen;
    assert(unpack(pack(cfg,42),checked,gen));
    assert(gen==42 && checked.rules[1].when[0].recover==7.5f && checked.commands[1].duty==45);
    cfg.sensors[0].address=3;assert(validate(cfg)==Error::reference);cfg.sensors[0].address=9;
    r.when[0].trip=NAN;assert(validate(cfg)==Error::threshold);r.when[0].trip=8;
    cfg.commands[2]=cfg.commands[0];r.mask=5;assert(validate(cfg)==Error::conflict);r.mask=3;
    Sample s[slots]{};int8_t di[2]={0,1};
    Engine e;
    auto tick=[&](int64_t t,float v,int64_t minute=-1) {
        s[0].ms=t;s[0].status=Status::valid;s[0].values[0]=v;
        return e.evaluate(cfg,s,di,t,minute);
    };
    {
        TestBus bus{};
        tick(0,7.0f);
        assert(tick(10,8.5f).duty[0]==100);
        bus.mode=1;
        s[0]=bus.read(cfg.sensors[0],cfg.baud,40);
        assert(s[0].status==Status::orp);
        auto &blocked=e.evaluate(cfg,s,di,40);
        assert(!blocked.duty[0] && !blocked.duty[4] && blocked.state[0]==Decision::invalid);
        assert(!tick(11000,8.4f).duty[0]);
        tick(11010,7);
        assert(tick(11020,8.1f).duty[0]==100);
        puts("PASS: live mode change interrupts dependent action group and requires threshold reset");
    }
    e.on_boot(cfg,100);
    assert(tick(100,7).boot_wait[0]==10);
    assert(tick(10099,7).boot_wait[1]==1);
    e.quiesce(cfg,10099,false);
    assert(!tick(10100,8).duty[0]);
    tick(10101,7);
    assert(tick(10102,8).duty[0]);
    e.on_boot(cfg,0);auto old_trigger=r.trigger;
    r.trigger=Trigger::daily;r.minute=90;r.count=0;
    tick(9800,7,89);
    assert(!tick(10000,7,90).duty[0]);
    r.trigger=old_trigger;r.count=1;r.minute=0;
    puts("PASS: per-channel reboot lockout, no replay at first recovered minute or threshold");
    e.reset();
    assert(tick(0,8.5f).state[0]==Decision::waiting);
    assert(tick(10,7.8f).state[0]==Decision::waiting);
    assert(tick(20,7.5f).state[0]==Decision::ready);
    auto out=tick(30,8);
    assert(out.duty[0]==100 && out.duty[4]==45 && out.state[1]==Decision::occupied);
    {
        OutputCheck shield;
        auto push=[&](const Result &v,int64_t now){return shield.observe(cfg,v,s,di,now,-1);};
        auto no_reading=out;no_reading.qualified[0]=0;
        assert(!push(no_reading,30));shield.clear();
        s[0].values[0]=7.99f;assert(!push(out,30));s[0].values[0]=8;shield.clear();
        assert(shield.at(30).empty() && push(out,30));
        assert(!shield.at(30).relay_n[0] && shield.at(30).pwm[0]==45);
        assert(shield.at(29).empty() && !shield.at(280).empty() && shield.at(281).empty());
        assert(!push(out,281)); // an expired observation cannot revive the old command
        auto begin=[&](){
            shield.clear();
            for(int t=30;t<2029;t+=200) assert(push(out,t));
            assert(push(out,2029));
        };
        begin();
        auto due=shield.at(2030);
        assert(due.relay_n[0] && due.pwm[0]==45);
        assert(!push(out,2030) && shield.at(2030).empty());
        shield.clear();assert(!push(out,2031)); // old group after reset
        begin();
        auto expired=out;expired.duty[0]=0;
        assert(push(expired,2030) && !shield.at(3029).pwm[0]); // freshness lease ended
        for(int t=2230;t<3029;t+=200) assert(push(expired,t));
        assert(push(expired,3029) && shield.at(3029).pwm[0] && shield.at(3030).empty());
        assert(!push(expired,3030));
        puts("PASS: B22 logical levels, per-branch expiry, stale reads, reset and late replay");
        for(int k=0;k<channels;k++) for(int duty=0;duty<=255;duty++) {
            if(duty==out.duty[k]) continue;
            shield.clear();auto altered=out;altered.duty[k]=uint8_t(duty);
            assert(!push(altered,30) && shield.at(30).empty());
            assert(!push(out,30));
        }
        shield.clear();assert(push(out,30));auto wrong=out;wrong.started_ms[0]=31;
        assert(!push(wrong,31));
        shield.clear();assert(push(out,30));cfg.commands[0].seconds++;
        assert(!push(out,31));cfg.commands[0].seconds--;
        shield.clear();assert(push(out,30));cfg.bindings[0].load=Load::lamp;
        assert(!push(out,31));cfg.bindings[0].load=Load::pump;
        shield.clear();wrong=out;wrong.state[1]=Decision::running;wrong.started_ms[1]=30;
        assert(!push(wrong,30));
        begin();di[0]=-1;assert(!push(expired,2030));di[0]=0;
        shield.clear();assert(push(out,30));s[0].status=Status::timeout;
        assert(!push(out,31));s[0].status=Status::valid;
        shield.clear();assert(push(out,30));assert(!push(out,29));
        shield.clear();wrong=out;wrong.started_ms[0]=6000;
        assert(push(wrong,6000) && !shield.at(6030).empty() && shield.at(6031).empty());
        puts("PASS: 1530 corrupt duties, shifted start, deadline extension, ownership, DI and freshness");
    }
    {
        OutputCheck shield;
        Config all=defaults();Result orders{};
        for(int i=0;i<channels;i++) {
            all.bindings[i]={Load::other,i<4?Contact::no:Contact::pwm,Guard::none};
            all.commands[i]={uint8_t(i+1),uint8_t(i<4?100:10*i),1};
            auto &plan=all.rules[i];plan.enabled=1;plan.trigger=Trigger::daily;plan.mask=1u<<i;
        }
        for(int mask=0;mask<64;mask++) {
            shield.clear();
            for(int i=0;i<channels;i++) {
                bool run=mask&(1<<i);
                orders.state[i]=run?Decision::running:Decision::ready;
                orders.duty[i]=run?all.commands[i].duty:0;
            }
            constexpr int64_t scheduled=21000*1440;
            if(mask) {
                assert(!shield.observe(all,orders,s,di,0,scheduled));
                shield.clear();
                assert(!shield.observe(all,orders,s,di,0,scheduled+1,true,0,CalendarStep::allow));
                shield.clear();
                auto wrong_day=all;
                for(auto &plan:wrong_day.rules) plan.once_day=21001;
                assert(!shield.observe(wrong_day,orders,s,di,0,scheduled,true,0,CalendarStep::allow));
                shield.clear();
            }
            assert(shield.observe(all,orders,s,di,0,scheduled,true,0,CalendarStep::allow));
            auto frame=shield.at(1);
            for(int i=0;i<4;i++) assert(frame.relay_n[i]==!(mask&(1<<i)));
            assert(frame.pwm[0]==orders.duty[4] && frame.pwm[1]==orders.duty[5]);
            if(mask) assert(!shield.observe(all,orders,s,di,1,-1) && shield.at(1).empty());
        }
        puts("PASS: all 64 B22 relay/PWM vectors, time source lost on daily run");
    }
    {
        DecisionLog history{};Result blocked=out;
        blocked.state[0]=Decision::interlock;
        int8_t v[2]={-1,0};
        history.record(cfg,out,blocked,v,40);
        assert(history.at(0).mapping_valid() && history.at(0).cause(0)==1 && history.at(0).cause(4)==2);
        history.record(cfg,blocked,blocked,v,41);assert(history.used==1);
        v[0]=1;history.record(cfg,blocked,blocked,v,42);assert(history.used==2);
        v[1]=1;history.record(cfg,blocked,blocked,v,43);assert(!history.at(0).cause(4));
        puts("PASS: contact stabilization stored per inhibited channel without duplicate snapshots");
    }
    DecisionLog log{};
    log.record(cfg,{},out,di,30);
    assert(log.used==2 && log.at(0).result==Decision::occupied && log.at(1).mask==17);
    for(int i=1;i<=100;++i) log.record(cfg,{},out,di,30+i);
    assert(log.used==30 && log.at(0).ms==130 && log.at(29).ms==116);
    log.record(cfg,out,{},di,150,true);
    assert(log.at(0).reconfigured && log.at(0).plan==1);
    puts("PASS: decision log frozen mapping, edit interruption and bounded wraparound");
    assert(tick(2029,7.9f).duty[0]==100);
    out=tick(2030,7.9f);
    assert(!out.duty[0] && out.duty[4]==45);
    assert(tick(3030,8.1f).state[0]==Decision::complete);
    assert(tick(5000,7.4f).state[0]==Decision::cooldown);
    assert(!tick(15000,8.1f).duty[0]);
    other.mask=1;other.when[0].trip=9;other.when[0].recover=8.4f;
    e.reset();tick(0,7);out=tick(1,8);assert(out.duty[0]);
    out=tick(2100,9);
    assert(!out.duty[0] && out.duty[4] && out.state[1]==Decision::occupied);
    tick(3001,8);out=tick(3002,9);
    assert(!out.duty[0] && out.state[1]==Decision::cooldown);
    e.quiesce(cfg,3100,false);r.enabled=0;
    tick(3200,7);assert(!tick(3300,9).duty[0]);
    tick(13001,7);assert(tick(13002,9).duty[0]);
    puts("PASS: group ownership and per-channel cooldown persist across competing plans");
    r.enabled=1;
    other.enabled=0;e.reset();
    tick(20000,7);assert(tick(21000,8).duty[0]);
    di[1]=-1;out=tick(21001,8);
    assert(out.state[0]==Decision::interlock && !out.duty[0] && !out.duty[4]);
    di[1]=1;assert(!tick(21002,8).duty[0]);
    tick(21003,7);assert(tick(21004,8).state[0]==Decision::cooldown && !e.result().duty[0]);
    tick(31001,7);assert(tick(31002,8).duty[0]);
    assert(e.evaluate(cfg,s,di,40000).state[0]==Decision::invalid);
    assert(!tick(40001,8).duty[0]);
    e.stop();assert(tick(41000,7).stopped && !tick(42000,8).duty[0]);
    e.reset();tick(0,7);assert(tick(1,8).duty[0]);
    e.quiesce(cfg,101,false);
    assert(!e.result().duty[0] && e.cooldown(0,102)==10);
    r.enabled=0;tick(201,7);r.enabled=1;
    e.quiesce(cfg,301,true);assert(tick(302,7).stopped);
    e.quiesce(cfg,401,false);
    assert(tick(501,7).state[0]==Decision::cooldown);
    assert(!tick(10102,8).duty[0]);tick(10103,7);
    assert(tick(10104,8).duty[0]);
    puts("PASS: interruption, disable, stop and resume preserve cooldown across configuration changes");
    e.reset();r.count=2;r.when[1]={9,Protocol::ph,1,1,18,20};
    s[0].values[1]=21;tick(1,7);
    assert(!tick(2,8).duty[0]);s[0].values[1]=17;assert(tick(3,8).duty[0]);
    r.trigger=Trigger::any;e.reset();s[0].values[1]=21;tick(10,7);
    assert(tick(20,8).duty[0]);s[0].values[1]=NAN;assert(!tick(30,8).duty[0]);
    e.reset();r.trigger=Trigger::daily;r.count=0;r.minute=90;
    assert(tick(0,7,90).state[0]==Decision::ready && !e.result().duty[0]);
    tick(1,7,89);assert(!tick(2,7,90).duty[0]);
    tick(3,7,1440+89);assert(tick(4,7,1440+90).duty[0]);
    assert(!tick(5,7,-1).duty[0]);
    assert(!tick(10,7,1440*2+90).duty[0]);
    assert(tick(9,7).stopped);
    cfg.bindings[0].contact=Contact::nc;
    e.reset();tick(0,7,89);assert(tick(1,7,90).state[0]==Decision::interlock);
    puts("PASS: binding, hysteresis, grouped deadlines, conflict, DI failure, stale data, stop and time jumps");
}
