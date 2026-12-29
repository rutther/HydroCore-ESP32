#include "inspection.hpp"
#include <assert.h>
using namespace hc;
void inspection_test() {
    Config c=defaults();
    Inspection v{{-1,-1},{},{},false,{},0};
    char value[4096]{};
    auto send=[&](const char *s){
        assert(strlen(value)+strlen(s)<sizeof(value));
        strcat(value,s);return true;
    };
    assert(inspection_json(c,v,send));
    assert(strstr(value,"\"cpu\":-1") && strstr(value,"\"plans\":[]") && strstr(value,"\"unknown\""));
    assert(strstr(value,"\"recording_days\":-1"));
    assert(strstr(value,R"("pin_current":-1)"));
    v.review=33;v.hold.restore(Pause::pins,67);
    value[0]=0;
    assert(inspection_json(c,v,send));
    assert(strstr(value,R"("configuration_review":33)") && strstr(value,R"("pause":"pins")") &&
           strstr(value,R"("pin_previous":67)"));
    v.review=0;v.hold={};
    v.readback=0;
    v.medium=Media::writable;
    v.di[0]=1;v.di[1]=0;
    v.health={1,14,32,8,11000000000,56000000000,PowerReset::brownout};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[4]={Load::motor,Contact::pwm,Guard::d2_open};
    c.commands[0]={1,100,10};c.commands[1]={5,42,20};
    c.sensors[0]={Protocol::ph,9,3,0,3,10};v.skipped[0]=3;
    c.rules[0]={Trigger::any,1,1,2,0,60,{{9,Protocol::ph,0,0,7.6f,7.4f},{9,Protocol::ph,1,1,5,6}},15,0,0,0,0,0,3,{1350,180,1},{}};
    strcpy(c.rules[0].name,"一号夜间补水");
    c.rules[3]={Trigger::daily,1,2,0,1035,130,{},0,64,0,0,0,0,0,{},{}};
    c.rules[4]={Trigger::interval,1,2,0,0,30,{},0,0,3600,0,0,0,0,{},{}};
    v.result.state[4]=Decision::ready;v.result.interval_left[4]=61;
    assert(validate(c)==Error::ok);
    v.result.state[0]=Decision::interlock;v.result.state[3]=Decision::ready;
    value[0]=0;assert(inspection_json(c,v,send));
    assert(strstr(value,"\"recording_days\":40687") && strstr(value,"\"local_copy_low\":false"));
    assert(strstr(value,"\"blocked\"") && strstr(value,"\"pass\""));
    assert(strstr(value,"\"channels\":[5]") && strstr(value,"56000000000"));
    assert(!inspection_json(c,v,[](const char*){return false;}));
    assert(strstr(value,R"("interval_s":3600,"interval_left_s":61)"));
    assert(strstr(value,R"("trigger":"any")") && strstr(value,R"("metric":"temperature")"));
    assert(strstr(value,R"("utc_minute":1035,"utc_weekdays":64)") && strstr(value,R"("duty":42,"seconds":20)"));
    assert(strstr(value,R"("contact":"no")") && strstr(value,R"("contact":"pwm")"));
    {
        char formatted[430],copy[sizeof(value)]{};
        memset(formatted,0x5a,sizeof formatted);
        int n=0;
        auto append=[&](const char *s){
            assert(strlen(copy)+strlen(s)<sizeof(copy));
            strcat(copy,s);++n;
            return true;
        };
        assert(inspection_json(c,v,append,formatted) && !strcmp(copy,value));
        for(int cut=1;cut<=n;++cut){
            int calls=0;
            assert(!inspection_json(c,v,[&](const char*){return ++calls<cut;},formatted));
            assert(calls==cut);
        }
    }
    {
        auto strict=c;
        strict.rules[0].when[0].comparison=2;
        strict.rules[0].when[1].comparison=3;
        value[0]=0;assert(inspection_json(strict,v,send));
        assert(strstr(value,R"("below":false,"operator":">")") && strstr(value,R"("below":true,"operator":"<")"));
        value[0]=0;assert(inspection_json(c,v,send));
    }
    int calls=0;
    assert(!inspection_json(c,v,[&](const char*s){++calls;return !strstr(s,"temperature");}) && calls>5);
    auto bad=c;bad.rules[0].when[1].metric=255;
    assert(!inspection_json(bad,v,[](const char*){return true;}));
    assert(strstr(value,R"("polls":[{"address":9,"period_s":3,"persist_s":10,"skipped":3,"protocol":2,"vendor":"Lanchang","model":"lanchang_ph","function":3,"alarm_raw":null})"));
    {
        Quality q{};
        auto &meter=c.sensors[0];
        Sample s{};s.status=Status::valid;s.mode_observed=true;s.ms=400;s.warning=0x204;
        q.add(s,nullptr);
        auto fresh=q.alarm(s,meter,6400);
        assert(fresh.code==0x204 && fresh.known && fresh.last_age_ms==6000);
        assert(!q.alarm(s,meter,399).known && !q.alarm(s,meter,6401).known);
        Sample lost{};lost.status=Status::bad_crc;lost.ms=6500;q.add(lost,nullptr);
        auto gap=q.alarm(lost,meter,7000);
        assert(!gap.known && !gap.code && gap.last==0x204 && gap.last_age_ms==6600);
        s.warning=0;s.ms=7200;q.add(s,nullptr);
        auto clear=q.alarm(s,meter,7200);
        assert(clear.known && !clear.code && clear.last==0x204 && clear.last_age_ms==6800);
        auto ec=meter;ec.protocol=Protocol::ec;
        assert(!q.alarm(s,ec,7200).known && !q.alarm(s,ec,7200).last);
        s.status=Status::orp;s.mode=1;s.warning=65535;s.ms=7400;q.add(s,nullptr);
        assert(q.alarm(s,meter,7401).code==65535);
        puts("PASS: raw alarm time, nonzero history, stale, dropped frame, recovery, ORP and address isolation");
    }
    FILE *out=fopen("inspection.json","wb");assert(out);
    assert(fputs(value,out)>=0 && fclose(out)==0);
    v.result.state[3]=Decision::calendar;
    value[0]=0;assert(inspection_json(c,v,send) && strstr(value,"calendar_fault"));
    v.result.state[3]=Decision::skipped;
    value[0]=0;assert(inspection_json(c,v,send) && strstr(value,"time_skipped"));
    c.rules[3].once_day=21242;c.rules[3].weekdays=0;
    value[0]=0;assert(inspection_json(c,v,send) && strstr(value,R"("trigger":"once")") && strstr(value,R"("once_utc_day":21242)"));
    static Display d{};
    d.storage=true;d.past.state=AuditState::ready;d.past.damaged=1;
    d.log.add({1000,Decision::running,1,17,{0,0},false,Pause::active,Load::unused,0,0,0});
    d.log.entries[0].proof={{{9,Protocol::ph,0,0,8,8.25f,84},{10,Protocol::ec,0,1,0.15f,0.3f,510}},Trigger::any,2,1,3};
    d.log.add({2700,Decision::interlock,1,17,{1,0},false,Pause::active,Load::unused,1766361599700LL,0,1,1});
    d.log.add({2800,Decision::stopped,4,16,{1,-1},false,Pause::gap,Load::motor,1766361600000LL,0,0});
    d.past.history.add({93301,Decision::interlock,3,2,{0,1},false,Pause::active,Load::valve,0,12,4});
    Recent recent{};bool prior;
    assert(!Recent::scope("scope=past&scope=current",prior) && !Recent::scope("scope=all",prior));
    assert(Recent::scope("",prior) && !prior && Recent::scope("scope=current",prior) && !prior);
    assert(Recent::scope("scope=past",prior) && prior);
    for(int past=0;past<2;past++) {
        recent.capture(d,past);
        value[0]=0;assert(recent.json(send));
        out=fopen(past?"past.json":"current.json","wb");assert(out);
        assert(fputs(value,out)>=0 && fclose(out)==0);
    }
    assert(!recent.json([](const char*){return false;}));
    auto &filtered=d.log.entries[0].proof;filtered.reduction={1};
    for(int j=0;j<2;j++) for(float &v:filtered.inputs[j]) v=filtered.row[j].value;
    filtered.inputs[0][0]=7.25f; filtered.inputs[0][2]=9.25f;
    recent.capture(d,false);value[0]=0;assert(recent.json(send));
    out=fopen("averaged.json","wb");assert(out);
    assert(fputs(value,out)>=0 && fclose(out)==0);
    filtered.reduction={10};
    auto &upper=filtered.row[0];
    upper.comparison=2;upper.trip=upper.value=7.5f;
    filtered.inputs[0][0]=7.5f;filtered.inputs[0][1]=7.5f;filtered.inputs[0][2]=7.5000005f;
    auto &lower=filtered.row[1];
    lower.comparison=3;lower.trip=lower.value=7.5f;
    filtered.inputs[1][0]=7.50390625f;filtered.inputs[1][1]=7.49609375f;filtered.inputs[1][2]=7.5f;
    assert(filtered.valid(1000) && filtered.side(0)==1 && filtered.side(1)==0);
    recent.capture(d,false);value[0]=0;assert(recent.json(send));
    assert(strstr(value,R"("aggregation":"decimal_mean")") && strstr(value,R"("trip_side":1)") &&
           strstr(value,R"("samples":[7.5039062,7.4960938,7.5])"));
    out=fopen("decimal-events.json","wb");assert(out);
    assert(fputs(value,out)>=0 && fclose(out)==0);
    for(int i=0;i<95;i++) d.log.add({3000+i,Decision::complete,1,63,{-1,-1},false,Pause::active,Load::unused,0,0,0});
    recent.capture(d,false);d.log={};
    int fragments=0;assert(!recent.json([&](const char*){return ++fragments<15;}));
    assert(recent.log.used==30 && recent.log.at(29).ms==3065 && fragments==15);
    recent.log.entries[0].result=Decision(255);
    assert(!recent.json([](const char*){return true;}));
    puts("PASS: decision snapshots, frozen mappings, current and past, wrap, malformed and revoked streams");
    v.hold.reason=Pause::gap;v.hold.write=PauseWrite::failed;
    c.bindings[0].contact=Contact::nc;
    value[0]=0;assert(inspection_json(c,v,send));
    assert(strstr(value,"\"nc\"") && strstr(value,"\"gap\"") && strstr(value,"\"save_failed\":true"));
    v.tank[0]=TankState::alarm;v.tank[1]=TankState::verify;
    value[0]=0;assert(inspection_json(c,v,send));
    assert(strstr(value,R"("tanks":["alarm","verify"])") && strstr(value,R"("guard":"verify")"));
    static Display source{};
    source.pin_sample={1000,0};source.now=1000;
    source.levels[0]=0;source.levels[1]=1;source.decision.state[0]=Decision::running;
    source.decision.duty[0]=100;
    source.tanks[0].configure(LowLevel::open);source.tanks[0].observe(1,1000);
    auto fresh=Inspection::capture(source,{},1250);
    auto stale=Inspection::capture(source,{},1251);
    assert(fresh.readback==0 && fresh.di[0]==0 && fresh.tank[0]==TankState::alarm);
    assert(stale.readback==-1 && stale.di[0]==-1 && stale.di[1]==-1 && stale.tank[0]==TankState::unstable);
    assert(stale.result.duty[0]==0 && source.decision.duty[0]==100 && source.levels[0]==0);
    value[0]=0;assert(inspection_json(c,stale,send) && strstr(value,R"("state":"unknown")") && !strstr(value,R"("phase":"on")"));
    source.as_of(1251);
    assert(source.tanks[0].state(1251)==TankState::unstable && source.levels[0]==-1);
    puts("PASS: stale supervisor masks both DI and duty at LCD and HTTP capture, does not clear controller latch");
    v.pins=1;value[0]=0;assert(inspection_json(c,v,send));
    assert(strstr(value,"\"mismatch\"") && strstr(value,"\"pins\""));
    puts("PASS: remote inspection serialization, stop, DI, output lock and denied sink");
}
