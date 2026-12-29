#include "saved_trial.hpp"
namespace trial_tests {

static Display d;
static Engine machine;
static int cases=0,frames=0;
static void compare(int mode) {
    auto &cfg=d.config;cfg=defaults();
    for(int j=0;j<6;j++){
        cfg.bindings[j]={j<4?Load::valve:Load::motor,j<4?Contact::no:Contact::pwm,j==5?Guard::d2_closed:Guard::none};
        cfg.commands[j]={uint8_t(j+1),uint8_t(j<4?100:j*15),uint16_t(j+2)};
    }
    cfg.commands[0]={1,100,8,2,1};
    auto &r=cfg.rules[0];r.trigger=Trigger::interval;r.mask=63;r.interval_s=1;
    r.tail_s=mode%3;r.lead_s=mode%2;
    if(mode>0 && mode<721) {r.sequence=mode;r.pause_s=mode%4;r.gaps[0]=5;}
    if(mode==721){r.sequence=Order::explicit_steps;r.mask=35;r.visits=0x161121;r.pause_s=2;r.gaps[0]=4;}
    assert(validate_control(cfg)==Error::ok);
    d.levels[1]=1;d.now=1000;d.pin_sample={1000,0};
    SavedTrial m;
    assert(m.load(d,true,0)&&!m.begin(d));
    for(int j=0;j<m.count;j++) m.viewed(j);
    assert(m.begin(d));assert(!m.load(d,false,5));
    auto automatic=cfg;automatic.rules[0].enabled=1;
    machine.reset();
    machine.evaluate(automatic,d.samples,d.levels,0);
    unsigned accumulated[channels]{};
    unsigned step=mode==721 || mode<4?1:125;
    for(unsigned ms=0;ms<=m.total*1000;ms+=step){
        d.now=1000+ms;d.pin_sample={d.now,0};
        auto &a=machine.evaluate(automatic,d.samples,d.levels,d.now);
        m.tick(d);auto f=m.frame();++frames;
        for(int j=0;j<channels;j++) assert(f.duty[j]==a.duty[j]);
        for(int j=0;j<m.count;j++) {
            assert(accumulated[j]==m.steps[j].active_ms(ms));
            if(f.working&(1<<j)) accumulated[j]+=step;
        }
    }
    assert(m.state==SavedTrial::elapsed);
    ++cases;
}
static void check_saved_trials(){
    for(int i=0;i<=721;i++) compare(i);
    printf("PASS %d schedules vs Engine %d observations\n",cases,frames);
    // Interrupt at review, start, leading wait, gap, second step and tail.
    auto &c=d.config;
    c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::none};
    c.bindings[5]={Load::motor,Contact::pwm,Guard::d2_closed};
    c.commands[1]={1,100,3};c.commands[6]={6,35,3};
    auto &p=c.rules[2];
    p.trigger=Trigger::interval;p.interval_s=1;p.lead_s=2;p.tail_s=3;
    p.mask=(1<<1)|(1<<6);p.sequence=1;p.pause_s=1;
    for(int when=0;when<6;when++) for(int fault=0;fault<13;fault++) {
        d.config_revision=1;d.now=100;d.pin_sample={100,0};
        d.hold={};d.decision={};d.levels[1]=1;
        d.save=SaveState::idle;d.protected_until[5]=0;d.changes[1]=0;
        p.enabled=0;
        SavedTrial t;assert(t.load(d,true,2));
        t.viewed(1);assert(!t.begin(d));t.viewed(0);
        ManualPulse m;m.channel=5;m.duty=35;m.seconds=60;
        assert(m.prepare(d));
        if(when>=2) assert(t.begin(d) && m.begin(d));
        d.now+=when==5?10000:when==4?7000:when==3?5200:1000;
        d.pin_sample={d.now,0};
        switch(fault) {
            case 0: d.decision.stopped=true;break;
            case 1: case 2: case 3: case 4: case 5: d.hold.restore(Pause(fault));break;
            case 6: d.protected_until[5]=d.now+100;break;
            case 7: d.changes[1]+=2;break;
            case 8: d.levels[1]=-1;break;
            case 9: d.save=SaveState::pending;break;
            case 10: ++d.config_revision;break;
            case 11: p.enabled=1;break;
            case 12: d.now=90;d.pin_sample={90,0};break;
        }
        if(when==1) assert(!m.begin(d) && !t.begin(d));
        else {t.tick(d);m.tick(d);}
        assert(t.state==SavedTrial::cut && m.state==ManualPulse::cut);
        assert(!m.output() && !t.frame().working && !t.frame().resting);
        assert(t.reason && !strcmp(t.reason,m.reason));
        assert(t.failed_port==((fault>=6 && fault<=8)?5:fault==11?0:-1));
        assert(!t.ambiguous);
        if(when==5 && fault!=12) {
            // Both events first seen at the deadline, no false completion.
            auto at_deadline=t;
            at_deadline.start=100;
            d.now=100+1000LL*t.total;
            d.pin_sample={d.now,0};
            if(fault==6) d.protected_until[5]=d.now+100;
            at_deadline.state=SavedTrial::running;
            at_deadline.tick(d);
            assert(at_deadline.state==SavedTrial::cut && at_deadline.ambiguous);
            assert(!at_deadline.frame().done && !at_deadline.frame().working);
        }
        assert(!t.begin(d) && !m.begin(d));
    }
    d.now=100;d.hold={};d.pin_sample={100,0};d.decision={};
    d.levels[1]=1;d.changes[1]=0;d.input_losses[1]=0;
    d.protected_until[5]=0;d.save=SaveState::idle;p.enabled=0;
    for(int phase=0;phase<2;phase++) {
        ManualPulse m;m.channel=5;m.duty=35;m.seconds=30;
        SavedTrial t;assert(t.load(d,true,2));t.viewed(0);t.viewed(1);
        assert(m.prepare(d));
        if(phase) assert(t.begin(d) && m.begin(d));
        ++d.input_losses[0];m.tick(d);t.tick(d);
        assert(m.state!=ManualPulse::cut && t.state!=SavedTrial::cut);
        ++d.input_losses[1];m.tick(d);t.tick(d);
        assert(m.state==ManualPulse::cut && t.state==SavedTrial::cut);
        assert(t.failed_port==5 && !strcmp(m.reason,t.reason) && !strcmp(t.reason,"输入曾不稳定"));
    }
    puts("PASS: transient lost samples during review and execution, related and unrelated DI");
    puts("PASS: 78 review, start, lead, gap, second action and tail interruptions");
}
}
