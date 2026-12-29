#include "trend.hpp"
#include "projection.hpp"
#include "download.hpp"
#include "storage.hpp"
#include "audit.hpp"
#include "trend_api.hpp"
#include "app.hpp"
#include <math.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
using namespace hc;
static void cutover_tests() {
    static App node;
    struct Fixture {
        Record disk[3];Snapshot sample;int emitted;bool fail;
    };
    auto put=[](int i,const Record &r,void *p){
        auto &f=*static_cast<Fixture*>(p);
        if(f.fail) return false;
        f.disk[i]=r;return true;
    };
    auto get=[](int i,Record &r,void *p){r=static_cast<Fixture*>(p)->disk[i];return true;};
    auto emit=[](const Snapshot &s,void *p){auto &f=*static_cast<Fixture*>(p);f.sample=s;++f.emitted;};
    Journal file;
    const int starts[]={0,20000},delays[]={0,1,9999,10000,20010};
    const int64_t epoch=1766361600000LL;
    unsigned seq=0;
    for(int start:starts) for(int delay:delays) for(int error=0;error<2;error++) {
        Config cfg=defaults();cfg.sensors[0]={Protocol::ph,9,1,0,3,10};
        Record seed[2]={pack(cfg,1),{}};
        Fixture f{{seed[0],{},seed[0]},{},0,false};
        node.start(seed,false,true,start);
        Sample a{};a.ms=start;
        a.status=error?Status::timeout:Status::valid;a.values[0]=7.25;
        a.mode_observed=!error;a.warning=error?0:516;
        assert(node.accept(0,a,emit,&f));
        if(delay==1) {
            auto name=cfg;strcpy(name.input_name[0],"Door");
            assert(node.queue(name));node.persist(put,get,&f,start,emit);
            assert(node.screen().save==SaveState::ok && !f.emitted);
            f.fail=true;
            auto next=cfg;next.sensors[0].address=10;
            assert(node.queue(next));node.persist(put,get,&f,start,emit);
            assert(node.screen().save==SaveState::failed && !f.emitted);
            f.fail=false;
        }
        if(error) cfg.baud=19200;else cfg.sensors[0].address=10;
        assert(node.queue(cfg));
        node.persist(put,get,&f,start+delay,emit);
        assert(node.screen().save==SaveState::ok && f.emitted==1);
        auto &s=f.sample;
        auto &w=s.window;
        int duration=delay>10000?10000:delay;
        assert(s.sensor.address==9 && w.start_ms==start && s.end_ms==start+duration);
        assert(w.good==unsigned(!error) && w.errors==unsigned(error));
        assert(!node.poller().slot(0).window.good && !node.poller().slot(0).window.errors);
        auto basis=error?TimeBasis::estimated:TimeBasis::network;
        assert(file.append("cutover",seq,s,epoch+seq,basis));
        Entry b=encode_entry({seq,epoch+seq,s,basis});
        Stored v{};
        assert(decode_entry(b,v) && v.snap.window.start_ms==start && v.snap.end_ms==start+duration);
        if(!delay) {
            assert(!memcmp(b.bytes+120,"0MS!",4));
            auto patch=[](Entry &r){
                auto code=checksum(r.bytes,124);
                for(int i=0;i<4;i++) r.bytes[124+i]=uint8_t(code>>(8*i));
            };
            auto wrong=b;wrong.bytes[36]++;patch(wrong);assert(!decode_entry(wrong,v));
            auto invalid=s;invalid.window.errors++;
            assert(!file.append("cutover",99,invalid,epoch,basis));
            invalid=s;invalid.window.start_ms++;assert(!file.append("cutover",99,invalid,epoch,basis));
            invalid=s;invalid.end_ms+=10001;assert(!file.append("cutover",99,invalid,epoch,basis));
            if(start) for(int legacy=0;legacy<=1;legacy++) {
                auto old=encode_entry({seq,epoch,s,legacy?TimeBasis::legacy:basis});
                memset(old.bytes+120,0,4);patch(old);
                assert(decode_entry(old,v) && v.snap.window.start_ms==start-10000);
            }
        }
        ++seq;
    }
    auto send=[](const char *s,size_t n,void *p){return fwrite(s,1,n,static_cast<FILE*>(p))==n;};
    FILE *out=fopen("cutover/stream.csv","wb");
    Report r{};
    assert(out && csv("cutover",{epoch,epoch+seq},send,out,r) && !fclose(out));
    assert(r.records==seq && !r.corrupt);
    auto result=copy_csv("cutover",{epoch,epoch+seq},25);
    assert(result.state==FileState::done && result.report.records==seq && !result.report.corrupt);
    char path[160];snprintf(path,sizeof path,"cutover/%s",result.name);
    assert(!rename(path,"cutover/local.csv"));
    puts("PASS: 20 cutovers, same tick, late apply, retry, good/error, legacy periods and pH");
}
static void pending_windows() {
    // Simulate the bounded FIFO used by the single P4 archive task. A failed
    // append MAY have landed: retain only windows never handed to the file.
    static_assert(Recorder::pending_capacity>=60*slots);
    struct Backlog {
        unsigned item[Recorder::pending_capacity],n=0,lost=0;
        void put(unsigned id,unsigned limit) {
            if(n==limit) ++lost;
            else item[n++]=id;
        }
    };
    unsigned periods[]={1,10};
    for(unsigned period:periods) {
        Recorder r;
        r.capacity(0,true,128*journal_floor);
        r.written(0,false); // uncertain previous call is not in the queue
        Backlog b{};
        for(unsigned ms=0;ms<60000;ms+=1000*period) {
            assert(r.defer() && !r.inspect(ms));
            for(int i=0;i<slots;i++) b.put(ms+unsigned(i),Recorder::pending_capacity);
        }
        assert(b.n==slots*60/period && !b.lost && r.inspect(60000));
        r.capacity(60000,true,3*journal_floor);
        int64_t recovery=60000;
        unsigned failed=0,stored=0;
        for(unsigned i=0;i<b.n;i++) {
            if(r.inspect(recovery)) r.capacity(recovery,true,3*journal_floor);
            assert(!r.defer() && b.item[i]==(i/slots)*1000*period+i%slots);
            if(i==10) {
                r.written(recovery,false);++failed;
                assert(r.defer() && !r.inspect(recovery+59999));
                recovery+=60000;
                continue;
            }
            r.written(recovery,true);++stored;
        }
        assert(stored+failed==b.n && failed==1);
    }
    unsigned limits[]={32,Recorder::pending_capacity};
    for(auto limit:limits) {
        Recorder r;
        r.capacity(0,true,0);
        Backlog b{};
        for(unsigned i=0;i<720;i++) {
            assert(r.defer());
            b.put(i,limit);
        }
        assert(b.lost==720-limit && b.n==limit);
        r.capacity(60000,false,0);
        assert(r.defer());
        r.capacity(120000,true,3*journal_floor);
        assert(!r.defer());
        for(unsigned i=0;i<limit;i++) assert(b.item[i]==i);
    }
    puts("PASS: 480/48 unattempted windows survive cooldown, failed item not replayed, bounded overflow without forced dequeue");
}
static void audit_appointment_retry() {
    const char *path="HC7LOG/DECISION.BIN";
    Config cfg=defaults();
    cfg.rules[0].enabled=true;cfg.rules[0].mask=1;
    cfg.commands[0]={1,100,10};cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_closed};
    int8_t levels[2]={0,-1};
    Result before{},after{};
    before.state[0]=after.state[0]=Decision::interlock;
    after.missed_now=1;
    for(int fault=0;fault<3;++fault) {
        AuditWriter writer;
        DecisionLog ring{};
        PastDecisions past{};
        LogItem next{};
        assert(writer.recover(".",past,0));
        ring.record(cfg,before,after,levels,5000);
        assert(writer.take(ring,next,true) && writer.append(next,5000));
        assert(writer.take(ring,next,true) && writer.append(next,5001));
        ring.record(cfg,before,after,levels,60000);
        for(int i=0;i<=fault;++i) {
            int now=(1+i)*60000;
            assert(!rename(path,"stowed.bin"));
            assert(writer.take(ring,next,true) && next.result==Decision::interlock && next.ms==60000);
            assert(!writer.append(next,now) && writer.lost()==1);
            assert(writer.accounted()==2);
            assert(!rename("stowed.bin",path));
            assert(writer.recover(".",past,now+60000) && writer.lost()==1);
        }
        assert(writer.take(ring,next,true) && next.ms==60000 && next.cause(0)==1);
        if(fault==2) {
            assert(!writer.append(next,250000,[](){return false;}) && writer.lost()==1);
            assert(writer.recover(".",past,310000));
        } else assert(writer.append(next,250000));
        assert(writer.lost()==0 && writer.take(ring,next,true) && next.result==Decision::skipped);
        assert(writer.append(next,320000) && !writer.take(ring,next,true));
        AuditFile check;
        assert(check.load(".",past) && past.history.used==4 && !past.damaged);
        assert(past.history.at(1).ms==60000 && past.history.at(1).cause(0)==1);
        assert(past.history.at(0).ms==60000 && past.history.at(0).result==Decision::skipped);
        auto bad=next;bad.plan=0;ring.add(bad);ring.add(next);
        assert(writer.take(ring,next,true) && !writer.append(next,330000) && writer.lost()==1);
        assert(writer.ready() && writer.take(ring,next,true) && writer.append(next,330100));
        assert(check.load(".",past) && past.history.used==5 && !past.damaged);
        LogItem locked{};
        locked.ms=70000;locked.plan=1;locked.mask=1;
        locked.result=Decision::stopped;locked.pause=Pause::configuration;
        assert(check.append(locked));
        BootAudit boot{};
        assert(check.load(".",past,&boot) && past.history.used==6 && !past.damaged);
        assert(past.history.at(0).pause==Pause::configuration);
        boot.models=~0u;
        assert(boot.refresh(past) && !past.damaged && past.history.at(0).pause==Pause::configuration);
        auto file=fopen(path,"rb+");
        unsigned char bytes[512];
        assert(file && !fseek(file,6*512,SEEK_SET) && fread(bytes,1,512,file)==512);
        assert(bytes[38]==unsigned(Pause::unreadable) && !memcmp(bytes+232,"HCSTOP01",8));
        bytes[232]^=1;
        assert(!fseek(file,6*512,SEEK_SET) && fwrite(bytes,1,512,file)==512 && fclose(file)==0);
        assert(check.load(".",past) && past.damaged && past.history.used==5);
        assert(remove(path)==0);
    }
    puts("PASS audit: missing cause retried before skip, repeated outage, lost acknowledgement and malformed item");
}
static void audit_recovery() {
    AuditWriter writer;
    PastDecisions old{};
    const char *path="HC7LOG/DECISION.BIN";
    LogItem item{1000,Decision::interlock,1,1,{1,-1},false,Pause::active,Load::pump,0,0,1},next{};
    DecisionLog ring{};
    assert(writer.due(0) && writer.first());
    assert(writer.recover(".",old,0) && !writer.first());
    ring.add(item);
    assert(!writer.take(ring,next,false));
    assert(writer.take(ring,next,true) && writer.append(next,1));
    assert(!rename(path,"offline.bin"));
    item.ms=2000;ring.add(item);
    assert(writer.take(ring,next,true) && !writer.append(next,1000));
    assert(writer.lost()==1 && !writer.due(60999));
    for(int i=3;i<=32;i++) {
        item.ms=i*1000;ring.add(item);
        assert(!writer.take(ring,next,true));
    }
    assert(writer.lost()==1 && writer.due(61000));
    assert(!writer.recover(".",old,61000));
    assert(!rename("offline.bin",path));
    assert(writer.recover(".",old,121000) && writer.lost()==1);
    assert(!writer.take(ring,next,false)); // Still cannot write during archive backpressure.
    assert(writer.take(ring,next,true) && next.ms==2000 && writer.append(next,121001));
    assert(!writer.lost());
    for(int i=3;i<=32;i++) {
        assert(writer.take(ring,next,true) && next.ms==i*1000 && writer.append(next,121000+i));
    }
    assert(!writer.take(ring,next,true));
    item.ms=33000;ring.add(item);
    assert(writer.take(ring,next,true) && !writer.append(next,122000,[](){return false;}));
    assert(!writer.ready() && writer.lost()==1);
    assert(writer.recover(".",old,182000) && writer.lost()==0);
    item.ms=34000;ring.add(item);
    assert(writer.take(ring,next,true) && writer.append(next,183000));
    AuditFile check;
    assert(check.load(".",old) && old.history.at(0).ms==34000 && old.history.at(1).ms==33000 && old.history.at(2).ms==32000);
    assert(old.history.at(0).batch==1 && old.history.at(1).batch==1);
    for(int i=35;i<=74;i++) {
        item.ms=1000*i;ring.add(item);
        assert(!writer.take(ring,next,false));
    }
    assert(writer.lost()==10);
    assert(writer.take(ring,next,true) && next.ms==45000);
    assert(!rename(path,"known.bin"));
    AuditFile swapped;
    assert(swapped.load(".",old));
    for(int i=0;i<33;i++) {item.ms=91000+i;assert(swapped.append(item));}
    assert(!writer.append(next,184000));
    assert(!writer.recover(".",old,244000));
    assert(check.load(".",old) && old.history.at(0).ms==91032);
    assert(!rename(path,"other.bin") && !rename("known.bin",path));
    assert(writer.recover(".",old,304000) && writer.lost()==11);
    assert(writer.take(ring,next,true) && next.ms==45000 && writer.append(next,304000));
    assert(writer.lost()==10);
    assert(writer.take(ring,next,true) && next.ms==46000 && writer.append(next,304001));
    assert(check.load(".",old) && old.history.at(0).ms==46000 && old.history.at(1).ms==45000 && old.history.at(2).ms==34000);
    auto flip=[&](long at) {
        auto f=fopen(path,"rb+");
        assert(f && !fseek(f,at,SEEK_SET));
        int x=fgetc(f);assert(x>=0 && !fseek(f,at,SEEK_SET));
        assert(fputc(x^1,f)>=0 && !fclose(f));
    };
    // Confirmed tail is entry 36, stored at offset 36*512.
    flip(36*512+69);
    assert(writer.take(ring,next,true) && next.ms==47000 && !writer.append(next,304002));
    assert(!writer.recover(".",old,364002));
    flip(36*512+69);
    assert(writer.recover(".",old,424002));
    assert(check.load(".",old));
    assert(check.append(item));
    // Same prefix but a different, newer successor. Must not overwrite it.
    assert(writer.take(ring,next,true) && next.ms==47000 && !writer.append(next,424003));
    assert(!writer.recover(".",old,484003));
    assert(check.load(".",old) && old.history.at(0).ms==91032 && old.history.at(0).batch==2);
    assert(!remove(path));
    puts("PASS audit writer: restored 30, same batch, lost acknowledgement, overflow count, wrong/corrupt tail and newer successor");
}

static void window_checks() {
    Snapshot s{};s.sensor={Protocol::ph,9,1,0,3,10};s.end_ms=10000;
    Sample x{};x.status=Status::valid;x.values[0]=6;s.window.add(x,1);
    auto one=s;
    x.values[0]=8;s.window.add(x,1);
    Journal writer;
    unsigned errors=0;
    auto refuse=[&](Snapshot sample,const char *why) {
        auto result=writer.try_append("badinput",19,sample,123000,TimeBasis::manual);
        if(result!=AppendResult::invalid) {++errors;printf("HCW accepted %s\n",why);}
    };
    auto bad=s;bad.index=32;refuse(bad,"slot 32 aliases 0");
    bad=s;bad.index=-1;refuse(bad,"negative slot");
    bad=s;bad.sensor.address=0;refuse(bad,"broadcast sensor");
    bad=s;bad.sensor.period_s=0;refuse(bad,"period 0");
    bad=s;bad.sensor.selected=0;refuse(bad,"no selected field");
    bad=s;bad.window.sum[0]=20;refuse(bad,"mean 10 exceeds max 8");
    bad=s;bad.window.last[0]=5;refuse(bad,"last 5 below min 6");
    bad=one;bad.window.high[0]=8;refuse(bad,"single with disparate extrema");
    bad=s;bad.window.last[0]=NAN;refuse(bad,"NaN");
    bad=s;bad.window.errors=UINT32_MAX;refuse(bad,"overflowing observation count");
    bad=s;bad.window.alarm.tracked=true;refuse(bad,"pH status count below valid readings");
    auto out=fopen("ranges/HC7LOG/00000001.HC7","wb");assert(out);
    auto save=[&](const Entry &e){assert(fwrite(&e,1,sizeof e,out)==sizeof e);};
    for(int version=0;version<2;version++) {
        auto origin=version?TimeBasis::manual:TimeBasis::legacy;
        auto original=encode_entry({21,123000,s,origin});
        save(original);
        for(int i=0;i<3;i++) {
            auto changed=original;
            if(i==2) changed.bytes[32]=1;
            else {
                float v=i?5:10;
                memcpy(changed.bytes+(i?52:40),&v,4);
            }
            uint32_t stamp=checksum(changed.bytes,124);
            memcpy(changed.bytes+124,&stamp,4);
            save(changed);
        }
    }
    assert(!fclose(out));
    Report report{};uint64_t lines=0;
    auto send=[](const char *,size_t,void *){return true;};
    assert(csv("ranges",{},send,nullptr,report,nullptr,&lines));
    printf("HCW accepted %u invalid writes. CSV %u records, %u quarantined, %llu rows\n",
           errors,report.records,report.corrupt,(unsigned long long)lines);fflush(stdout);
    assert(!errors && report.records==2 && report.corrupt==6 && lines==2);
    auto file=copy_csv("ranges",{},33);
    assert(file.state==FileState::done && file.rows==2 && file.report.records==2 && file.report.corrupt==6);
    static Accumulator bins;static Trend result;
    Query q{};q.n=1;q.keys[0]={9,Protocol::ph,0};
    q.range={100000,160000};q.step=10000;
    const float wanted[]={7,6,8,8};
    for(int i=0;i<4;i++) {
        q.mode=Statistic(i);
        assert(read_trend("ranges",q,result,bins) && result.report.corrupt==6 &&
               result.report.records==2 && result.stats[0].count==4 &&
               result.low[0]==wanted[i] && result.high[0]==wanted[i]);
    }
    const float limits[]={0.f,-0.f,-0x1.fffffep127f,0x1.fffffep127f,0x1p-126f,-0x1p-126f};
    for(float value:limits) {
        auto probe=one;probe.index=slots-1;probe.window={};x.values[0]=value;
        for(int j=0;j<3;j++) probe.window.add(x,1);
        Stored got{};
        assert(decode_entry(encode_entry({3,123000,probe,TimeBasis::network}),got));
        assert(got.snap.window.last[0]==value && got.snap.window.sum[0]==3.0*value);
    }
    puts("PASS: HCW1/2 contradictory values excluded from streamed CSV, local copy and four trend modes");
}
static PanelTrend lcd_pair[2];
void journal_tests() {
    window_checks();
    pending_windows();
    cutover_tests();
    {
        Download d{};
        auto parse=[&](const char *s){char q[128];assert(strlen(s)<sizeof q);strcpy(q,s);return d.parse(q);};
        assert(parse("") && !d.id && parse("from=&to=") && !d.id);
        assert(d.format==CsvFormat::legacy);
        assert(parse("format=2&from=2026-10-01&to=2026-10-02&offset=-720&source=ffffffffffffffff0123456789abcdef&watch=1&job=feffeedd00112233"));
        assert(d.bound() && d.session==UINT32_MAX && d.epoch==UINT32_MAX);
        assert(!parse("format=2&watch=1&job=feffeedd00112233"));
        assert(!parse("format=2&source=fffffffffffffff&watch=1&job=feffeedd00112233"));
        assert(!parse("format=2&source=fffffffffffffffff&watch=1&job=feffeedd00112233"));
        assert(!parse("source=ffffffffffffffff&watch=1&job=feffeedd00112233"));
        assert(!parse("format=2&source=ffffffffffffffff"));
        assert(d.format==CsvFormat::source && d.interactive && d.span.until_ms-d.span.from_ms==172800000);
        const char *invalid_format[]={"format=","format=0","format=3","format=02","format=2&","format=2&&from=",
                                      "format=2&format=1","format=2x","from=&format=2&format=2","format=2&watch=1"};
        for(auto bad:invalid_format)
            assert(!parse(bad) && d.format==CsvFormat::source);
        assert(parse("from=&format=1&to=") && d.format==CsvFormat::legacy);
        assert(parse("to=&format=2") && d.format==CsvFormat::source);
        assert(parse("") && d.format==CsvFormat::legacy);
        assert(parse("from=2026-10-01&to=2026-10-02&offset=480&job=feffeedd00112233"));
        assert(d.id==0xfeffeedd00112233ULL && d.span.until_ms-d.span.from_ms==172800000);
        assert(!d.interactive);
        auto range=d.span;
        assert(parse("from=2026-10-01&to=2026-10-02&offset=480&watch=1&job=feffeedd00112233"));
        assert(d.interactive && d.span.from_ms==range.from_ms && d.span.until_ms==range.until_ms);
        assert(!parse("to=&watch=1") && !parse("to=&watch=0&job=feffeedd00112233"));
        assert(!parse("to=&watch=1&watch=1&job=feffeedd00112233"));
        assert(parse("job=feffeedd00112233") && !d.interactive);
        assert(parse("watch=1&job=feffeedd00112233") && d.interactive && !d.span.from_ms && !d.span.until_ms);
        assert(!parse("&watch=1&job=feffeedd00112233") && !parse("watch=1&watch=1&job=feffeedd00112233"));
        const char *invalid_jobs[]={"job=","job=0000000000000000","job=123456789012345g","job=12345678901234567",
            "job=1234567890123456&to=","to=&&job=1234567890123456","&job=1234567890123456",
            "from=2026-02-30&job=1234567890123456","job=1234567890123456&job=1234567890123456"};
        for(auto bad:invalid_jobs) assert(!parse(bad));
        assert(parse("job=ffffffffffffffff") && d.id==UINT64_MAX);
        Downloads log{};
        assert(log.begin(d.id,true) && !log.begin(d.id,true));
        for(int i=1;i<=7;i++) assert(!log.begin(i,false));
        assert(log.find(1).state==Delivery::unknown && log.find(7).state==Delivery::busy);
        log.finish(7,true,{99,5,1,0,0,0});
        assert(log.find(d.id).state==Delivery::sending);
        log.finish(d.id,true,{31,4,7,0,0,0},112);
        char json[160]{};
        assert(log.find(d.id).json(json) &&
               !strcmp(json,R"({"state":"sent","windows":31,"corrupt":4,"undated":7,"lines":112})"));
        assert(!log.begin(d.id,true) && log.begin(8,true));
        log.finish(8,false,{133,4,7,0,0,0});
        assert(log.find(8).state==Delivery::failed && !log.find(8).windows);
        log={};
        assert(log.find(d.id).state==Delivery::unknown && log.begin(d.id,true));
        puts("PASS: bounded download receipts, strict job and range parsing, busy, revoke and send failure");
    }
    auto plan=defaults();auto writable=Media::writable;
    assert(headroom(plan,writable,export_floor,0).days==-1);
    plan.sensors[0]={Protocol::ph,9,3,0,3,10};
    auto per=daily_bytes(plan);
    auto week=journal_floor+7*per;
    assert(headroom(plan,writable,week,0).days==7 && !headroom(plan,writable,week,0).warn());
    assert(headroom(plan,writable,week,1).days==6 && headroom(plan,writable,week,1).warn());
    assert(headroom(plan,writable,journal_floor,0).days==0);
    assert(headroom(plan,writable,export_floor,1).copy_low && !headroom(plan,writable,export_floor,0).copy_low);
    assert(headroom(plan,writable,UINT64_MAX,1).days==INT32_MAX);
    assert(headroom(plan,writable,0,0).days==-1 && headroom(plan,writable,1,2).days==-1);
    const Media bad_media[]={Media::full,Media::missing,Media::write_error,Media::inaccessible,Media::starting};
    for(auto m:bad_media)
        assert(headroom(plan,m,week,1).days==-1);
    puts("PASS: forecast threshold, media priority, copy floor, empty schedule and invalid capacity");
    Recorder writer;
    assert(writer.inspect(0) && !writer.permitted());
    writer.capacity(0,true,512000);
    assert(writer.state()==Media::full && readable(writer.state()) && !writer.permitted());
    assert(!writer.inspect(59999) && writer.inspect(60000));
    writer.capacity(60000,true,10000000);
    for(int i=0;i<128;i++) {assert(writer.permitted());writer.written(60100,true);}
    assert(writer.inspect(60101) && !writer.permitted());
    writer.capacity(60102,true,1000000*10);
    writer.written(60103,false);
    assert(!writer.permitted() && !writer.inspect(120102) && writer.inspect(120103));
    writer.capacity(120103,true,10000000);
    assert(writer.state()==Media::write_error && writer.permitted());
    writer.written(120104,true);
    assert(writer.state()==Media::writable);
    writer.capacity(120105,false,0);
    assert(!readable(writer.state()) && !writer.permitted());
    puts("PASS: SD reserve, read-only download, retry backoff and successful new write");
    Snapshot sample{};
    sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};
    s.status=Status::valid;s.values[0]=6;s.values[1]=-50;sample.window.add(s,3);
    s.values[0]=8;s.values[1]=30;sample.window.add(s,3);
    Entry entry=encode_entry({17,0,sample});
    Stored stored{};
    assert(decode_entry(entry,stored));
    assert(stored.basis==TimeBasis::unsynced);
    auto basis_sample=sample; basis_sample.index=7;
    assert(decode_entry(encode_entry({17,1766400000000LL,basis_sample,TimeBasis::manual}),stored));
    assert(stored.basis==TimeBasis::manual && stored.snap.index==7);
    assert(!decode_entry(encode_entry({17,0,sample,TimeBasis::estimated}),stored));
    assert(!decode_entry(encode_entry({17,1766400000000LL,sample,TimeBasis::unsynced}),stored));
    assert(!decode_entry(encode_entry({17,1,sample,TimeBasis(6)}),stored));
    assert(decode_entry(entry,stored));
    assert(stored.session==17 && stored.epoch_ms==0 && stored.snap.window.good==2);
    assert(stored.snap.window.low[1]==-50 && stored.snap.window.sum[1]==-20);
    for(int i=0;i<128;i++){
        entry.bytes[i]^=2;
        assert(!decode_entry(entry,stored));
        entry.bytes[i]^=2;
    }
    for(int i=0;i<128;i++){
        Entry cut{};
        memcpy(cut.bytes,entry.bytes,i);
        assert(!decode_entry(cut,stored));
    }
    {
        assert(!stored.snap.window.alarm.tracked && sizeof(Entry)==128);
        Snapshot event=sample;
        auto &a=event.window.alarm;
        a={2,1,0,516,true,true};
        Entry ext=encode_entry({7,1766400000000LL,event,TimeBasis::network});
        assert(!memcmp(ext.bytes+88,"A701",4));
        Stored recovered{};
        assert(decode_entry(ext,recovered));
        auto &v=recovered.snap.window;
        assert(v.alarm.rows()==2 && v.alarm.last_nonzero==516 && !v.alarm.last && v.alarm.known);
        assert(v.sum[0]==14 && v.low[1]==-50 && v.high[1]==30);
        auto refresh=[](Entry &e){
            auto sum=checksum(e.bytes,124);
            for(int k=0;k<4;k++) e.bytes[124+k]=uint8_t(sum>>(k*8));
        };
        auto old=ext;memset(old.bytes+88,0,32);refresh(old);
        assert(decode_entry(old,recovered) && !v.alarm.rows() && v.sum[0]==14);
        const int offsets[]={88,91,92,96,100,102,104,105,119};
        for(int at:offsets) {
            auto bad=ext;
            bad.bytes[at]^=at==102?0x04:at==104?1:0x80;
            if(at==102) bad.bytes[103]=0;
            refresh(bad);
            assert(!decode_entry(bad,recovered));
        }
        auto cut=ext;memset(cut.bytes+116,0,12);
        assert(!decode_entry(cut,recovered));
        event.window={};event.window.errors=3;
        a={0,0,0,0,false,true};
        assert(decode_entry(encode_entry({7,0,event,TimeBasis::unsynced}),recovered) && !v.alarm.known && v.alarm.rows()==1);
        a={1,1,0,65535,false,true};
        assert(decode_entry(encode_entry({7,0,event,TimeBasis::unsynced}),recovered) && !v.alarm.known && v.alarm.last_nonzero==65535);
        // One old record, a transient and a trailing timeout on the same card.
        Journal alarms;
        assert(alarms.append("mixed",7,sample,0));
        assert(decode_entry(ext,recovered));
        assert(alarms.append("mixed",7,recovered.snap,recovered.epoch_ms,TimeBasis::network));
        assert(alarms.append("mixed",7,event,0));
        FILE *wire=fopen("mixed/stream.csv","wb");assert(wire);
        Report report{};
        uint64_t lines=123;
        assert(csv("mixed",{},[](const char *p,size_t n,void *ctx){
            return fwrite(p,1,n,static_cast<FILE*>(ctx))==n;
        },wire,report,nullptr,&lines) && !fclose(wire) && lines==10);
        assert(report.records==3 && !report.corrupt && report.undated==2);
        assert(copy_csv("mixed",{},9,nullptr,3).state==FileState::failed);
        auto files=copy_csv("mixed",{},9,nullptr,4);
        assert(files.state==FileState::done && files.parts==3 && files.rows==10);
        event.sensor={Protocol::ec,10,31,0,3,10};
        // A fifth reading cannot change just the last column of a one-sample window.
        event.window={};event.window.add(s,31);event.window.last[4]=5.25f;
        assert(!decode_entry(encode_entry({7,0,event,TimeBasis::unsynced}),recovered));
        auto ec=s;ec.values[4]=5.25f;
        event.window={};event.window.add(ec,31);
        assert(decode_entry(encode_entry({7,0,event,TimeBasis::unsynced}),recovered) && !v.alarm.tracked &&
               v.last[4]==5.25f && v.low[4]==5.25f && v.high[4]==5.25f && v.sum[4]==5.25);
        puts("PASS: old pH, alarm extension, silent window, corrupt fields despite valid checksum, EC slots preserved");
    }
    Journal log;
    assert(log.append(".",17,sample,0));
    FILE *f=fopen("HC7LOG/00000001.HC7","ab");
    assert(f && fwrite("HCW",1,3,f)==3 && fclose(f)==0);
    Journal after_reset;
    assert(after_reset.append(".",18,sample,1766400000000LL));
    f=fopen("HC7LOG/00000002.HC7","rb");
    assert(f && fread(&entry,sizeof(entry),1,f)==1 && fclose(f)==0);
    assert(decode_entry(entry,stored) && stored.session==18 && stored.epoch_ms==1766400000000LL);
    assert(rename("HC7LOG/00000002.HC7","HC7LOG/00000005.HC7")==0);
    Journal after_gap;
    sample.window.start_ms=9340;
    assert(after_gap.append(".",19,sample,0));
    f=fopen("HC7LOG/00000005.HC7","rb");
    assert(f && fseek(f,sizeof(entry),SEEK_SET)==0 && fread(&entry,sizeof(entry),1,f)==1 && fclose(f)==0);
    assert(decode_entry(entry,stored) && stored.session==19 && stored.snap.window.start_ms==9340);
    int64_t date=0;
    Span dates{};
    assert(csv_range("from=2024-02-29&to=2024-02-29&offset=480",dates));
    int64_t feb=0;assert(date_utc("2024-02-29",feb));
    assert(dates.from_ms==feb-8*3600000 && dates.until_ms==feb+16*3600000);
    assert(csv_range("offset=-210&from=2024-02-29",dates) && dates.from_ms==feb+210*60000 && !dates.until_ms);
    assert(!csv_range("offset=845",dates) && !csv_range("offset=-735",dates) && !csv_range("offset=171",dates));
    assert(!csv_range("offset=0&offset=480",dates) && !csv_range("offset=-",dates) && !csv_range("offset=0&",dates));
    puts("PASS: local export dates include leap day, fractional offsets, duplicate/invalid input rejected");
    assert(csv_range("to=2024-02-29&from=2024-02-29",dates) && dates.until_ms-dates.from_ms==86400000LL);
    assert(csv_range("from=2025-01-01",dates) && dates.from_ms && !dates.until_ms);
    assert(!csv_range("from=2025-01-01&from=",dates) && dates.from_ms);
    assert(!csv_range("from=&to=2024-02-30",dates) && !csv_range("form=2024-01-01",dates));
    assert(!csv_range("from=2025-01-01&to=2024-01-01",dates) && !csv_range("to=&",dates));
    assert(csv_range("from=&to=",dates) && !dates.from_ms && !dates.until_ms && csv_range("",dates));
    puts("PASS: CSV range rejects unknown or duplicate fields without silent fallback to all data");
    assert(!date_utc("2025-02-29",date) && !date_utc("2026-04-31",date));
    assert(date_utc("2024-02-29",date) && date==1709164800000LL);
    assert(!minute_utc("2025-02-29 03:00",date) && !minute_utc("2025-12-22 24:00",date));
    assert(minute_utc("2025-12-22 00:01",date) && date==1766361660000LL);
    assert(date_utc("2025-12-22",date) && date==1766361600000LL);
    char data[4096]{};
    auto sink=[](const char *s,size_t n,void *p) {
        auto dst=static_cast<char*>(p);
        if(strlen(dst)+n>=4096) return false;
        strncat(dst,s,n);return true;
    };
    Report report{};
    {
        Span leap{};
        assert(csv_range("from=2024-02-29&to=2024-02-29&offset=480",leap));
        Journal edge;
        const int64_t ticks[]={0,leap.from_ms-1,leap.from_ms,leap.until_ms-1,leap.until_ms};
        for(int i=0;i<5;i++) assert(edge.append("leap",0xE0+i,sample,ticks[i]));
        assert(csv("leap",leap,sink,data,report));
        assert(report.records==2 && report.undated==1 && !report.corrupt);
        assert(strstr(data,"2024-02-28T16:00:00Z,000000E2,"));
        assert(strstr(data,"2024-02-29T15:59:59.999Z,000000E3,"));
        auto saved=copy_csv("leap",leap,88);
        assert(saved.state==FileState::done && saved.report.records==2);
        char name[256],bytes[4096]{};
        snprintf(name,sizeof(name),"leap/%s",saved.name);
        FILE *in=fopen(name,"rb");
        assert(in && fread(bytes,1,sizeof(bytes),in)==strlen(data) && !fclose(in));
        assert(!strcmp(bytes,data));
        data[0]=0;
        puts("PASS: UTC+08 leap day, both millisecond boundaries, local CSV equals streamed bytes");
    }
    assert(csv(".",{},sink,data,report));
    assert(report.records==3 && report.corrupt==1 && report.undated==2);
    assert(strstr(data,"measurement,,2,0,7,6,8,8") && strstr(data,"2025-12-22"));
    data[0]=0;
    assert(csv(".",{date,date+86400000},sink,data,report));
    assert(report.records==1 && report.undated==2 && !strstr(data,"00000011"));
    assert(!visit(".",{},[](const Stored &,void*){return false;},nullptr,report));
    assert(!visit(".",{date,date},[](const Stored &,void*){return true;},nullptr,report));
    auto result=copy_csv(".",{},123);
    assert(result.state==FileState::done && result.report.records==3);
    assert(copy_csv(".",{},123).state==FileState::failed);
    FILE *copy=fopen(result.name,"rb");assert(copy);
    assert(fread(data,1,sizeof(data)-1,copy)>100 && fclose(copy)==0);
    assert(strstr(data,"window_end_utc") && result.parts==1 && result.rows==6 && !result.residue);
    {
        auto split=copy_csv(".",{},125,nullptr,3);
        assert(split.state==FileState::done && split.parts==3 && !strcmp(split.name,"0000007D"));
        assert(copy_csv(".",{},125).state==FileState::failed);
        char joined[4096]{};
        for(unsigned i=1;i<=split.parts;i++) {
            char path[96],part[4096]{};
            snprintf(path,sizeof(path),"%s/%08u.CSV",split.name,i);
            FILE *piece=fopen(path,"rb");assert(piece);
            assert(fread(part,1,sizeof(part)-1,piece)>100 && !fclose(piece));
            auto body=strchr(part,'\n');assert(body && !memcmp(part,data,body+1-part));
            strcat(joined,i==1?part:body+1);
        }
        assert(!strcmp(joined,data));
        static unsigned checks;
        auto space=copy_csv(".",{},126,[](){return ++checks==1?CopySpace::ready:CopySpace::low;},3);
        assert(checks==2 && space.state==FileState::low_space && !space.parts);
        assert(copy_csv(".",{},126,nullptr,3).state==FileState::done);
        assert(copy_csv(".",{},127,nullptr,1).state==FileState::failed);
        assert(copy_csv(".",{},127,nullptr,6).parts==1);
        static CopyControl job;job.reset();
        auto interrupted=copy_csv(".",{},128,nullptr,3,&job,[](){
            CopyStatus current{};current.state=FileState::writing;
            return job.snapshot(current).rows && job.claim(CopyControl::stop);
        });
        assert(interrupted.state==FileState::cancelled && !interrupted.parts && !interrupted.residue && job.stopped());
        assert(!job.claim(CopyControl::publish));
        job.reset();
        auto retried=copy_csv(".",{},128,nullptr,3,&job);
        assert(retried.state==FileState::done && retried.parts==3 && !job.claim(CopyControl::stop));
        puts("PASS: cancellation during local copy leaves no published set and cannot race final commit");
        puts("PASS: multi-file CSV with complete windows matches single file, collision, boundary and low space retry");
    }
    assert(interval(hour_ms,day_ms)==10000 && interval(hour_ms,hour_ms)==10000);
    assert(interval(7*day_ms,60000)==hour_ms);
    assert(interval(179*day_ms,60000)==hour_ms && interval(180*day_ms,hour_ms)==day_ms);
    assert(interval(90*day_ms,day_ms)==day_ms && interval(1096*day_ms)==day_ms);
    Query short_window{};
    short_window.range={100000,125000};short_window.step=10000;
    assert(Projection::offset_ms(short_window,2)==22500 && Projection::column(short_window,2,100)==90);
    assert(axis::bucket(25000,10000,79,100)==1 && axis::bucket(25000,10000,80,100)==2);
    assert(axis::bucket(30000,10000,100,100)==2 && axis::bucket(30000,10000,-1,100)==0);
    assert(axis::center(30001,10000,3)==30000 && axis::center(30000,10000,3)==-1);
    auto zoom=axis::transform({3600000,10000000},800,200,600,200,400);
    assert(zoom.span==1800000 && zoom.end==7750000);
    assert(axis::transform(zoom,800,600,200,400,200).end==10000000);
    assert(axis::transform(zoom,800,0,0,100,0).span==zoom.span);
    static Accumulator work;static Trend t;
    Query q{};
    q.n=1;q.keys[0]={12,Protocol::ph,0};
    q.range={date,date+day_ms};q.step=hour_ms;
    assert(read_trend(".",q,t,work) && t.any && t.size==24 && t.low[0]==7 && isnan(t.values[0][0]));
    {
        float bins_out[24]{};
        ChartRequest ask{&t,45,Contents::summary,1,{0}};
        ChartCapture capture{};
        capture.values=bins_out;capture.capacity=23;
        assert(!capture.freeze(ask));
        capture.capacity=24;
        // Values that would wrap to valid 16-bit counts must be rejected
        // before copying a single cell into the export buffer.
        const int deltas[]={-65536,65536};
        for(int delta:deltas) {
            t.size=24+delta;
            assert(!ChartCapture::samples(ask) && !capture.freeze(ask) && !capture.ticket);
            t.size=24;
            ask.n=1+delta;
            assert(!ChartCapture::samples(ask) && !capture.freeze(ask) && !capture.ticket);
            ask.n=1;
            assert(bins_out[0]==0);
        }
        const auto good_stride=t.values.stride;
        const int invalid_strides[]={-1,1,23,bins+1,INT32_MAX};
        for(int invalid:invalid_strides) {
            t.values.stride=invalid;
            assert(!capture.freeze(ask) && !capture.ticket);
            for(float cell:bins_out)assert(cell==0);
        }
        t.values.stride=good_stride;
        assert(ChartCapture::samples(ask)==24 && capture.freeze(ask));
        assert(!capture.valid({date+1,date+day_ms}));
        float previous=t.values[0][0];t.values[0][0]=123;
        assert(isnan(bins_out[0]));
        auto status=copy_csv(".",q.range,0xB101,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::done && status.parts==3 && status.rows==24 && status.ticket==45);
        t.values[0][0]=previous;
        ask.content=Contents::period;
        capture.values=nullptr;capture.capacity=0;
        assert(!ChartCapture::samples(ask) && capture.freeze(ask) && capture.whole[0]==7);
        status=copy_csv(".",q.range,0xB102,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::done && status.rows==1 && status.content==Contents::period);
        ask.content=Contents::selected;
        assert(!ChartCapture::samples(ask) && capture.freeze(ask));
        auto expected=capture.source[0];
        assert(expected.count);
        status=copy_csv(".",q.range,0xB103,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::done && status.rows==expected.count);
        ++capture.source[0].count;
        status=copy_csv(".",q.range,0xB104,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::failed && status.empty && !status.residue && !status.rows);
        capture.source[0]=expected;++capture.source[0].sequence;
        status=copy_csv(".",q.range,0xB104,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::failed && status.empty && !status.residue && !status.rows);
        capture.source[0]=expected;capture.keys[0].address=244;
        status=copy_csv(".",q.range,0xB104,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::failed && status.empty && !status.residue);
        assert(capture.freeze(ask));
        CopyControl ctl{};ctl.reset();assert(ctl.claim(CopyControl::stop));
        status=copy_csv(".",q.range,0xB104,nullptr,10,&ctl,nullptr,&capture);
        assert(status.state==FileState::cancelled && !status.residue);
        status=copy_csv(".",q.range,0xB104,nullptr,10,nullptr,nullptr,&capture);
        assert(status.state==FileState::done && status.rows==expected.count);
        ask.series[0]=1;assert(!capture.freeze(ask));
        printf("PASS: CSV frozen bins, whole, selected, changed set, cancellation; capture=%zu, bins=%zu\n",
               sizeof(ChartCapture),sizeof(bins_out));
    }
    Config web=defaults();web.sensors[0]=sample.sensor;
    Query request{};
    assert(!single_query(web,date,"12","missing","1",request));
    assert(!single_query(web,date,"12","measurement","1.5",request));
    assert(!single_query(web,date,"12","measurement","26281",request));
    assert(!single_query(web,date,"13","measurement","1",request));
    assert(single_query(web,date,"12","measurement","1",request,"2"));
    auto queried=request.keys[0];
    assert(point_selected(web,queried));
    auto changed=web;
    changed.sensors[0].protocol=Protocol::ec;
    assert(!point_selected(changed,queried));
    changed=web;changed.sensors[0].selected=0;
    assert(!point_selected(changed,queried));
    changed=web;changed.sensors[0].address=24;
    assert(!point_selected(changed,queried));
    assert(!single_query(web,date,"12","measurement","1",request,"1"));
    assert(!single_query(web,date,"12","measurement","1",request,"2x"));
    assert(!single_query(web,date,"12","measurement","1",request,""));
    assert(!single_query(web,date,"12","measurement","1",request,"258"));
    assert(!single_query(web,date,"12","current_output","1",request));
    assert(single_query(web,date,"12","measurement","4320",request) && request.step==day_ms);
    assert(single_query(web,date,"12","measurement","168",request) && request.step==hour_ms);
    assert(single_query(web,date,"12","measurement","3",request) && request.step==30000);
    assert(!single_json(t,[](const char*,size_t,void*){return false;},nullptr));
    data[0]=0;
    assert(single_json(t,sink,data));
    assert(strstr(data,R"("protocol":2,"metric":"measurement","unit":"")"));
    assert(strstr(data,R"("metric":"measurement")") && strstr(data,R"("values":[null,)") && strstr(data,",7,"));
    puts("PASS: mobile trend query, correct source, selected metric, span, missing data, stream abort");
    sample.window={};sample.window.start_ms=9000;s.values[0]=10;sample.window.add(s,3);
    assert(after_gap.append(".",20,sample,1766400001000LL,TimeBasis::estimated));
    data[0]=0;assert(csv(".",{},sink,data,report));
    assert(strstr(data,",time_basis") && strstr(data,",unsynced") && strstr(data,",legacy") && strstr(data,",estimated"));
    assert(read_trend(".",q,t,work) && t.low[0]==8);
    assert(t.estimated==1);
    data[0]=0;assert(single_json(t,sink,data) && strstr(data,R"("estimated":1)"));
    {
        static WebHistory phone{};
        static Trend reference{};
        static Accumulator scratch{};
        struct Response {char bytes[32*bins];size_t size;};
        static Response a{},b{};
        auto collect=[](const char *p,size_t n,void *ctx) {
            auto &r=*static_cast<Response*>(ctx);
            if(n>sizeof(r.bytes)-r.size) return false;
            memcpy(r.bytes+r.size,p,n);r.size+=n;return true;
        };
        const char *hours[]={"1","3","12","168","4319","4320","26280","24"};
        auto &r=phone.result;
        for(auto h:hours) {
            Query mobile{};
            assert(single_query(web,date+12*hour_ms,"12","measurement",h,mobile));
            if(!strcmp(h,"12")) mobile.step=10000;
            if(!strcmp(h,"24")) mobile.keys[0].address=247;
            for(int mode=0;mode<4;mode++) {
                mobile.mode=Statistic(mode);
                assert(read_trend(".",mobile,reference,scratch));
                assert(read_trend(".",mobile,r,phone.work));
                assert(r.size==reference.size && r.any==reference.any && r.low[0]==reference.low[0] &&
                       r.high[0]==reference.high[0] && r.estimated==reference.estimated);
                if(!strcmp(h,"12")) assert(r.size==bins && r.any);
                if(!strcmp(h,"24")) assert(!r.any);
                assert(!memcmp(r.values[0],reference.values[0],r.size*sizeof(float)));
                assert(!memcmp(r.stats,reference.stats,sizeof(r.stats)));
                a.size=b.size=0;
                assert(single_json(reference,collect,&a) && single_json(r,collect,&b));
                assert(a.size==b.size && !memcmp(a.bytes,b.bytes,a.size));
            }
        }
        Query invalid=q;invalid.n=2;
        assert(!read_trend(".",invalid,r,phone.work) && !r.ok && !single_json(r,collect,&a));
        assert(!read_trend(".",q,r,phone.work,[]{return true;}) && !r.ok);
        assert(read_trend(".",q,r,phone.work) && r.estimated==1 && r.low[0]==8);
        assert(!single_json(r,[](const char*,size_t,void*){return false;},nullptr));
        assert(t.ok && t.query.n==1 && t.low[0]==8 && t.estimated==1);
        printf("PASS: phone 32 history comparisons, cancel, retry, reject second series, bytes %zu -> %zu\n",
               sizeof(reference)+sizeof(scratch),sizeof(phone));
    }
    q.n=2;q.keys[1]={12,Protocol::ph,1};
    assert(read_trend(".",q,t,work) && t.estimated==1);
    q.n=1;
    static Alternatives alt;
    static Trend multi;
    {
        auto &front=lcd_pair[0],&back=lcd_pair[1];
        static StatisticPage second[StatisticPages::limit];
        unsigned requests=0;
        auto denied=[&](int)->StatisticPage* {++requests;return nullptr;};
        Query mix=q;
        mix.n=max_series;
        for(int i=0;i<max_series;i++) mix.keys[i]={uint8_t(12+max_series-1-i),Protocol::ph,0};
        mix.step=10000;
        auto length=[&](int n){mix.range.until_ms=mix.range.from_ms+n*mix.step;};
        length(1080);
        auto tail=front.cache(mix,denied);
        assert(tail && !requests && !tail->fits(15,1081));
        auto copy=back.cache(mix,denied);
        assert(copy && tail!=copy && !requests);
        // Write every occupied cell, including unused display rows reused
        // for alternatives. Unique markers detect any overlapping strips.
        for(int lines=1;lines<=max_series;lines++){
            int limit=max_series*bins/(4*lines);
            if(limit>bins)limit=bins;
            for(int steps=1;steps<=bins;steps++)assert(tail->fits(lines,steps)==(steps<=limit));
            int lengths[]={1,1080,1081,1095,1440,1441,2160,2161,4320,limit};
            for(int steps:lengths)if(steps<=limit){
                front.values.stride=steps;
                for(int pass=0;pass<2;pass++)for(int s=0;s<4;s++)for(int k=0;k<lines;k++){
                    float *row=s?tail->row(s-1,k,steps,lines):front.values[k];
                    assert(row==front.values.data+(s*lines+k)*steps);
                    for(int j=0;j<steps;j++){
                        float marker=float(1+(s*lines+k)*steps+j);
                        if(!pass)row[j]=marker;else assert(row[j]==marker);
                    }
                }
            }
        }
        auto saved=mix;
        mix.step=day_ms;length(1095);
        for(int lines=11;lines<=14;lines++){
            mix.n=lines;
            assert(front.cache(mix,denied)==tail && !requests);
            assert(read_trend(".",mix,front,work,nullptr,tail) && front.size==1095);
            for(int i=0;i<4;i++){
                mix.mode=Statistic(i);
                assert(front.select(mix.mode) && read_trend(".",mix,multi,work));
                for(int k=0;k<mix.n;k++)assert(!memcmp(front.values[k],multi.values[k],1095*sizeof(float)));
            }
        }
        mix=saved;
        puts("PASS: 64800 capacity cases and disjoint LCD strips, three-year 11-14 sources without allocation");
        assert(read_trend(".",mix,front,work,nullptr,tail));
        assert(front.ok && front.size==1080);
        length(1081);
        assert(!back.cache(mix,denied) && requests==1);
        assert(read_trend(".",mix,back,work) && !back.select(Statistic::minimum));
        length(1);assert(back.cache(mix,denied)==copy && requests==1);
        int successes=0;
        for(int cap=0;cap<StatisticPages::limit;cap++){
            length(4320);
            auto reserve=[&](int i)->StatisticPage*{
                assert(i==successes);
                if(i==cap)return nullptr;
                ++successes;
                return &second[i];
            };
            assert(!back.cache(mix,reserve) && successes==cap);
            assert(read_trend(".",mix,back,work) && !back.select(Statistic::minimum));
            length(cap?1095:1080);
            assert(back.cache(mix,denied)==copy && requests==1);
            assert(read_trend(".",mix,back,work,nullptr,copy) && back.select(Statistic::maximum));
        }
        length(4320);
        auto large=back.cache(mix,[&](int i){assert(i==successes);++successes;return &second[i];});
        assert(large==copy && successes==StatisticPages::limit && requests==1);
        // Independent first-fit oracle. Claim a whole row segment at a
        // time. Ensure no projected or alternate result overlaps another,
        // even where the last page is only partly used.
        StatisticPages proof{back.values.data};
        int fewer[3]={};
        for(int steps=1;steps<=bins;steps++)for(int lines=1;lines<=max_series;lines++){
            assert(copy->fits(lines,steps));
            back.values.stride=steps;
            int part=0,offset=0;
            for(int s=0;s<4;s++)for(int line=0;line<lines;line++){
                auto actual=s?copy->row(s-1,line,steps,lines):back.values[line];
                const int number=s*lines+line;
                if((number+1)*steps<=max_series*bins){
                    assert(actual==back.values.data+number*steps);
                    part=0;offset=0;
                }else{
                    if(offset+steps>StatisticPage::cells){++part;offset=0;}
                    assert(part<StatisticPages::limit && actual==second[part].data+offset);
                    offset+=steps;
                }
            }
            int need=part+(offset!=0);
            assert(proof.required(lines,steps)==need);
            const int spilled=4*lines-max_series*(bins/steps);
            const int previous=spilled<=0?0:1+(spilled-1)/(StatisticPage::cells/steps);
            assert(StatisticPages::admission(lines,steps)==previous);
            assert(need<=previous && previous-need<=2);
            ++fewer[previous-need];
        }
        assert(fewer[0]==43888 && fewer[1]==18347 && fewer[2]==2565);
        puts("PASS: 64800 paged layouts, 9 allocation failures, partial capacity and retry");
        assert(!read_trend(".",mix,back,work,[]{return true;},large));
        assert(read_trend(".",mix,back,work,nullptr,large) && back.size==4320);
        const int samples[]={1080,1081,360,4320,719,1,1080};
        for(int n:samples) {
            length(n);
            auto buf=back.cache(mix,denied);
            assert(requests==1 && buf==copy);
            assert(read_trend(".",mix,back,work,nullptr,buf) && back.size==n);
            for(int i=0;i<4;i++) {
                mix.mode=Statistic(i);
                assert(read_trend(".",mix,multi,work));
                assert(back.select(mix.mode) && front.select(mix.mode));
                for(int k=0;k<max_series;k++){
                    assert(!memcmp(back.values[k],multi.values[k],n*sizeof(float)));
                    assert(!memcmp(front.values[k],multi.values[k],(n<1080?n:1080)*sizeof(float)));
                }
            }
        }
        mix.n=max_series+1;assert(!front.cache(mix,denied) && requests==1);
        puts("PASS: two independent LCD caches, 1080/1081 cells, cancellation, memory denial and retry");
    }
    assert(!t.select(Statistic::last));
    q.n=2;
    {
        struct Guard {unsigned a=17;StatisticStorage<48> exact;unsigned b=23;};
        Guard guard;
        StatisticStorage<47> short_one;
        assert(!short_one.fits(2,24) && guard.exact.fits(2,24));
        assert(alt.fits(max_series,bins) && !alt.fits(max_series,bins+1));
        assert(read_trend(".",q,t,work,nullptr,&short_one));
        assert(!t.alternatives && t.size==24 && t.ok && !t.select(Statistic::maximum));
        assert(read_trend(".",q,multi,work,nullptr,&guard.exact));
        assert(multi.size==24 && multi.select(Statistic::maximum));
        assert(guard.a==17 && guard.b==23 && multi.select(Statistic::mean));
        assert(!memcmp(multi.values[0],t.values[0],sizeof(float)*24));
        assert(!memcmp(multi.values[1],t.values[1],sizeof(float)*24));
        multi.alternatives=nullptr;
        puts("PASS: exact and undersized statistics buffer; bounded fallback retains full range");
    }
    for(int start_mode=0;start_mode<4;start_mode++) {
        q.mode=Statistic(start_mode);
        assert(read_trend(".",q,multi,work,nullptr,&alt));
        assert(multi.query.mode==q.mode);
        const int modes[]={3,2,1,0,1,2,3};
        for(int n:modes) {
            q.mode=Statistic(n);
            assert(read_trend(".",q,t,work));
            assert(multi.select(q.mode) && multi.query.mode==q.mode);
            assert(t.estimated==multi.estimated && t.report.records==multi.report.records && t.size==multi.size);
            for(int i=0;i<q.n;i++) {
                assert(t.low[i]==multi.low[i] && t.high[i]==multi.high[i]);
                for(int k=0;k<t.size;k++) {
                    auto v=t.values[i][k],u=multi.values[i][k];
                    assert(v==u || (isnan(v) && isnan(u)));
                }
            }
        }
        assert(!multi.select(Statistic(4)));
    }
    puts("PASS: same snapshot reuses all 4 statistics, matched 28 independent scans with gaps");
    q.n=1;
    q.mode=Statistic::minimum;assert(read_trend(".",q,t,work) && t.low[0]==6);
    q.mode=Statistic::maximum;assert(read_trend(".",q,t,work) && t.high[0]==10);
    q.mode=Statistic::last;assert(read_trend(".",q,t,work) && t.high[0]==10);
    assert(t.stats[0].aggregate(Statistic::mean)==8 && t.stats[0].aggregate(Statistic::last)==10);
    assert(t.stats[0].aggregate(Statistic::minimum)==6 && t.stats[0].aggregate(Statistic::maximum)==10);
    assert(t.stats[0].minimum==6 && t.stats[0].maximum==10 && t.stats[0].count==3 && t.stats[0].sum==24);
    Query extended=q;
    extended.n=max_series;
    for(int i=0;i<max_series;i++) extended.keys[i]={uint8_t(12+max_series-1-i),Protocol::ph,0};
    assert(read_trend(".",extended,t,work));
    assert(!t.stats[0].count && t.stats[max_series-1].count==3 && t.high[max_series-1]==10);
    extended.n=max_series+1;
    assert(!read_trend(".",extended,t,work));
    puts("PASS: ten plotted lines and five additional card series, oversized query rejected");
    {
        // 12 and 28 share a low nibble. Match the protocol and ordered key
        // even when the two matching series are separated by unrelated keys.
        Query colliding=q;colliding.n=5;
        colliding.keys[1]={28,Protocol::ph,0};
        colliding.keys[2]={12,Protocol::ec,0};
        colliding.keys[3]={247,Protocol::ph,0};
        colliding.keys[4]=colliding.keys[0];
        assert(read_trend(".",colliding,t,work,nullptr,&alt));
        assert(t.stats[0].count==3 && t.stats[4].count==3);
        for(int i=1;i<4;i++) assert(!t.stats[i].count);
        for(int mode=0;mode<4;mode++) {
            assert(t.select(Statistic(mode)));
            assert(!memcmp(t.values[0],t.values[4],t.size*sizeof(float)));
        }
    }
    q.keys[0].address=13;assert(read_trend(".",q,t,work) && !t.any && !t.estimated);
    q.keys[0].metric=5;assert(!read_trend(".",q,t,work));
    auto unknown=copy_csv(".",{},124,[](){return CopySpace::unknown;});
    assert(unknown.state==FileState::space_unknown && !unknown.residue && !unknown.name[0]);
    auto full=copy_csv(".",{},124,[](){return CopySpace::low;});
    assert(full.state==FileState::low_space && !fopen(full.name,"rb") && !fopen("0000007C.TMP","rb"));
    f=fopen("HC7LOG/00000008.HC7","wb");
    assert(f);
    for(int i=0;i<32768;i++) {
        auto time=i==986?date:date-2*day_ms;
        auto e=encode_entry({20,time,sample});
        assert(fwrite(&e,sizeof(e),1,f)==1);
    }
    assert(!fclose(f));
    q.keys[0]={12,Protocol::ph,0};
    q.range={date+day_ms,date+2*day_ms};
    static int checks;
    assert(!read_trend(".",q,t,work,[](){return ++checks>12;}));
    assert(!work.index.segments.get(8).id);
    assert(read_trend(".",q,t,work) && !t.any && work.index.segments.get(8).last==date);
    assert(read_trend(".",q,t,work) && !t.any && work.index.skipped==1);
    q.range={date,date+day_ms};
    assert(read_trend(".",q,t,work) && t.any && t.report.records==3 && work.index.skipped==1);
    Journal tail;
    assert(tail.append(".",470,sample,date));
    struct Context {Journal &file;Snapshot &snap;int64_t ts;int appended;} context{tail,sample,date,0};
    auto concurrent=[](const Stored &s,void *p) {
        auto &c=*static_cast<Context*>(p);
        if(s.session==470 && !c.appended) {
            assert(c.file.append(".",471,c.snap,c.ts));
            ++c.appended;
        }
        assert(s.session!=471);
        return true;
    };
    assert(visit(".",q.range,concurrent,&context,report) && context.appended==1 && report.records==4);
    assert(visit(".",q.range,[](const Stored &,void*){return true;},nullptr,report) && report.records==5);
    f=fopen("HC7LOG/00000009.HC7","ab");
    assert(f);
    for(int i=2;i<385;i++) {
        auto ts=i==377?date:(i==174?0:date-3*day_ms);
        auto e=encode_entry({22,ts,sample});
        if(i==156) reinterpret_cast<char *>(&e)[0]=0;
        assert(fwrite(&e,sizeof(e),1,f)==1);
    }
    assert(!fclose(f));
    assert(read_trend(".",q,t,work) && t.report.records==6);
    auto counts=t.report;
    auto skipped=work.index.skipped_blocks;
    assert(read_trend(".",q,t,work) && t.report.records==counts.records);
    assert(t.report.undated==counts.undated && t.report.corrupt==counts.corrupt);
    assert(work.index.skipped_blocks==skipped+1);
    // The fixture appended 383 records outside the live writer. Detect
    // that change before sending any bytes, then retry the queued window.
    assert(tail.try_append(".",472,sample,date,TimeBasis::legacy)==AppendResult::not_started);
    assert(visit(".",q.range,[](const Stored &,void*){return true;},nullptr,report) && report.records==6);
    assert(tail.append(".",472,sample,date));
    assert(read_trend(".",q,t,work) && t.report.records==7);
    // A sealed segment with its newest record in the middle must remain searchable.
    auto count_only=[](const Stored &,void*){return true;};
    Report before{};
    assert(visit(".",{},count_only,nullptr,before));
    f=fopen("HC7LOG/0000000A.HC7","wb");assert(f);
    Seal seal{10,0,0,0,0},parsed{};
    for(uint32_t i=0;i<samples_per_seal;i++) {
        int64_t ms=i==1834?date+4*day_ms:i==9?0:date-3*day_ms;
        auto e=encode_entry({123,ms,sample});
        seal.include(ms);
        assert(fwrite(&e,1,sizeof(e),f)==sizeof(e));
    }
    auto footer=seal.encode();
    assert(!parsed.read(footer,11) && parsed.read(footer,10));
    assert(parsed.first==date-3*day_ms && parsed.last==date+4*day_ms && parsed.undated==1);
    for(auto &byte:footer.bytes) {
        byte^=1;assert(!parsed.read(footer,10));byte^=1;
    }
    assert(fwrite(&footer,sizeof(footer),1,f)==1 && !fclose(f));
    Span future{date+5*day_ms,date+6*day_ms},middle{date+4*day_ms,date+5*day_ms};
    static TimeIndex verified{};
    assert(visit(".",future,count_only,nullptr,report,nullptr,&verified) && !report.sealed_skips &&
           !report.records && report.undated==before.undated+1);
    // Both 8 (legacy) and 10 (with HCT1) now have body-derived ranges.
    assert(verified.segments.get(8).last==date && verified.segments.get(10).last==date+4*day_ms);
    assert(visit(".",future,count_only,nullptr,report,nullptr,&verified) && report.sealed_skips==2 &&
           !report.records && report.undated==before.undated+1);
    assert(visit(".",middle,count_only,nullptr,report) && !report.sealed_skips && report.records==1);
    assert(visit(".",{},count_only,nullptr,report) && !report.sealed_skips &&
           report.records==before.records+samples_per_seal && report.corrupt==before.corrupt);
    f=fopen("HC7LOG/0000000A.HC7","r+b");assert(f);
    footer.bytes[13]^=1;
    assert(!fseek(f,-long(sizeof(footer)),SEEK_END) && fwrite(&footer,sizeof(footer),1,f)==1 && !fclose(f));
    assert(visit(".",middle,count_only,nullptr,report) && !report.sealed_skips &&
           report.records==1 && report.corrupt==before.corrupt+1);
    puts("PASS: cold sealed lookup, clock reversal, unknown time, old files and corrupt summary fallback");
    auto add_probe=[&](uint32_t id) {
        char path[64];snprintf(path,sizeof(path),"HC7LOG/%08X.HC7",unsigned(id));
        FILE *one=fopen(path,"wb");assert(one);
        auto record=encode_entry({id,123456789,sample});
        assert(fwrite(&record,sizeof(record),1,one)==1 && !fclose(one));
    };
    for(int i=160;i>=11;i--) add_probe(i);
    uint32_t current=10;
    auto ascending=[](const Stored &row,void *p) {
        auto &n=*static_cast<uint32_t*>(p);
        return row.session==++n;
    };
    Span probes{123456789,123456790};
    assert(visit(".",probes,ascending,&current,report) && current==160 && report.records==150);
    add_probe(0x10000);
    current=10;
    assert(visit(".",probes,[](const Stored &row,void *p){
        auto &n=*static_cast<uint32_t*>(p);
        return row.session==(++n==161?0x10000:n);
    },&current,report) && current==161 && report.records==151);
    audit_appointment_retry();
    audit_recovery();
    AuditFile life;
    PastDecisions old{};
    assert(life.load(".",old) && !old.history.used);
    LogItem item{0,Decision::interlock,1,1,{1,-1},false,Pause::active,Load::pump,0,0,1};
    DecisionLog records{};
    for(int i=1;i<=70;i++) {
        item.ms=i*1000;item.utc=i==70?0:1766361600000LL-i*1000;
        auto copy=item;
        if(i==65) {
            copy.result=Decision::running;copy.blockers=0;
            copy.proof={{{9,Protocol::ph,0,2,7.5f,7.5f,21}},Trigger::all,1,1,0};
            auto &p=copy.proof;p.reduction={10};
            p.inputs[0][0]=p.inputs[0][1]=p.inputs[0][2]=7.5f;
            assert(!life.append(copy));
            p.inputs[0][2]=7.5000005f;
        }
        if(i>=66 && i<=69) {
            copy.result=Decision::running;copy.blockers=0;
            copy.proof={{{9,Protocol::ph,0,0,8,8.35f,281},{10,Protocol::ec,0,1,0.2f,0.1f,45},
                         {8,Protocol::corrosion,1,0,4,5,0}},Trigger::all,3,7,18};
            copy.proof.met=6;assert(!life.append(copy));copy.proof.met=7;
            copy.proof.row[2].metric=2;assert(!life.append(copy));copy.proof.row[2].metric=1;
        }
        if(i==66 || i==67) {
            copy.proof.row[1].comparison=3;
            auto equal=copy;equal.proof.row[1].value=0.2f;
            assert(!life.append(equal));
        }
        if(i==68 || i==66) {
            copy.proof.reduction.code=3;
            for(int j=0;j<3;++j) for(float &x:copy.proof.inputs[j]) x=copy.proof.row[j].value;
            copy.proof.inputs[0][9]=9.5f;
            assert(!life.append(copy));
            copy.proof.inputs[0][0]=2*copy.proof.row[0].value-9.5f;
            copy.proof.inputs[2][0]=3;copy.proof.inputs[2][9]=7;
        }
        records.add(copy);assert(life.append(copy));
    }
    AuditCursor cursor{};
    for(int i=41;i<=70;i++) assert(cursor.take(records,item) && item.ms==i*1000);
    assert(!cursor.take(records,item) && cursor.lost==40);
    AuditFile another;
    assert(another.load(".",old) && !old.damaged && old.history.used==30);
    assert(old.history.at(0).ms==70000 && old.history.at(0).utc==0 && old.history.at(29).ms==41000);
    assert(old.history.at(0).batch==1 && old.history.at(0).levels[1]==-1);
    assert(!old.history.at(0).blocked_by);
    for(int index=3;index<=4;index++) {
        const auto &p=old.history.at(index).proof;
        assert(p.has_strict() && p.row[1].comparison==3 && p.reduction.code==(index==3?0:3));
    }
    auto exact=old.history.at(5).proof;
    assert(exact.reduction.displayed() && exact.row[0].value==exact.row[0].trip && exact.side(0)==1 && exact.valid(65000));
    auto filtered=old.history.at(2).proof;
    assert(filtered.reduction.code==3 && filtered.last(0)==9.5f && filtered.last(2)==7 && filtered.row[0].value==8.35f);
    auto detail=old.history.at(1).proof;
    assert(detail.kind==Trigger::all && detail.count==3 && detail.sustain==18 && detail.met==7);
    assert(detail.row[0].age_ms==281 && detail.row[0].value==8.35f && detail.row[1].op().low() && detail.row[2].metric==1);
    puts("PASS: mixed original and detailed audit sectors, corrupt masks and unknown metrics");
    item.blocked_by=1;item.ms=4000;assert(another.append(item));
    AuditFile reboot;
    assert(reboot.load(".",old) && old.history.at(0).batch==2 && old.history.at(0).ms==4000);
    assert(old.history.at(0).cause(0)==1 && !old.history.at(1).blocked_by);
    item.blocked_by=16;assert(!item.mapping_valid());
    item.blocked_by=2;assert(!item.mapping_valid());
    item.blocked_by=1;
    puts("PASS: HCA1 blocked terminal mapping, legacy aggregate and inconsistent assignments");
    const char *audit="HC7LOG/DECISION.BIN";
    auto damage=[](const char *path,long at) {
        auto file=fopen(path,"rb+");assert(file && !fseek(file,at,SEEK_SET));
        int byte=fgetc(file);assert(byte>=0 && !fseek(file,at,SEEK_SET));
        assert(fputc(byte^1,file)>=0 && fclose(file)==0);
    };
    damage(audit,6*512+89);
    assert(reboot.load(".",old) && old.damaged==1 && old.history.at(1).ms==69000);
    damage(audit,7*512+509);
    assert(reboot.load(".",old) && old.damaged==2 && old.history.at(0).ms==69000);
    damage(audit,0);
    assert(!reboot.load(".",old) && !reboot.append(item) && old.state==AuditState::failed);
    assert(remove(audit)==0);
    {
        // A fully bad legacy segment and a fully undated one each have
        // 32768 rows, one more than a signed 16-bit counter can hold.
        // The report must also survive crossing 65535 across segments.
        Report prior{},cold{},warm{};
        assert(visit(".",future,count_only,nullptr,prior));
        const char *names[]={"HC7LOG/70000AA1.HC7","HC7LOG/70000AA2.HC7",
                             "HC7LOG/70000AA3.HC7","HC7LOG/70000AA4.HC7","HC7LOG/70000AA5.HC7"};
        constexpr unsigned per=segment_size/sizeof(Entry);
        const auto unknown=encode_entry({123,0,sample});
        for(int i=0;i<5;i++) {
            auto row=i<2?Entry{}:unknown;
            assert(!fopen(names[i],"rb"));
            auto fp=fopen(names[i],"wb");assert(fp);
            for(unsigned j=0;j<per+unsigned(i==4);j++)assert(fwrite(&row,1,sizeof row,fp)==sizeof row);
            assert(!fclose(fp));
        }
        static TimeIndex full{};
        assert(visit(".",future,count_only,nullptr,cold,nullptr,&full));
        assert(cold.corrupt==prior.corrupt+2*per && cold.undated==prior.undated+3*per+1);
        for(int i=0;i<4;i++) {
            auto range=full.segments.get(0xaa1+i);
            assert(range.id==0x70000aa1u+i && range.bad==(i<2?per:0) && range.undated==(i<2?0:per));
        }
        assert(!full.segments.get(0xaa5).id);
        assert(visit(".",future,count_only,nullptr,warm,nullptr,&full));
        assert(warm.sealed_skips>=4 && warm.undated==cold.undated && warm.corrupt==cold.corrupt &&
               warm.records==cold.records && full.skipped_blocks>=256);
        for(auto path:names)assert(!remove(path));
        printf("PASS: full bad, undated and overhanging segments, range=%zu index=%zu\n",sizeof(SegmentRange),sizeof(TimeIndex));
    }
    puts("PASS: decision audit ring, boot boundaries, overflow, rollback, CRC and bad header refusal");
    puts("PASS: single-pass directory across 3 batches and fallback for sparse segment 65536");
    puts("PASS: active segment blocks, clock reversal, corrupt and undated counts, growing partial block");
    puts("PASS: snapshot excludes a concurrent append and the next reader includes it");
    puts("PASS: full-segment index, out-of-order time, cancellation, SD export reserve");
    puts("PASS: weighted history, min/max, no invented data, 7/180-day precision limits");
    puts("PASS: streaming CSV, UTC boundaries, unknown clock, corrupt tail and cancellation");
    puts("PASS: storage encoding, corrupt and partial records, segment rotation after power loss");
}
