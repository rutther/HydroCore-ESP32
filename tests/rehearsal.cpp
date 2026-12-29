#ifdef NDEBUG
#undef NDEBUG
#endif
#include "rehearsal.hpp"
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include <string.h>
using namespace hc;
namespace {
Rehearsal actual,baseline;
unsigned long reads;
clock_t cost,reference;
// Read one sample per due source. Never call the batching code.
void reference_tick(int64_t at) {
    auto &b=baseline;
    b.time=at;
    auto &r=b.isolated.rules[0];
    for(int k=0;k<3;k++) {
        if(b.due[k]>at) continue;
        assert(b.due[k]==at);
        auto &s=b.samples[k];
        s.ms=at;s.status=b.failed?Status::timeout:Status::valid;
        memcpy(s.values,b.input[k],sizeof s.values);
        b.history.record(k,b.isolated.sensors[k],s);
        b.due[k]=at+1000LL*b.isolated.sensors[k].period_s;
    }
    b.engine.evaluate(b.isolated,b.samples,b.di,at,r.hours.days?b.minute+at/60000:-1,
                      0,CalendarStep::allow,unsigned(at%60000),&b.history);
}
void compare(int64_t duration) {
    auto t=clock();
    actual.step(duration);
    cost+=clock()-t;
    t=clock();
    auto until=baseline.time+duration;
    auto state=baseline.engine.result().state[0];
    do {
        auto at=baseline.next_poll();
        if(at>until) at=until;
        int64_t boundary=baseline.time+60000-baseline.time%60000;
        if(baseline.isolated.rules[0].hours.days && boundary<at) at=boundary;
        reference_tick(at);++reads;
        auto d=baseline.engine.result().state[0];
        if(d==Decision::outside || (state!=Decision::running && d==Decision::running)) break;
    } while(baseline.time<until);
    reference+=clock()-t;
    auto &a=actual.engine.result(),&b=baseline.engine.result();
    assert(actual.time==baseline.time && a.state[0]==b.state[0]);
    assert(a.started_ms[0]==b.started_ms[0] && a.gathered[0]==b.gathered[0]);
    assert(a.limit_wait[0]==b.limit_wait[0] && a.qualifying[0]==b.qualifying[0]);
    assert(actual.engine.cooldown(0,actual.time)==baseline.engine.cooldown(0,baseline.time));
    for(int j=0;j<channels;j++) assert(a.duty[j]==b.duty[j]);
    for(int j=0;j<criteria;j++) {
        assert(a.compared[0][j]==b.compared[0][j]);
        assert(actual.due[j]==baseline.due[j] && actual.samples[j].ms==baseline.samples[j].ms);
        for(int i=0;i<10;i++) {
            float x=0,y=0;
            assert(actual.history.recent(j,i,0,x)==baseline.history.recent(j,i,0,y));
            assert(x==y);
        }
    }
}
void run(unsigned kind,bool group,bool window,bool hourly,bool offset=false){
    Config c=defaults();
    c.sensors[0]={Protocol::ph,9,7,0,1,10};
    c.sensors[1]={Protocol::ec,10,31,0,4,10};
    c.sensors[2]={Protocol::corrosion,8,3,0,7,10};
    if(offset) {c.sensors[0].period_s=9;c.sensors[1].period_s=7;}
    auto &r=c.rules[0];r.trigger=Trigger::all;r.enabled=1;r.count=3;
    r.when[0]={9,Protocol::ph,0,0,8,7};
    r.when[1]={10,Protocol::ec,0,0,1,0.5f};
    r.when[2]={8,Protocol::corrosion,0,0,0.02f,0.01f};
    r.cooldown_s=hourly?30:65535;r.reduction.code=uint8_t(kind);
    if(window) r.hours={1350,uint16_t(group?720:13),1};
    if(hourly) r.hourly=1;
    for(int i=0;i<(group?6:1);i++) {
        c.bindings[i]={Load::pump,i<4?Contact::no:Contact::pwm,Guard::none};
        c.commands[i]={uint8_t(i+1),uint8_t(i<4?100:50),uint16_t(group?3600:11)};
        r.mask|=1<<i;
    }
    if(group) {r.pause_s=3600;r.sequence=376;}
    assert(validate(c)==Error::ok);
    actual.begin(c,0);baseline.begin(c,0);
    compare(92000);
    assert(actual.engine.result().state[0]==Decision::ready);
    for(int j=0;j<3;j++) actual.target(r.when[j])=baseline.target(r.when[j])=r.when[j].trip;
    compare(90000);
    assert(actual.engine.result().state[0]==Decision::running);
    for(int j=0;j<3;j++) actual.target(r.when[j])=baseline.target(r.when[j])=r.when[j].recover;
    compare(9123);compare(1000LL*Schedule(c,r).total-9123);
    assert(actual.engine.result().state[0]==Decision::complete);
    compare(0);
    compare(1537);
    compare(1000LL*(hourly?3600-11:r.cooldown_s)-1537);
    if(window && !hourly) {assert(actual.engine.result().state[0]==Decision::outside);return;}
    compare(58000);
    assert(actual.engine.result().state[0]==Decision::ready);
    actual.failed=baseline.failed=true;compare(7000);
    assert(actual.engine.result().state[0]==Decision::invalid);
    actual.failed=baseline.failed=false;compare(91000);
    assert(actual.engine.result().state[0]==Decision::ready);
}
}
static void cutoff() {
    auto c=defaults();
    c.bindings[0]={Load::lamp,Contact::no,Guard::none};
    c.commands[0]={1,100,1};
    auto &r=c.rules[0];r.trigger=Trigger::all;r.mask=r.count=1;
    c.sensors[0]={Protocol::ph,9,7,0,7,10};
    r.when[0]={9,Protocol::ph,0,0,8,7};r.hours={1391,2,1};
    assert(validate(c)==Error::ok);
    for(uint8_t k=0;k<=1;++k) {
        r.reduction.code=k;
        actual.begin(c,0);
        actual.step(53500);actual.step(3600000);
        assert(actual.engine.result().state[0]==Decision::outside);
        assert(actual.time==120000);
    }
}
int main() {
    cutoff();
    for(int i=1;i<=9;i++) {
        run(i,false,false,false);run(i,true,false,false);
        run(i,false,false,true);run(i,false,true,false);run(i,true,true,false);
        run(i,false,true,false,true);run(i,false,false,false,true);run(i,true,true,false,true);
    }
    printf("PASS: 72 scenarios, %lu reference ticks; native %.3fs vs reference %.3fs\n",reads,
            double(cost)/CLOCKS_PER_SEC,double(reference)/CLOCKS_PER_SEC);
}
