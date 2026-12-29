// Virtual clock. The reference keeps samples in time order, with no production decision helpers.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "app.hpp"
#include "archive.hpp"
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
using namespace hc;
namespace {
constexpr int day=86400000;
constexpr int64_t epoch=1704153600000LL; // UTC Tuesday at 00:00
Journal data;
AuditFile decisions;
AuditCursor cursor;
bool disk=false;
App trial,app;
PastDecisions past;
void overnight() {
    Config c=defaults();
    c.sensors[0]={Protocol::ph,9,1,0,3,60};
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.commands[0]={1,100,40};
    auto &r=c.rules[0];r.enabled=r.count=r.mask=1;r.trigger=Trigger::all;
    r.hours={1439,2,1}; // Monday 23:59 to Tuesday 00:01
    r.when[0]={9,Protocol::ph,0,0,8,7.5f};r.reduction.code=1;
    Record banks[2]={pack(c,1),{}};
    trial.start(banks,false,false,0);
    auto tick=[&](int t,float value,bool trusted=true) {
        auto utc=epoch-69000+t;
        Sample x{};x.ms=t;x.status=Status::valid;x.mode_observed=true;x.values[0]=value;
        assert(trial.accept(0,x,nullptr,nullptr));
        trial.decide(t,trusted?utc/60000:-1,unsigned(utc%60000));
        return trial.screen().decision.state[0];
    };
    for(int t=0;t<9000;t+=3000) assert(tick(t,7)==Decision::outside);
    assert(tick(9000,7)==Decision::collecting && trial.screen().decision.gathered[0]==1);
    assert(tick(12000,7)==Decision::collecting && tick(15000,7)==Decision::ready);
    for(int t=18000;t<66000;t+=3000) assert(tick(t,7)==Decision::ready);
    assert(tick(66000,8.5f)==Decision::ready);
    assert(tick(69000,8.5f)==Decision::running && !trial.shadow(69000).empty());
    assert(tick(72000,8.5f,false)==Decision::clock && trial.shadow(72000).empty());
    assert(tick(75000,7)==Decision::collecting && trial.screen().decision.gathered[0]==1);
    assert(tick(78000,7)==Decision::collecting && tick(81000,7)==Decision::ready);
    assert(tick(84000,8.5f)==Decision::ready);
    assert(tick(87000,8.5f)==Decision::running);
    // NTP moves to the cutoff. No continuation after the window or a clock rollback.
    trial.decide(87010,epoch/60000+1,0);
    assert(trial.screen().decision.state[0]==Decision::outside && trial.shadow(87010).empty());
    trial.decide(87020,epoch/60000,18020);
    assert(trial.screen().decision.state[0]==Decision::clock && trial.shadow(87020).empty());
    puts("PASS: midnight shift, pre-window exclusion, time loss, requalification, early cutoff and rollback");
}
struct Reference {
    int period,offset,total=0,skips=0,errors=0,stored=0,windows=0,stored_errors=0,used=0,last=-1;
    float series[10]{};
    int next(int ordinal) const {
        return ordinal*period+offset+((ordinal*17+offset)%13)*10;
    }
    void accept(int ms,bool ok,bool missed,float value) {
        ++total;last=ms;
        if(missed || !ok) used=0;
        if(!ok) {++errors;return;}
        if(used==10) {
            for(int i=1;i<10;++i) series[i-1]=series[i];
            --used;
        }
        series[used++]=value;
    }
    float mean3() const {assert(used>=3);return (series[used-1]+series[used-2]+series[used-3])/3.f;}
    float minimum10() const {
        assert(used==10);
        float v=series[0];for(auto x:series) if(x<v) v=x;
        return v;
    }
    bool ready(int n,int now) const {return used>=n && now-last<=2*period;}
} inputs[2]={{2000,120},{3000,690}};
struct Expected {
    int duration,until=-1,starts=0,cuts=0,liquid=0,normal=0;
    bool armed=false;
    bool step(int now,bool permit,bool prepared,bool reset,bool hit) {
        if(until>=0) {
            if(!permit || !prepared) {
                ++cuts;if(!permit) ++liquid;
            } else if(now<until) return true;
            else ++normal;
            until=-1;armed=false;
            return false;
        }
        if(!permit || !prepared) armed=false;
        else if(reset) armed=true;
        else if(armed && hit) {
            armed=false;until=now+duration;++starts;return true;
        }
        return false;
    }
} branches[3]={{14000},{9000},{4000}};
void stored(const Snapshot &snap,void *) {
    assert(snap.index>=0 && snap.index<2);
    auto &r=inputs[snap.index];auto &w=snap.window;
    assert(w.start_ms==r.windows*60000LL && snap.end_ms==w.start_ms+60000);
    if(disk) assert(data.append(".",732,snap,epoch+snap.end_ms,TimeBasis::manual));
    ++r.windows;r.stored+=int(w.good);r.stored_errors+=int(w.errors);
}
void expect(bool condition,int ms,int k,const char *what) {
    if(condition) return;
    fprintf(stderr,"at %d ms, id %d: %s\n",ms,k,what);
    abort();
}
}
int main(int argc,char **) {
    overnight();
    disk=argc>1;
    if(disk) assert(decisions.load(".",past));
    Config c=defaults();
    c.sensors[0]={Protocol::ph,9,1,0,2,60};
    c.sensors[1]={Protocol::ec,10,1,0,3,60};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::pump,Contact::no,Guard::d2_open};
    c.bindings[4]={Load::lamp,Contact::pwm,Guard::none};
    c.commands[0]={1,100,14};c.commands[1]={2,100,9};c.commands[2]={5,35,4};
    for(int k=0;k<3;++k) {
        auto &p=c.rules[k];p.trigger=Trigger::all;p.mask=uint8_t(1<<k);p.enabled=1;p.count=k==2?2:1;
        p.reduction.code=k==1?6:1;
        p.when[0]={9,Protocol::ph,0,0,8,7.5f};
        if(k) p.when[k==1?0:1]={10,Protocol::ec,0,0,2.5f,1.f};
    }
    Record banks[2]={pack(c,1),{}};
    app.start(banks,false,false,0);
    assert(!app.screen().config_fault);
    int due[2]={inputs[0].next(0),inputs[1].next(0)},proofs=0;
    unsigned long long seen=0;
    for(int ms=0;ms<day;ms+=10) {
        for(int i=0;i<2;++i) if(ms==due[i]) {
            auto &r=inputs[i];int n=ms/r.period;
            due[i]=r.next(n+1);
            bool drop=n && n%(i?79:127)==0;
            if(drop) {++r.skips;continue;}
            bool bad=n%(i?113:71)==47;
            float v=i?((ms/1000)%113<48?1.f:3.f):((ms/1000)%59<24?7.f:8.5f);
            Sample s{};s.ms=ms;s.status=bad?Status::timeout:Status::valid;s.values[0]=v;s.mode_observed=!i && !bad;
            bool missed=r.last>=0 && n-r.last/r.period>1;
            r.accept(ms,!bad,missed,v);
            expect(app.accept(i,s,stored,nullptr),ms,i,"refused a distinct poll");
            expect(app.screen().samples[i].skipped==unsigned(missed),ms,i,"poll gap miscount");
        }
        bool permit[]={ms%173000>=8500,ms%217000>=6500};
        for(int i=0;i<2;i++) app.level(i,permit[i]?0:1);
        app.tick(ms,stored,nullptr);
        auto &p=inputs[0],&e=inputs[1];
        bool ph=p.ready(3,ms),ec=e.ready(10,ms),both=ph && e.ready(3,ms);
        bool on[]={
            branches[0].step(ms,permit[0],ph,ph && p.mean3()<=7.5f,ph && p.mean3()>=8),
            branches[1].step(ms,permit[1],ec,ec && e.minimum10()<=1,ec && e.minimum10()>=2.5f),
            branches[2].step(ms,true,both,both && p.mean3()<=7.5f && e.mean3()<=1,both && p.mean3()>=8 && e.mean3()>=2.5f)
        };
        const auto &d=app.screen();
        auto frame=app.shadow(ms);
        expect(!d.decision.stopped,ms,0,"unexpected supervisory inhibit");
        for(int i=0;i<3;i++) {
            expect((d.decision.state[i]==Decision::running)==on[i],ms,i,"reference mismatch");
            expect(i==2?frame.pwm[0]==(on[i]?35:0):frame.relay_n[i]==!on[i],ms,i,"incorrect output");
        }
        expect(frame.relay_n[2] && frame.relay_n[3] && !frame.pwm[1],ms,0,"unassigned channel");
        if(disk && ms%250==0) {
            LogItem item{};
            if(cursor.take(d.log,item)) assert(decisions.append(item));
        }
        if(d.log.produced!=seen) {
            auto count=d.log.produced-seen;
            assert(count<=3);seen=d.log.produced;
            for(unsigned n=0;n<count;n++) {
                auto item=d.log.at(int(n));
                expect(item.mapping_valid(),ms,n,"invalid evidence");
                if(item.result==Decision::running) {
                    auto &proof=item.proof;
                    expect(proof.count>0 && proof.reduction.code,ms,n,"missing proof");
                    for(int j=0;j<proof.count;j++) {
                        auto &r=inputs[proof.row[j].address==9?0:1];
                        int size=item.plan==2?10:3;
                        for(int k=0;k<size;k++) expect(proof.inputs[j][k]==r.series[r.used-size+k],ms,n,"wrong sample order");
                    }
                    ++proofs;
                }
            }
        }
    }
    app.advance(day,stored,nullptr);
    if(disk) {
        auto &log=app.screen().log;
        LogItem pending{};
        while(cursor.take(log,pending)) assert(decisions.append(pending));
        assert(cursor.seen==seen && !cursor.lost);
        AuditFile restarted;
        assert(restarted.load(".",past) && !past.damaged && past.history.used==30);
        for(int j=0;j<30;j++) {
            auto before=log.at(j),after=past.history.at(j);
            assert(after.batch==1 && before.ms==after.ms && before.plan==after.plan && before.result==after.result);
            assert(after.mapping_valid() && before.proof.count==after.proof.count);
            for(int k=0;k<after.proof.count;k++) for(unsigned m=0;m<after.proof.reduction.count();m++)
                assert(before.proof.inputs[k][m]==after.proof.inputs[k][m]);
        }
        Report report{};
        int rows[2]{};
        assert(visit(".",{},[](const Stored &v,void *ctx) {
            auto *index=static_cast<int*>(ctx);
            int id=v.snap.sensor.address==9?0:1;
            assert(v.session==732 && v.epoch_ms==epoch+60000LL*(++index[id]));
            assert(v.snap.window.start_ms==60000LL*(index[id]-1));
            const auto &w=v.snap.window;
            assert(w.alarm.tracked==(id==0) && w.alarm.received==(id==0?w.good:0) && !w.alarm.nonzero);
            return true;
        },rows,report));
        assert(rows[0]==1440 && rows[1]==1440 && !report.corrupt && !report.undated);
        puts("PASS: 2880 durably stored windows, ordered audit ring, 30 events after reopen, no cursor loss");
    }
    int starts=0;
    for(auto &r:inputs) {
        assert(r.windows==1440 && r.total+r.skips==day/r.period && r.stored+r.stored_errors==r.total && r.stored_errors==r.errors);
        printf("period %d ms: %d polls, %d missed, %d timeouts, %d one-minute windows\n",r.period,r.total,r.skips,r.errors,r.windows);
    }
    for(auto &a:branches) {
        assert(a.starts>0 && a.cuts>0 && a.normal+a.cuts+(a.until>=0)==a.starts);
        starts+=a.starts;
        printf("duration %d ms: %d starts, %d ended, %d interlock stops, %d data stops\n",a.duration,a.starts,a.normal,a.liquid,a.cuts-a.liquid);
    }
    assert(proofs==starts && branches[0].liquid>0 && branches[1].liquid>0);
    printf("PASS: 8640000 virtual ticks / %d onset histories / %llu events. No hardware.\n",proofs,seen);
}
