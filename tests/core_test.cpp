#include "core.hpp"
#include "order.hpp"
#include "installation.hpp"
#include "journal.hpp"
#include "meter_evidence.hpp"
#include "trial.hpp"
#include "app.hpp"
#include "restart_drain.hpp"
#include "download.hpp"
#include "emblem.hpp"
#include "projection.hpp"
#include "chart_input.hpp"
#include "probe.hpp"
#include "meters.hpp"
#ifdef NDEBUG
#error Host verification requires active assertions
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

using namespace hc;
#include "rtu_io_test.inc"
static Snapshot latest{};
static int calls;
static void save(const Snapshot &snap, void *) { latest = snap; ++calls; }
static void finish(uint8_t *b, size_t len) {
    uint16_t c = crc(b, len-2);
    b[len-2] = c; b[len-1] = c >> 8;
}
void storage_tests();
void journal_tests();
void inspection_test();
static void capacity_test() {
    auto cfg=defaults();
    assert(!daily_bytes(cfg) && !minimum_period(cfg,0));
    for(int i=0;i<3;i++) cfg.sensors[i]={Protocol::ec,uint8_t(i+1),31,0,3,10};
    assert(daily_bytes(cfg)==3317861);
    cfg.sensors[0].selected=1;
    assert(daily_bytes(cfg)==3317861);
    cfg.sensors[0].persist_s=5;
    assert(daily_bytes(cfg)==4423815);
    cfg.sensors[0].persist_s=36000;
    assert(minimum_period(cfg,0)==2 && !minimum_period(cfg,-1) && !minimum_period(cfg,slots));
    const unsigned rates[]={1200,2400,4800,9600,19200,38400,57600,115200};
    for(auto rate:rates) for(unsigned period=1;period<=10;period++) {
        cfg.baud=rate;
        cfg.sensors[1].period_s=cfg.sensors[2].period_s=period;
        auto min=minimum_period(cfg,0);
        auto &s=cfg.sensors[0];
        s.period_s=min?min:3600;
        assert(validate(cfg)==(min?Error::ok:Error::overloaded));
        if(min>1) {--s.period_s;assert(validate(cfg)==Error::overloaded);}
    }
    cfg.baud=0;assert(!minimum_period(cfg,0));
    puts("PASS: bus feasibility across supported baud rates and per-window journal forecast");
}
static void emblem_test() {
    uint8_t bmp[3127]={'B','M',54,12};
    bmp[10]=54;bmp[14]=40;bmp[18]=32;bmp[22]=32;bmp[26]=1;bmp[28]=24;
    bmp[54]=255;bmp[54+96*31+2]=255;
    EmblemBox b{};
    auto read=[&](size_t count) {
        FILE *f=fopen("LOGO.BMP","wb");assert(f && fwrite(bmp,1,count,f)==count && !fclose(f));
        b.post(EmblemStep::read);
        b.process(".",nullptr);
        assert(b.status[1]==EmblemStep::absent && b.status[2]==EmblemStep::absent);
        b.candidate=b.thumbnails[0];return b.status[0];
    };
    assert(read(3126)==EmblemStep::preview && b.candidate.valid());
    assert(b.candidate.pixels[0]==0xf800 && b.candidate.pixels[31*32]==31);
    b.original=b.candidate;
    bmp[22]=224;bmp[23]=bmp[24]=bmp[25]=255;
    assert(read(3126)==EmblemStep::preview && b.candidate.pixels[0]==31);
    b.post(EmblemStep::save);
    b.process(".",[](const Emblem *src,Emblem &dst){dst=*src;dst.pixels[0]^=1;return true;});
    assert(b.step()==EmblemStep::error && !b.verified.valid() && b.original.valid());
    b.post(EmblemStep::remove);
    b.process(".",[](const Emblem *src,Emblem &){return src==nullptr;});
    assert(b.step()==EmblemStep::done);
    assert(read(3125)==EmblemStep::invalid && read(3127)==EmblemStep::invalid);
    int fields[]={0,2,10,14,18,22,26,28,30,34};
    for(auto i:fields) {
        bmp[i]^=1; assert(read(3126)==EmblemStep::invalid);bmp[i]^=1;
    }
    puts("PASS: bounded logo decode, orientation, truncated file, bad header, flash mismatch");
}
static void projection_tests() {
    // Both edges must include every bin represented by a boundary pixel.
    const int widths[]={1,617,709,879,971};
    const int64_t spans[]={20000,3600000,21600000,173*day_ms,1095*day_ms};
    unsigned hits=0;
    for(int w:widths) for(int64_t length:spans) {
        int64_t step=interval(length);
        int n=int((length-1)/step+1);
        for(int k=0;k<n;k++) {
            int x=trace_column(length,step,k,w);
            int lo=chart::edge(length,step,x,w,false),hi=chart::edge(length,step,x,w,true);
            assert(lo>=0 && lo<=k && k<=hi && hi<n);
            ++hits;
        }
        assert(chart::edge(length,step,-1,w,false)==0);
        assert(chart::edge(length,step,w,w,true)==n-1);
    }
    assert(chart::edge(1095*day_ms,day_ms,19,879,true)>=24);
    printf("PASS: %u displayed bins retained at selection edges\n",hits);
    static Trend t{};
    static Projection cache{};
    t.size=12;t.query.n=1;t.query.step=hour_ms;t.query.range={1,1+12*hour_ms};
    t.low[0]=0;t.high[0]=100;
    // All twelve bins occupy one x coordinate. Gaps must split two runs and a singleton.
    float a[]={10,40,20,NAN,90,85,80,NAN,100,NAN,NAN,NAN};
    memcpy(t.values[0],a,sizeof(a));cache.prepare(t,1,100);
    cache.show(t,1);
    for(int pass=0;pass<2;pass++){
        int strokes=0,dots=0;
        trace_columns(t,0,pass?&cache:nullptr,1,100,-4,104,[&](int x,int y,int x2,int y2){
            assert(x==0 && x2==0 && ((!strokes && y==60 && y2==90)||(strokes==1 && y==10 && y2==20)));
            ++strokes;
        },[&](int,int){++dots;});
        assert(strokes==2 && dots==5);
    }
    t.size=4;t.query.range.until_ms=1+4*hour_ms;
    float b[]={90,20,70,10};
    memcpy(t.values[0],b,sizeof(b));cache.prepare(t,2,100);
    cache.show(t,1);
    int count=0;
    trace_columns(t,0,&cache,2,100,40,50,[&](int x,int y,int x2,int y2){
        if(count==1) assert(x==0 && x2==1 && y==80 && y2==30);
        ++count;
    },[](int,int){assert(false);});
    assert(count==3);
    puts("PASS: partial buffer, same column gaps, singleton, extremes, slopes and no cache");
    t.size=bins;t.query.n=max_series;t.query.step=10000;t.query.range={1,1+bins*10000LL};
    for(int i=0;i<max_series;i++){
        t.low[i]=0;t.high[i]=100;
        for(int j=0;j<bins;j++) t.values[i][j]=j%31==i?NAN:float((j*17+7*i)%101);
    }
    int ids[max_lines]={};
    auto verify_plot=[&](int id,int w,int h,int top,int bottom){
        struct Op {int x,y,x2,y2;};
        static Op expected[3*bins];
        int n=0,i=0;
        auto remember=[&](int x,int y,int x2,int y2){
            assert(n<3*bins);
            expected[n++]={x,y,x2,y2};
        };
        auto check=[&](int x,int y,int x2,int y2){
            assert(i<n);
            auto &a=expected[i++];
            assert(a.x==x && a.y==y && a.x2==x2 && a.y2==y2);
        };
        trace_columns(t,id,nullptr,w,h,top,bottom,remember,[&](int x,int y){remember(x,y,-1,-1);});
        trace_columns(t,id,&cache,w,h,top,bottom,check,[&](int x,int y){check(x,y,-1,-1);});
        assert(i==n);
    };
    auto mask=[&](){
        uint16_t result=0;
        for(int i:ids)result|=uint16_t(1u<<i);
        return result;
    };
    for(int round=0;round<48;round++){
        const int w=round<32?709:971,h=round<32?379:503;
        if(round==16){t.values[14][42]=100;cache.w=0;}
        cache.prepare(t,w,h);
        for(int k=0;k<max_lines;k++)ids[k]=(14+round+k)%max_series;
        uint8_t prior[max_series];memcpy(prior,cache.slot,sizeof prior);
        cache.show(t,mask());
        assert(cache.used==max_lines);
        for(int id:ids) {
            auto pos=cache.slot[id];
            assert(pos>0 && pos<=max_lines && (!prior[id] || pos==prior[id]));
            for(int j=0;j<bins;j++) {
                int v=cache.y[pos-1][j];
                assert((v<0?-1:v)==Projection::row(t,id,j,h));
                int c=Projection::column(t.query,j,w);
                assert(j<cache.x[c] && (!c || j>=cache.x[c-1]));
            }
            verify_plot(id,w,h,(round%8)*50-4,(round%8)*50+53);
        }
        for(int k=0;k<max_lines/2;k++) {
            int tmp=ids[k];ids[k]=ids[max_lines-k-1];ids[max_lines-k-1]=tmp;
        }
        memcpy(prior,cache.slot,sizeof prior);
        cache.show(t,mask());
        assert(!memcmp(prior,cache.slot,sizeof prior));
    }
    int lengths[]={1024,1025,4320,720,1025,1024};
    for(int n:lengths){
        t.size=n;t.query.range.until_ms=2+(n-1)*10000LL;
        for(int j=0;j<n;++j)t.values[0][j]=j%29==0?float(j%101):NAN;
        cache.prepare(t,709,379);cache.show(t,1);
        verify_plot(0,709,379,-4,383);
        verify_plot(0,709,379,80,139);
    }
    cache.prepare(t,1100,400);cache.show(t,1);
    assert(!cache.slot[0]);
    verify_plot(0,1100,400,0,400);
    printf("PASS: 15 sources rotated through 10 plotted lines, %zu-byte projection\n",sizeof(Projection));
}
static int malformed_reply(const uint8_t (&q)[8],uint8_t (&b)[64],uint32_t,void *ctx) {
    b[0]=q[0];b[1]=3;b[2]=4;
    switch(*static_cast<int*>(ctx)) {
        case 0:return -1;
        case 1:return 0;
        case 2:return 65;
        case 3:b[0]++;break;
        case 4:b[1]=6;break;
        case 5:b[2]=2;break;
        case 6:b[5]=0x7f;b[6]=0xc0;break;
        case 7:b[1]=0x83;b[2]=2;finish(b,5);return 5;
        case 8:return 9;
        case 9:return 2;
    }
    finish(b,9);return 9;
}
static void fields_test() {
    TestBus bus;
    bus.warning=0x204;bus.mode=1;
    int total=0;
    for(int i=1;i<=3;i++) {
        auto proto=Protocol(i);
        Probe p{ProbeMode::parameter,{proto,bus.addresses[i],1,0,3,10},9600};
        auto cfg=defaults();cfg.sensors[0]=p.sensor;
        for(int j=0;auto f=parameter(proto,j);j++) {
            ++total;p.reg=f->reg;
            assert(registered(p,cfg));
            auto r=read_parameter(p,TestBus::run,&bus);
            assert(r.status==Status::valid && r.frame.tx[1]==3 && r.frame.size==(f->integer?7:9));
            if(p.reg==7) assert(r.value==0x204);
            if(p.reg==8 && proto==Protocol::ph) assert(r.value==1);
            if(proto==Protocol::corrosion) {
                const int expected_reg[]={6,8,18,20,32};
                const float expected_reading[]={1.25f,-0.25f,9600,8,20};
                assert(j<5 && p.reg==expected_reg[j] && r.value==expected_reading[j]);
                assert(r.frame.tx[3]==p.reg && r.frame.tx[5]==(j==2?1:2));
            }
            if(p.reg==16) assert(r.value==-0.5f);
            if(p.reg==(i==2?25:20)) assert(r.value==p.sensor.address);
        }
        p.reg=i==2?27:50;
        assert(!registered(p,cfg) && !Discovery{}.start(p,1));
        assert(read_parameter(p,TestBus::run,&bus).status==Status::io);
        p.reg=i==2?7:20;
        Poller polls;
        assert(polls.configure(cfg,0)==Error::ok);
        Discovery d{};
        assert(d.start(p,0) && !d.start(p,1));
        assert(!d.reserve(polls,4900) && d.busy);
        assert(!d.reserve(polls,5000) && !d.busy && d.parameter_result.status==Status::stale);
        assert(d.start(p,5001));
        assert(polls.record(0,bus.read(p.sensor,p.baud,5002),nullptr,nullptr));
        assert(d.reserve(polls,5003));
        assert(!d.reserve(polls,polls.slot(0).due_ms-800));
        d.complete(read_parameter(p,TestBus::run,&bus),5004);
        assert(!d.busy && d.parameter_result.ms==5004);
        p.sensor.address++;
        assert(!registered(p,cfg));
    }
    assert(total==31 && bus.writes==0);
    Probe e{ProbeMode::parameter,{Protocol::ec,10,1,0,3,10},9600,0,10};
    Status expected[]={Status::io,Status::timeout,Status::io,Status::wrong_slave,Status::malformed,
        Status::malformed,Status::nonfinite,Status::exception,Status::bad_crc,Status::malformed};
    for(int i=0;i<10;i++) assert(read_parameter(e,malformed_reply,&i).status==expected[i]);
    puts("PASS: 31 read-only settings, poll priority, timeout and malformed replies");
}
#include "input_test.inc"
#include "saved_trial_test.inc"
static void aligned_poll_tests() {
    constexpr int64_t epoch=1704067200000LL;
    struct Totals {
        struct Counts {
            unsigned good,bad,warnings;
            int64_t first,last,prior;
            double sum;
        } slot[slots]{};
        int64_t origin=-1,cut=-1;
        unsigned total=0,parts=0;
        static void collect(const Snapshot &s,void *ctx) {
            auto &pool=*static_cast<Totals *>(ctx);
            auto &t=pool.slot[s.index];
            auto &w=s.window;
            assert(t.first>=w.start_ms && t.last<s.end_ms && w.start_ms>=t.prior);
            assert(w.good==t.good && w.errors==t.bad && w.sum[0]==t.sum);
            assert(w.alarm.nonzero==t.warnings && w.good+w.errors);
            const int64_t span=s.sensor.persist_s*1000LL;
            const auto edge=w.start_ms+(pool.origin<0?span:span-(w.start_ms+pool.origin)%span);
            assert(s.end_ms==edge || (s.end_ms==pool.cut && s.end_ms<edge));
            pool.total+=t.good+t.bad;++pool.parts;
            t={};t.prior=s.end_ms;
        }
    } totals;
    Config c=defaults();
    const uint16_t spans[8]={10,11,13,100,300,3600,7199,36000};
    static_assert(slots==8);
    for(int i=0;i<slots;i++) c.sensors[i]={Protocol::ph,uint8_t(i+1),1,0,uint16_t(7+i%4),spans[i]};
    Poller a,b;
    int64_t now=7000;
    assert(a.configure(c,now)==Error::ok && b.configure(c,now)==Error::ok);
    auto switch_time=[&](int64_t origin) {
        totals.cut=now;
        assert(a.window_clock(now,origin<0?-1:origin+now,Totals::collect,&totals));
        totals.origin=origin;totals.cut=-1;
    };
    switch_time(epoch);
    // Reconfiguring one idle meter preserves the existing phase of its peers.
    {
        Poller check;
        assert(check.configure(c,now)==Error::ok);
        assert(check.window_clock(now,epoch+now,nullptr,nullptr));
        auto replacement=c;
        replacement.sensors[0].address=109;
        assert(check.configure(replacement,9999)==Error::ok);
        assert(check.slot(0).window.start_ms==9999 && check.slot(1).window.start_ms==now);
        Sample sample{};sample.ms=9999;sample.status=Status::timeout;
        assert(check.record(0,sample,nullptr,nullptr));
        int flushed=0;
        check.advance(10000,[](const Snapshot &window,void *p) {
            assert(window.index==0 && window.window.errors==1 && window.sensor.address==109);
            assert(window.window.start_ms==9999 && window.end_ms==10000);
            ++*static_cast<int *>(p);
        },&flushed);
        assert(flushed==1 && check.slot(0).due_ms==16999);
    }
    unsigned accepted=0;
    uint32_t seed=30000000;
    for(int j=0;j<75000;++j) {
        seed=1664525*seed+1013904223;
        now+=1+seed%2400;
        if(j%1009==7) now+=9876543;
        if(j%4001==0) switch_time(-1);
        else if(j%4001==100) switch_time(epoch+9999);
        else if(j%4001==200) switch_time(epoch-7654);
        a.advance(now,Totals::collect,&totals);
        b.advance(now,nullptr,nullptr);
        int i=a.due(now);
        assert(i==b.due(now));
        if(i<0) continue;
        Sample x{};x.ms=now;x.values[0]=float(1+j%12);
        x.status=j%7?Status::valid:Status::timeout;
        x.mode_observed=j%7!=0;
        x.warning=(j%5==0 && x.mode_observed)?5:0;
        assert(a.record(i,x,Totals::collect,&totals) && b.record(i,x,nullptr,nullptr));
        auto &t=totals.slot[i];
        if(!t.good && !t.bad) t.first=now;
        t.last=now;
        if(x.status==Status::valid) {++t.good;t.sum+=x.values[0];}
        else ++t.bad;
        if(x.warning) ++t.warnings;
        ++accepted;
        if(j%101==0) {
            auto alternate=totals.origin<0?epoch+now:-1;
            assert(!a.window_clock(now,alternate,Totals::collect,&totals));
            assert(!a.window_clock(now+1,alternate,nullptr,nullptr));
            assert(!a.window_clock(now+1,10,Totals::collect,&totals));
        }
        for(int k=0;k<slots;++k) {
            auto &p=a.slot(k),&q=b.slot(k);
            assert(p.due_ms==q.due_ms && p.latest.ms==q.latest.ms && p.latest.status==q.latest.status &&
                   p.latest.skipped==q.latest.skipped && p.latest.values[0]==q.latest.values[0]);
        }
    }
    now+=36000000;
    a.advance(now,Totals::collect,&totals);
    assert(totals.total==accepted);
    printf("PASS aligned: %u samples in %u windows, eight deadlines unchanged across clock changes\n",accepted,totals.parts);
}
static void window_origin_tests() {
    constexpr int64_t epoch=1704067200000LL;
    struct Recording {
        ArchiveClock source;
        TimeBasis basis[12];
        int64_t stamp[12],end[12];
        unsigned count[12],used;
        static void append(const Snapshot &s,void *ctx) {
            auto &self=*static_cast<Recording *>(ctx);
            const auto &clock=self.source.projection();
            const auto j=self.used++;assert(j<12);
            self.stamp[j]=clock.date(s.end_ms);self.end[j]=s.end_ms;
            self.basis[j]=clock.basis(s.end_ms);
            self.count[j]=s.window.good;
            auto entry=encode_entry({1,self.stamp[j]<0?0:self.stamp[j],s,self.basis[j]});
            Stored reread{};
            assert(decode_entry(entry,reread));
            assert(reread.basis==self.basis[j]);
        }
    };
    for(int align=0;align<2;align++) {
        Recording h{};Clock source{};Poller p;
        auto c=defaults();c.sensors[0]={Protocol::ph,9,1,0,1,10};
        assert(p.configure(c,0)==Error::ok);
        auto see=[&](int64_t ms){return h.source.observe(p,source,ms,align,Recording::append,&h);};
        auto add=[&](int64_t ms) {
            Sample v{};v.status=Status::valid;v.ms=ms;v.values[0]=7;
            assert(p.record(0,v,Recording::append,&h));
        };
        assert(see(0));add(0);
        assert(source.adjust(3000,epoch+3000,false));
        assert(!see(2000));add(2000); // Earlier reply arrives after synchronization.
        assert(see(4000));add(4000);
        assert(source.adjust(5000,epoch+5000,false) && see(5000));
        assert(h.used==1 && h.stamp[0]<0 && h.basis[0]==TimeBasis::unsynced && h.count[0]==2);
        add(9000);
        assert(source.adjust(9001,epoch+7200000+9001,true));
        assert(see(12000));add(12000);
        assert(h.used==2 && h.basis[1]==TimeBasis::network && h.count[1]==2 && h.stamp[1]==epoch+9001);
        p.advance(20000,Recording::append,&h);
        assert(h.used==3 && h.basis[2]==TimeBasis::manual && h.count[2]==1 && h.end[2]==20000);
        add(21000);
        assert(source.adjust(21000,epoch+21000,false) && !see(21000));
        assert(see(21001) && h.used==4 && h.basis[3]==TimeBasis::manual);
        add(22000);
        source.remove_source(22500);
        assert(!see(22499) && see(23000) && h.end[4]==22500 && h.basis[4]==TimeBasis::network);
        add(23000);
        assert(!h.source.aligned() && source.adjust(24000,epoch+24000,false) && see(24000));
        assert(h.used==6 && h.basis[5]==TimeBasis::unsynced && h.source.aligned()==align);
        assert(see(86424000) && !h.source.aligned());

        // An identical network update can arrive between the scheduled
        // boundary and the next callback. Its anchor postdates the window.
        Recording late{};
        Poller drift;
        Clock tick{};
        assert(drift.configure(c,0)==Error::ok && tick.adjust(0,epoch,false));
        assert(late.source.observe(drift,tick,0,align,Recording::append,&late));
        Sample y{};y.ms=3000;y.status=Status::valid;y.values[0]=8;
        assert(drift.record(0,y,Recording::append,&late));
        assert(tick.adjust(10001,epoch+10001,false));
        assert(late.source.observe(drift,tick,10010,align,Recording::append,&late));
        drift.advance(10010,Recording::append,&late);
        assert(late.used==1 && late.stamp[0]==epoch+10000 && late.basis[0]==TimeBasis::network);
    }
    puts("PASS provenance: old clock, same-ms edge, late response, refresh, expiry, removal and stored basis");
}
static void timing_preference_tests() {
    for(int want=0;want<2;want++) {
        auto word=ArchiveTiming::word(want);
        bool wall=!want;
        assert(ArchiveTiming::read(word,wall) && wall==want);
        for(int b=0;b<32;++b) assert(!ArchiveTiming::read(word^(1u<<b),wall));
        for(int fault=0;fault<5;fault++) {
            ArchiveTiming live{};
            live.wall=!want;
            uint32_t memory=ArchiveTiming::word(!want),actual=0;
            unsigned writes=0,reads=0;
            bool saved=ArchiveTiming::persist(want,[&](uint32_t value){
                ++writes;
                if(fault==1) return false;
                if(fault!=2) memory=value;
                return true;
            },[&](uint32_t &value){
                ++reads;
                if(fault==3 || (fault==4 && reads==1)) return false;
                value=memory;return true;
            },actual);
            live.finish(want,saved,actual);
            assert(writes==1 && reads<=2 && saved==(fault==0 || fault==4));
            assert(live.wall==(saved?want:!want) && live.wanted==want);
            assert(live.state==(saved?TimingState::confirmed:TimingState::failed));
            bool reboot=false;
            assert(ArchiveTiming::read(memory,reboot));
            assert(reboot==((fault==1 || fault==2)?!want:want));
            if(!saved) {
                const bool retry=live.wanted;
                live.finish(retry,true,ArchiveTiming::word(retry));
                assert(live.wall==want && live.state==TimingState::confirmed);
            }
        }
    }
    puts("PASS all-instrument timing: both modes, invalid key, readback faults, retained retry target and restart");
}
static void test_restart_drain(){
    struct Pending {App *owner; Snapshot saved[slots]; int count;};
    auto capture=[](const Snapshot &s,void *ctx){
        auto &q=*static_cast<Pending *>(ctx);
        q.owner->archive_queued();
        assert(q.count<slots);
        q.saved[q.count++]=s;
    };
    for(int mode=0;mode<8;++mode) {
        auto cfg=defaults();
        cfg.sensors[0]={Protocol::ec,10,1,0,3,10};
        cfg.sensors[1]={Protocol::ph,9,1,0,3,10};
        Record banks[2]={pack(cfg,1),{}};
        static App pool[8];
        App &a=pool[mode];
        a.start(banks,false,true,0);
        a.storage(Media::writable);
        Pending q{&a,{},0};
        Update u{};u.state=Install::staged;
        Clock clock{};
        constexpr int64_t utc=1766200000000LL;
        assert(clock.adjust(0,utc,true));
        a.timing().wall=(mode%2==0);
        assert(a.sync_archive(clock,0,capture,&q));
        auto &d=a.screen();
        RestartDrain drain{};
        for(int i=0;i<4;i++){
            Sample s{};s.ms=3*i*1000;s.status=Status::valid;s.values[0]=4.75f;
            assert(a.accept(0,s,capture,&q));
        }
        a.advance(9900,capture,&q);
        if(mode==6) a.stored(false);
        assert(d.queued==0 && q.count==0 && a.poller().slot(0).window.good==4);
        assert(drain.begin(u,d,mode==6?Request::acknowledge:Request::restart,d.receipt(),9900));
        assert(!drain.commit(u,d,9900,true));
        Sample last{};last.ms=9901;last.status=Status::timeout;
        assert(a.accept(1,last,capture,&q));
        assert(drain.pause_poll(u,a,9901,capture,&q) && !q.count);
        assert(drain.pause_poll(u,a,9902,capture,&q));
        assert(q.count==2 && q.saved[0].window.good==4 && q.saved[1].window.errors==1);
        for(auto i=0;i<q.count;++i) {
            auto &s=q.saved[i];
            assert(s.end_ms==9902 && a.archive_clock().date(s.end_ms)==utc+9902);
            Stored decoded{};
            assert(decode_entry(encode_entry({9,utc+9902,s,TimeBasis::manual}),decoded));
        }
        assert(drain.pause_poll(u,a,9903,capture,&q) && q.count==2);
        assert(!drain.commit(u,d,9904,true));
        a.archive_done(AppendResult::confirmed);
        if(mode==1 || mode==2) {
            if(mode==1) a.storage(Media::write_error);
            int64_t wake=mode==2?9900+RestartDrain::limit_ms:9920;
            assert(!drain.pause_poll(u,a,wake,capture,&q) && u.state==Install::staged);
            assert(d.queued==1 && !d.lost);
            a.archive_done(AppendResult::confirmed);
            assert(!drain.commit(u,d,wake+1,true) && d.records==2);
            Sample s{};s.ms=15000;s.status=Status::valid;
            assert(a.accept(0,s,capture,&q));
            a.advance(20000,capture,&q);
            assert(q.count==3 && q.saved[2].end_ms==20000 && q.saved[2].window.good==1);
            continue;
        }
        a.archive_done(mode==3?AppendResult::uncertain:AppendResult::confirmed);
        if(mode==4) a.audit_state(AuditState::failed,1);
        if(mode==5) a.stored(false);
        if(mode==3 || mode==4 || mode==5) {
            assert(!drain.commit(u,d,9930,true) && u.state==Install::staged);
            assert(!drain.begin(u,d,Request::restart,{},9931));
            continue;
        }
        assert(!drain.commit(u,d,9930,false));
        assert(drain.commit(u,d,9940,true) && !drain.commit(u,d,9941,true));
        assert(drain.pause_poll(u,a,16000,capture,&q) && d.records==2);
    }
    puts("PASS: upgrade closes both short windows, guards in-flight reply, retries no duplicate, timeout resumes");
}
static void step_waits() {
    auto c=defaults();
    for(int i=0;i<3;i++) {
        c.bindings[i]={Load::pump,Contact::no,Guard::none};
        c.commands[i]={uint8_t(1+i),100,uint16_t(2+i)};
    }
    auto &r=c.rules[0];
    r.trigger=Trigger::interval;r.interval_s=5;r.mask=7;r.enabled=1;r.sequence=1;r.pause_s=5;
    assert(validate(c)==Error::ok);

    auto old=pack(c,78);
    r.gaps[0]=31;
    assert(validate(c)==Error::ok);
    Schedule s(c,r);
    assert(s.offset[0]==0 && s.offset[1]==7 && s.offset[2]==40 && s.total==44);
    auto rec=pack(c,79);
    Config decoded{};
    uint32_t gen;
    assert(rec.bytes[4]==18 && unpack(rec,decoded,gen) && gen==79 && same_config(c,decoded));
    Installation copy{},restored{};copy.cfg=c;strcpy(copy.code,"B22");
    auto img=InstallImage::encode(copy);
    assert(img.decode(restored) && same_config(c,restored.cfg));
    Engine engine{};
    int8_t di[2]={0,0};Sample samples[slots]{};
    for(int ms=0;ms<=49500;++ms){
        const auto &v=engine.evaluate(c,samples,di,ms,0);
        const int t=ms-5000;
        for(int j=0;j<3;++j) {
            int start=j==0?0:j==1?7000:40000;
            bool active=t>=start && t<start+1000*(2+j);
            assert(v.duty[j]==(active?100:0));
        }
    }

    // A uniform plan still serializes exactly as it did before independent waits.
    r.gaps[0]=0;
    auto again=pack(c,78);
    assert(again.size()==config_size && !memcmp(&again,&old,sizeof old));
    const unsigned bad_values[]={6,3602,65535};
    for(unsigned bad:bad_values) {
        r.gaps[0]=uint16_t(bad);
        assert(validate(c)!=Error::ok && !unpack(pack(c,77),decoded,gen));
    }
    r.gaps[0]=0;r.gaps[1]=1;
    assert(validate(c)!=Error::ok);
    r.gaps[1]=0;r.sequence=0;r.pause_s=0;r.gaps[0]=1;
    assert(validate(c)!=Error::ok);
    r.mask=63;r.pause_s=3600;
    r.gaps[1]=4;r.gaps[2]=60;r.gaps[3]=0;
    for(int i=0;i<channels;++i) c.commands[i].seconds=uint16_t(i+1);
    const unsigned expected[]={0,3600,0,3,59,3600};
    for(int rank=1;rank<=720;++rank) {
        r.sequence=uint16_t(rank);
        Schedule trial(c,r);
        assert(trial.count==6 && trial.rank()==rank && Order::valid(r));
        unsigned elapsed=0;
        for(int k=0;k<6;++k) {
            int j=trial.id[k];elapsed+=expected[k];
            assert(trial.offset[k]==elapsed);
            elapsed+=j+1;
        }
        assert(elapsed==trial.total);
    }
    puts("step waits: 49501 ticks, 720 orders, old/new records and backup OK");
}
// A chronological log per field is independent of the production wrap math.
static void meter_history_test() {
    MeterHistory ring{};
    constexpr int trials=history*3+7;
    static Point points[width][trials];
    auto same=[](Point a,Point b) {
        assert(a.ms==b.ms && a.valid==b.valid && !memcmp(&a.value,&b.value,sizeof(float)));
    };
    for(unsigned mask=0;mask<(1u<<width);++mask) {
        for(int i=0;i<trials;++i) {
            Sample s{};
            s.ms=(1LL<<44)+int64_t(i)*3000+i/5;
            s.status=i%17==7?Status::timeout:Status::valid;
            for(int j=0;j<width;j++) {
                s.values[j]=i%13?float(i*13-33*j)/7:-0.0f;
                points[j][i]={s.ms,s.values[j],s.status==Status::valid};
            }
            ring.push(s,uint8_t(mask));
            if(i%9 && i!=history && i!=trials-1) continue;
            auto snapshot=ring;
            ring={};
            assert(!snapshot[-1].used && !snapshot[width].used);
            for(int j=0;j<width;j++) {
                auto field=snapshot[j];
                int n=(mask&(1u<<j))?(i<history?i+1:history):0;
                assert(field.used==n);
                same(field.at(-1),{});same(field.at(n),{});
                for(int k=i+1-n;k<=i;k++) {
                    Point p=points[j][k];
                    same(field.at(k-i-1+n),p);
                    same(field.preceding(p.ms,3),p.valid?p:Point{});
                    same(field.preceding(p.ms+2999,3),p.valid?p:Point{});
                }
                assert(!field.preceding(s.ms+3000,3).valid);
            }
            ring=snapshot;
        }
    }
    puts("PASS: live history all masks, copied frames, gaps, expiry and wraparound");
}
int main() {
    meter_history_test();
    rtu_boundaries();
    step_waits();
    test_restart_drain();
    timing_preference_tests();
    window_origin_tests();
    aligned_poll_tests();
    trial_tests::check_saved_trials();
    commissioning_tests();
    {
        MeterEvidence e{};char out[MeterEvidence::capacity];Sensor s[slots]{};
        e.describe(s,out);assert(!strcmp(out,"-"));
        s[1]={Protocol::ph,9,7,0,3,10};Sample sample{};sample.status=Status::valid;e.completed(1,sample);
        sample.status=Status::timeout;sample.skipped=2;e.completed(1,sample);
        Snapshot w{};w.index=1;e.written(w);
        e.describe(s,out);assert(!strcmp(out,"9:2:3:10:1:0:2"));
        w.window.good=1;e.written(w);e.describe(s,out);assert(!strcmp(out,"9:2:3:10:1:1:2"));
        for(int i=0;i<slots;i++) {
            s[i]={Protocol::ec,uint8_t(247-i),31,0,3600,36000};
            e.read[i]=e.saved[i]=e.skipped[i]=UINT32_MAX;e.completed(i,sample);
        }
        e.describe(s,out);
        assert(strstr(out,",240:1:3600:36000:4294967295:4294967295:4294967295"));
        puts("PASS: per-meter scheduled polls and valid persisted windows across eight slots");
    }
    fields_test();
    projection_tests();
    {
        static Display d{};
        auto &f=d.firmware;
        auto ready=[&](){return maintenance_ready(d,f,d.health,false,false);};
        f.known=true;
        assert(ready()==Install::locked);
        f.signed_update=true;
        assert(ready()==Install::storage);
        d.medium=Media::writable;
        assert(ready()==Install::pause);
        d.hold.request(Pause::manual);d.decision.stopped=true;
        assert(ready()==Install::pause);
        d.hold.confirm(Pause::manual,false);assert(ready()==Install::pause);
        d.hold.request(Pause::manual);d.hold.confirm(Pause::manual,true);assert(ready()==Install::idle);
        d.hold.requested=Pause::active;assert(ready()==Install::pause);
        d.hold.requested=Pause::manual;d.decision.stopped=false;assert(ready()==Install::pause);
        d.decision.stopped=true;d.config.rules[3].enabled=1;assert(ready()==Install::plans);
        d.config.rules[3].enabled=0;
        d.pin_fault=2;assert(ready()==Install::locked);d.pin_fault=0;
        d.health.reset=PowerReset::glitch;assert(ready()==Install::power);
        d.health.reset=PowerReset::none;
        assert(maintenance_ready(d,f,d.health,true,false)==Install::sharing);
        assert(maintenance_ready(d,f,d.health,false,true)==Install::busy);
        d.save=SaveState::pending;assert(ready()==Install::busy);
        d.save=SaveState::ok;assert(ready()==Install::idle);
        puts("PASS: maintenance requires verified pause, disabled plans, inactive transfers and safe startup");
    }
    {
        uint8_t hash[32]{};
        Candidate c{};
        c.bytes=8192;c.prefix[0]=0xe9;c.prefix[1]=6;c.prefix[12]=18;
        memcpy(c.prefix+32,"\x32\x54\xcd\xab",4);memcpy(c.prefix+80,"hydrocore_7b",13);
        memcpy(c.prefix+48,"1.0.2",6);c.prefix[176]=1;
        assert(c.inspect("1.0.1",hash)==Install::preview);
        assert(c.inspect("1.0.2",hash)==Install::version && c.inspect("1.0.3",hash)==Install::version);
        assert(c.inspect("0.1.0-dev",hash)==Install::version);
        assert(!release_id("001.1.2",8) && !release_id("1.2.3",5) && !release_id("1.2.",5));
        assert(!release_id("1.0.10000",10) && !release_id("0.0.0",6));
        assert(release_id("9999.9999.9999",15)==999999999999ULL);
        auto bad=c;
        int positions[]={0,1,12,13,32,80,92};
        for(int k:positions) {bad=c;bad.prefix[k]^=0xff;assert(bad.inspect("1.0.0",hash)==Install::invalid);}
        bad=c;bad.bytes=Candidate::capacity+4096;assert(bad.inspect("1.0.0",hash)==Install::invalid);
        bad=c;bad.prefix[176]=0;assert(bad.inspect("1.0.0",hash)==Install::version);
        struct Source {
            bool short_file=false,tail=false;
            bool read(uint8_t *,size_t) {return !short_file;}
            Install end_result() {return tail?Install::changed:Install::idle;}
        } input;
        struct Target {
            bool start_ok=true,full=false,aborted=false,verified=false;
            size_t bytes=0;
            unsigned percent=0;
            Install result=Install::staged;
            bool start(size_t n){assert(n==8192);return start_ok;}
            bool write(const uint8_t *,size_t n) {bytes+=n;return !full;}
            void progress(unsigned n){assert(percent<=n && n<=99);percent=n;}
            void abort(){aborted=true;}
            Install finish(const Candidate &){assert(bytes==8192 && percent==99);verified=true;return result;}
        } target;
        uint8_t buffer[512]{};
        auto run=[&](){return transfer(c,c,input,target,buffer,sizeof(buffer));};
        assert(transfer(c,bad,input,target,buffer,sizeof(buffer))==Install::changed && !target.bytes);
        target.start_ok=false;assert(run()==Install::partition && !target.bytes);
        target={};target.full=true;assert(run()==Install::io && target.aborted && !target.verified);
        target={};input.short_file=true;assert(run()==Install::io && target.aborted && !target.verified);
        target={};input={};input.tail=true;assert(run()==Install::changed && target.aborted && !target.verified);
        target={};input={};target.result=Install::signature;assert(run()==Install::signature && target.verified);
        target={};assert(run()==Install::staged && !target.aborted);
        Update u{};assert(u.allows(Request::inspect) && !u.allows(Request::install));
        u.state=Install::preview;assert(u.allows(Request::install) && u.allows(Request::close));
        u.state=Install::writing;assert(!u.allows(Request::close) && !u.allows(Request::restart));
        u.state=Install::staged;assert(u.allows(Request::restart) && !u.allows(Request::install));
        static App recorder;
        Record banks[2]={pack(defaults(),1),{}};
        recorder.start(banks,false,true,0);
        recorder.storage(Media::writable);
        auto &screen=recorder.screen();
        auto ok=[&](Request r,RestartReceipt seen={}) {return screen.accept_update(u,r,seen);};
        assert(ok(Request::restart) && !ok(Request::acknowledge));
        recorder.archive_queued();
        for(int i=0;i<48;++i) recorder.archive_queued();
        recorder.storage(Media::write_error);
        assert(!ok(Request::restart) && ok(Request::retry_media));
        recorder.storage(Media::writable);recorder.archive_done(AppendResult::confirmed);
        assert(screen.backlogged && screen.queued==48 && !ok(Request::restart));
        while(screen.queued) recorder.archive_done(AppendResult::confirmed);
        assert(!screen.backlogged && screen.records==49 && ok(Request::restart));
        recorder.stored(false);
        auto earlier=screen.receipt();
        assert(!ok(Request::restart) && ok(Request::acknowledge,earlier));
        recorder.archive_queued();
        assert(!ok(Request::acknowledge,earlier));
        recorder.archive_done(AppendResult::uncertain);
        assert(!ok(Request::acknowledge,earlier));
        assert(screen.lost==2 && screen.missed==1 && screen.unconfirmed==1);
        assert(ok(Request::acknowledge,screen.receipt()));
        recorder.storage(Media::full);
        assert(!ok(Request::acknowledge,earlier));
        static Display queued_log{};
        queued_log.medium=Media::writable;
        queued_log.log.produced=1;
        assert(!queued_log.accept_update(u,Request::restart,{}));
        queued_log.log_accounted=1;
        assert(queued_log.accept_update(u,Request::restart,{}));
        puts("PASS: archive status, delayed drain, pending decision and stale restart approval");
        u.state=Install::uncertain;assert(!u.allows(Request::restart) && !u.allows(Request::close));
        puts("PASS: package identity, version policy, file changes, streaming failures and restart gate");
    }
    {
        Trial boot;
        Startup ok{true,true,true,true,true,true,true,Install::idle,Transfer::verified};
        auto problem=ok;problem.transfer=Transfer::missing;
        assert(problem.check()==Blocker::note);
        problem.transfer=Transfer::changed;
        assert(problem.check()==Blocker::changed);
        uint8_t first[32]{1},second[32]{2},third[32]{3};
        TrialNote note;
        auto cfg=defaults();
        auto stamp=ConfigStamp::read(Saved{cfg,12,1},pack(cfg,12));
        note.stage(first,second,stamp);
        assert(note.result(first,second,true,false)==TrialReceipt::none);
        assert(!note.matches(second,first) && !note.matches(first,third));
        for(unsigned bit=0;bit<sizeof(note)*8;bit++) {
            auto broken=note;broken.bytes[bit/8]^=1u<<(bit%8);
            assert(broken.enter(first,second,stamp)==Transfer::missing);
        }
        auto changed=stamp;changed.crc++;
        auto copy=note;assert(copy.enter(first,second,changed)==Transfer::changed);
        copy=note;assert(copy.enter(first,second,{})==Transfer::changed);
        changed=stamp;changed.slot=1;copy=note;assert(copy.enter(first,second,changed)==Transfer::changed);
        changed=stamp;changed.generation++;copy=note;assert(copy.enter(first,second,changed)==Transfer::changed);
        assert(note.enter(first,second,stamp)==Transfer::verified);
        assert(note.enter(first,second,stamp)==Transfer::missing);
        assert(note.result(first,second,false,true)==TrialReceipt::interrupted);
        note.mark(Progress::manual);
        assert(note.result(first,second,true,false)==TrialReceipt::manual);
        assert(note.result(first,second,false,true)==TrialReceipt::interrupted);
        note.mark(Progress::timeout);
        assert(note.result(first,second,true,false)==TrialReceipt::timeout);
        assert(note.result(first,second,false,false)==TrialReceipt::none);
        assert(note.result(first,third,true,false)==TrialReceipt::none);
        note.stage(first,second,{});
        assert(note.enter(first,second,{})==Transfer::verified);
        puts("PASS: trial continuity through blank, changed and corrupt records, matching rollback only");
        Install rejected[]={Install::pause,Install::plans,Install::locked};
        for(auto cause:rejected) {
            boot.begin(0);
            for(int ms=0;ms<=15000;ms+=500) boot.tick(ms,ok);
            assert(boot.choose(true));
            auto bad=ok;bad.maintenance=cause;
            boot.tick(15100,bad);
            assert(boot.info.blocker==(cause==Install::plans?Blocker::plans:Blocker::pause));
            assert(!boot.choose(true));
            for(int ms=15500;ms<=31000;ms+=500) boot.tick(ms,ok);
            assert(boot.info.phase==BootPhase::testing && boot.choose(false));
            boot.tick(31100,ok);assert(boot.info.phase==BootPhase::reverting);
        }
        puts("PASS: trial rechecks maintenance conditions after touch and drops stale approval");
        boot.begin(0);
        assert(!boot.choose(true));
        for(int ms=0;ms<=15000;ms+=500) boot.tick(ms,ok);
        assert(boot.choose(true) && !boot.choose(false));
        auto fault=ok;fault.config=false;boot.tick(15100,fault);
        assert(boot.info.phase==BootPhase::testing && boot.info.blocker==Blocker::config && !boot.choose(true));
        for(int ms=15500;ms<=30500;ms+=500) boot.tick(ms,ok);
        assert(boot.choose(true));boot.tick(30700,ok);
        assert(boot.info.phase==BootPhase::accepting);
        boot.finish(false);assert(boot.info.phase==BootPhase::service);
        boot.begin(0);boot.tick(120000,ok);
        assert(boot.info.phase==BootPhase::reverting);
        boot.begin(0);fault=ok;fault.fallback=false;boot.tick(1,fault);
        assert(!boot.choose(false));boot.tick(120001,fault);
        assert(boot.info.phase==BootPhase::service);
        boot.begin(0);boot.tick(0,ok);boot.tick(16000,ok);assert(!boot.choose(true));
        boot.tick(15000,ok);assert(boot.info.phase==BootPhase::reverting);
        boot.begin(0);
        for(int ms=0;ms<=119500;ms+=500) boot.tick(ms,ok);
        assert(boot.choose(true));boot.tick(120000,ok);
        assert(boot.info.phase==BootPhase::reverting);
        puts("PASS: boot trial health, stale confirmation, missing fallback, timeout and time reversal");
    }
    emblem_test();
    inspection_test();
    extern void control_tests();
    control_tests();
    storage_tests();
    capacity_test();
    journal_tests();
    {
        // An address transaction needs eight RTU exchanges plus the write settle time.
        // An idle instant on a shared bus does not mean we can finish before the next poll.
        auto reserve_at=[](int period,int64_t now,bool expected,bool pending) {
            Config cfg=defaults();
            if(period) cfg.sensors[0]={Protocol::ec,10,1,0,uint16_t(period),20};
            Poller polls;assert(polls.configure(cfg,0)==Error::ok);
            Sample ok{};ok.status=Status::valid;
            if(period) assert(polls.record(0,ok,nullptr,nullptr));
            Discovery gate{};
            Probe q{ProbeMode::assign,{Protocol::ph,9,1,0,3,10},9600,13};
            assert(gate.start({ProbeMode::read,q.sensor,q.baud},0));
            gate.record(ok);
            assert(gate.start(q,0));
            assert(gate.reserve(polls,now)==expected);
            assert(gate.busy==pending);
            if(!pending) assert(gate.change==(now<0?Change::expired:Change::blocked));
        };
        reserve_at(0,1,true,true);
        reserve_at(1,1,false,true);
        reserve_at(1,5000,false,false);
        assert(address_preflight()==7200);
        reserve_at(16,1999,true,true);
        reserve_at(16,2000,false,true);
        reserve_at(0,-1,false,false);
        puts("PASS: assign waits for a complete RTU transaction slot or exits without writing");
    }
    {
        struct Slow {
            TestBus bus{};
            int64_t now=59500;
            int64_t write_ms=-1;
            static int tx(const uint8_t (&q)[8],uint8_t (&r)[64],uint32_t rate,void *ctx,const AddressWindow &w) {
                auto &s=*static_cast<Slow*>(ctx);
                if(q[1]==6) {
                    if(int stop=w.gate(s.now)) return stop;
                    s.write_ms=s.now;
                }
                int n=TestBus::run(q,r,rate,&s.bus);
                s.now+=n?10:500;
                return n;
            }
        } sim;
        Discovery gate{};Poller poll{};
        assert(poll.configure(defaults(),0)==Error::ok);
        Probe q{ProbeMode::assign,{Protocol::ph,9,1,0,3,10},9600,13};
        assert(gate.start({ProbeMode::read,q.sensor,q.baud},0));
        gate.record(sim.bus.read(q.sensor,q.baud,0));
        assert(gate.start(q,sim.now) && gate.reserve(poll,sim.now) && gate.recent(sim.now));
        auto result=change_address(q,Slow::tx,&sim,{gate.result.ms,sim.now});
        printf("FC06 after 59500 ms wait: write_ms=%lld writes=%u result=%u\n",
               (long long)sim.write_ms,sim.bus.writes,unsigned(result));fflush(stdout);
        assert(!sim.bus.writes && sim.write_ms<0 && result==Change::expired);
        const int waits[]={0,52799,52800,56970,56971,59999,60000,60001},delay[]={0,3030,7200,7201},edge_at[]={56970,56971};
        for(int i=1;i<=3;++i) for(auto t:waits)
        for(auto elapsed:delay) {
            TestBus link{};
            link.preflight_ms=elapsed;
            q.sensor.protocol=Protocol(i);q.sensor.address=link.addresses[i];
            auto outcome=change_address(q,TestBus::assign,&link,{0,t});
            auto expected=t+elapsed>60000?Change::expired:elapsed>7200?Change::delayed:Change::verified;
            assert(outcome==expected && link.writes==unsigned(expected==Change::verified));
        }
        for(int t:edge_at) {
            Slow edge{};edge.now=t;
            auto status=change_address(q,Slow::tx,&edge,{0,t});
            assert((t==56970 && edge.write_ms==60000 && edge.now>60000 && status==Change::verified) ||
                   (t==56971 && edge.write_ms<0 && status==Change::expired));
        }
        AddressWindow w{0,100};
        assert(w.gate(99)==AddressWindow::expired && w.gate(INT64_MAX)==AddressWindow::expired);
        puts("PASS: 96 FC06 dispatch boundaries, rollback and delayed post-write confirmation");
    }
    for(int i=1;i<=3;i++) {
        TestBus bus;
        Probe q{ProbeMode::assign,{Protocol(i),bus.addresses[i],1,0,3,10},9600,13};
        Discovery gate{};
        assert(!gate.start(q));
        assert(gate.start({ProbeMode::read,q.sensor,q.baud}));
        Sample ok{};ok.status=Status::valid;gate.record(ok);
        assert(!gate.start(q) && !gate.start(q,60001));
        auto altered=q;altered.sensor.selected=2;assert(!gate.start(altered,1));
        assert(gate.start(q,60000) && !gate.start({}));
        assert(!gate.recent(60001) && !gate.recent(-1));
        auto cfg=defaults();
        assert(allow_address(q,cfg));
        cfg.sensors[1]=q.sensor;assert(!allow_address(q,cfg));
        cfg.sensors[1].address=q.destination;assert(!allow_address(q,cfg));
        cfg=defaults();cfg.rules[0].enabled=true;assert(!allow_address(q,cfg));
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::verified && bus.writes==1 && bus.addresses[i]==13);
        assert(bus.read(q.sensor,9600,123).status==Status::timeout);
        auto moved=q.sensor;moved.address=13;
        assert(bus.read(moved,9600,123).status==Status::valid);
        assert(bus.read(moved,19200,123).status==Status::timeout);
        auto other=moved;other.protocol=i==1?Protocol::ph:Protocol::ec;
        assert(bus.read(other,9600,123).status==Status::exception);
        bus.offline=true;assert(bus.read(moved,9600,123).status==Status::timeout);
        bus={};bus.residue=true;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::occupied && !bus.writes);
        bus={};bus.no_echo=true;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::observed && bus.writes==1 && bus.after_write_reads==7);
        bus={};bus.ghost=true;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::uncertain && bus.writes==1);
        assert(bus.after_write_reads==3);
        gate.finish(Change::uncertain);
        auto recheck=q;recheck.mode=ProbeMode::recheck;
        auto mismatch=recheck;++mismatch.destination;
        assert(!gate.start(mismatch,61000) && gate.start(recheck,61000));
        Poller empty{};assert(empty.configure(defaults(),0)==Error::ok);
        assert(gate.reserve(empty,61000) && !gate.start({},61000));
        bus.ghost=false;
        assert(change_address(recheck,TestBus::assign,&bus,{0,61000})==Change::observed &&
               bus.writes==1 && bus.after_write_reads==10);
        gate.finish(Change::observed);
        assert(!gate.start(recheck,62000) && !gate.start(q,62000));
        bus={};bus.silence_after=true;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::uncertain && bus.writes==1 && bus.after_write_reads==7);
        bus={};bus.wrong_code=true;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::source && !bus.writes);
        bus={};q.destination=bus.addresses[i==1?2:1];
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::occupied && !bus.writes);
        q.destination=0;
        assert(change_address(q,TestBus::assign,&bus,{0,0})==Change::blocked && !bus.writes);
    }
    puts("PASS: isolated meter address preflight, one write, echo loss, new and old readback");
    Discovery d{};
    assert(d.start({ProbeMode::scan,{},9600}) && !d.start({ProbeMode::scan,{},9600}));
    for(int i=1;i<=247;i++) {
        assert(d.request.sensor.address==i);
        Sample resp{};resp.status=i==1?Status::exception:i==247?Status::valid:Status::bad_crc;
        d.record(resp);
    }
    assert(!d.busy && d.count==2 && d.found[0]==1 && d.found[1]==247);
    {
        Probe part{ProbeMode::scan,{},9600};
        auto blank=defaults();
        part.baud=19200;assert(allow_scan(part,blank));
        blank.sensors[0]={Protocol::ec,10,31,0,3,10};
        assert(!allow_scan(part,blank));
        part.baud=blank.baud;assert(allow_scan(part,blank));
        auto trial=part;trial.mode=ProbeMode::read;trial.baud=19200;
        auto active=blank;active.rules[0].enabled=active.rules[0].count=1;
        assert(!allow_trial(trial,active));
        assert(allow_trial(trial,blank));
        trial.baud=blank.baud;assert(allow_trial(trial,active));
        part.first=0;assert(!d.start(part) && !part.span());
        part.first=8;part.last=7;assert(!d.start(part) && !part.span());
        part.last=248;assert(!d.start(part));
        part.first=247;part.last=247;assert(part.span()==1 && d.start(part,0));
        assert(d.request.sensor.address==247 && d.cursor==247);
        Sample reply{};reply.status=Status::valid;
        d.record(reply);d.record(reply);
        assert(!d.busy && d.checked==1 && d.count==1 && d.found[0]==247);
        part.first=8;part.last=10;assert(d.start(part,0) && !d.count && !d.checked);
        reply.status=Status::bad_crc;d.record(reply);
        reply.status=Status::exception;d.record(reply);
        assert(d.count==1 && d.found[0]==9 && d.cursor==10 && d.busy);
        assert(d.start({}) && !d.busy);
        d.record(reply);assert(d.checked==2 && d.count==1);
        part.first=1;part.last=1;assert(d.start(part,0));
        reply.status=Status::timeout;d.record(reply);
        assert(!d.busy && !d.count && d.checked==1 && d.request.sensor.address==1);
        puts("PASS: bounded address lookup, 1, 247, cancellation, invalid ranges, exceptions and stale frames");
    }
    assert(d.start({ProbeMode::scan,{},9600}));
    assert(d.start({}) && !d.busy);
    d.record({});assert(!d.count);
    {
        auto setup=defaults();auto &sensor=setup.sensors[0];
        sensor={Protocol::ph,9,7,0,3,10};
        Poller polls;assert(polls.configure(setup,0)==Error::ok);
        Sample answer{};answer.status=Status::valid;
        assert(polls.record(0,answer,nullptr,nullptr));
        assert(d.start({ProbeMode::scan,{},9600},2199));
        assert(d.reserve(polls,2199) && !d.reserve(polls,2200) && !d.reserve(polls,2999));
        answer.ms=3020;
        assert(polls.record(0,answer,nullptr,nullptr) && d.reserve(polls,3021));
        answer.ms=3100;answer.status=Status::nonfinite;d.record(answer);
        assert(d.count==1 && d.checked==1 && d.cursor==2);
        assert(!d.reserve(polls,8099) && d.busy);
        assert(!d.reserve(polls,8100) && !d.busy && d.crowded && d.count==1 && d.checked==1);
        Probe read{ProbeMode::read,sensor,setup.baud};
        assert(d.start(read,8101) && !d.crowded && !d.reserve(polls,13101) && d.crowded);
        assert(!d.matches(sensor,setup.baud,13101));
        answer.ms=13102;answer.status=Status::valid;
        assert(polls.record(0,answer,nullptr,nullptr));
        assert(d.start(read,13103) && d.reserve(polls,13103));
        answer.ms=13104;d.record(answer);
        assert(d.matches(sensor,setup.baud,73104) && !d.matches(sensor,setup.baud,73105));
        sensor.selected=1;
        assert(!d.matches(sensor,setup.baud,13105));
        puts("PASS: scan yields to next poll, per-frame timeout retains partial addresses, trial identity and expiry");
    }
    puts("PASS: sequential address read, no broadcast, exception evidence, cancel");
    const uint8_t check[] = "123456789";
    assert(crc(check,9)==0x4b37);
    Config cfg = defaults();
    Poller p;
    assert(p.configure(cfg,0)==Error::ok && p.due(100)==-1);
    auto &a = cfg.sensors[0];
    a = {Protocol::ph,9,7,0,3,10};
    auto &b = cfg.sensors[1];
    b = {Protocol::ec,10,31,0,3,10};
    assert(p.configure(cfg,0)==Error::ok);
    uint8_t req[8];
    assert(request(a, req));
    assert(req[0]==9 && req[1]==3 && req[3]==1 && req[5]==8 && !crc(req,8));
    assert(p.due(0)==0);
    uint8_t packet[21] = {9,3,16,0,0,0x41,0,0,0,0xc0,0x20,0,0,0x41,0x80};
    finish(packet, sizeof(packet));
    Sample s = decode(a,packet,21,0);
    assert(s.status==Status::valid && s.values[0]==8 && s.values[1]==-2.5f && s.values[2]==16);
    assert(freshness(s,a,6001)==Status::stale && freshness(s,a,100)==Status::valid);
    assert(p.record(0,s,save,nullptr) && p.due(0)==1);
    assert(!p.record(0,s,save,nullptr));
    assert(decode(b,packet,21,0).status==Status::wrong_slave);
    for(size_t i=0;i<21;++i) assert(decode(a,packet,i,0).status!=Status::valid);
    for(size_t i=0;i<21;++i) for(int j=0;j<8;++j) {
        packet[i] ^= 1u<<j;
        assert(decode(a,packet,21,0).status==Status::bad_crc);
        packet[i] ^= 1u<<j;
    }
    assert(s.mode_observed && s.mode==0);
    packet[15]=2;packet[16]=4;packet[18]=1;finish(packet,sizeof(packet));
    auto orp=decode(a,packet,sizeof(packet),1);
    assert(orp.status==Status::orp && orp.warning==0x204 && orp.mode==1);
    Window bad{};bad.add(orp,a.selected);assert(bad.errors==1 && !bad.good);
    packet[17]=1;finish(packet,sizeof(packet));
    assert(decode(a,packet,sizeof(packet),2).status==Status::mode);
    packet[17]=packet[18]=0;finish(packet,sizeof(packet));
    assert(decode(a,packet,sizeof(packet),3).status==Status::valid);
    uint8_t legacy[17]={9,3,12};finish(legacy,sizeof(legacy));
    assert(decode(a,legacy,sizeof(legacy),3).status==Status::malformed);
    puts("PASS: reject ORP, unknown measurement mode and incomplete pH profile");
    packet[5]=0x7f; packet[6]=0x80; finish(packet,21);
    assert(decode(a,packet,21,0).status==Status::nonfinite);
    uint8_t error[5] = {9,0x83,2};
    finish(error,5);
    assert(decode(a,error,5,0).exception==2);
    assert(p.record(0,decode(a,nullptr,0,3010),save,nullptr));
    s.ms=6020; s.values[0]=6;
    assert(p.record(0,s,save,nullptr));
    s.ms=10000;
    assert(p.record(0,s,save,nullptr));
    assert(calls==1 && latest.window.errors==1 && latest.window.good==2 && latest.window.sum[0]==14);
    assert(latest.window.low[0]==6 && latest.window.high[0]==8 && latest.window.last[0]==6);
    assert(p.slot(0).window.good==1 && p.slot(0).window.start_ms==10000 && p.slot(0).due_ms==12000);
    p.advance(50000000000LL,save,nullptr);
    assert(calls==2 && p.slot(0).window.start_ms==50000000000LL);
    assert(!p.record(0,s,save,nullptr));
    b.address=9; assert(p.configure(cfg,1)==Error::duplicate);
    assert(p.config().sensors[1].address==10);
    b.address=248; assert(validate(cfg)==Error::bad_address);
    b.address=10; b.selected=0; assert(validate(cfg)==Error::no_parameters);
    b.selected=31; a.period_s=0; assert(validate(cfg)==Error::bad_window);
    a.period_s=b.period_s=1; assert(validate(cfg)==Error::overloaded);
    MeterHistory ring{};
    auto push=[&](int64_t ms,float v,bool good) {
        Sample s{};s.ms=ms;s.values[0]=v;s.status=good?Status::valid:Status::waiting;
        ring.push(s,1);
    };
    for(int i=0;i<400;i++) push(i,1,true);
    auto t=ring[0];
    assert(!t.at(-1).valid && t.at(0).ms==280 && t.at(history-1).ms==399 && !t.at(history).valid);
    assert(!t.preceding(279,1).valid && t.preceding(298,1).ms==298);
    push(1000,3,true);push(2400,0,false);push(2600,5,true);
    t=ring[0];
    assert(t.preceding(1999,1).value==3 && !t.preceding(2000,1).valid);
    assert(!t.preceding(2599,3).valid && t.preceding(2600,3).value==5);
    puts("PASS: live cursor avoids future points, stale readings and gaps");
    puts("PASS: RTU, scheduling, window boundaries, bad input and history rollover");
}
