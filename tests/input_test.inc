#include "manual.hpp"
#include "catalog_refresh.hpp"
#include "archive.hpp"
#include "catalog_history_test.inc"
static void commissioning_tests() {
    static Catalog lib;
    static uint8_t raw[Catalog::capacity];
    lib.read(fopen("HC7MAP.BIN","rb"),raw);
    assert(lib.size()==2 && !lib.broken);
    catalog=&lib;
    Sensor s{Protocol(8),1,3,0,3,10};
    TestBus bus;
    auto v=bus.read(s,9600,100);
    assert(bus.last.tx[1]==4 && v.status==Status::valid && fabs(v.values[0]-123.4f)<.001f && fabs(v.values[1]+12.3f)<.001f);
    assert(!strcmp(lookup(s.protocol)->field[1].unit,"°C"));
    bus.corrupt=true;assert(bus.read(s,9600,101).status!=Status::valid);
    Probe q{ProbeMode::assign,s,9600,42};
    assert(!allow_address(q,defaults()));
    {
        TestBus conflict,lost;lost.no_echo=true;
        Probe write{ProbeMode::assign,{Protocol::ph,9,1,0,3,10},9600,1};
        assert(conflict.read(s,9600,100).status==Status::valid);
        auto occupied=change_address(write,TestBus::assign,&conflict,{100,200});
        write.destination=12;
        auto missing=change_address(write,TestBus::assign,&lost,{100,200});
        printf("FC04 fixture conflict result %u writes %u; lost echo result %u reads %u\n",
               unsigned(occupied),conflict.writes,unsigned(missing),lost.after_write_reads);fflush(stdout);
        TestBus exchanged;
        Probe old{ProbeMode::assign,{Protocol::ec,10,1,0,3,10},9600,13};
        assert(exchanged.read(old.sensor,9600,100).status==Status::valid);
        exchanged.addresses[1]=14;exchanged.addresses[3]=10;
        auto swapped=change_address(old,TestBus::assign,&exchanged,{100,200});
        printf("EC replaced by corrosion instrument: %u writes %u at %u\n",
               unsigned(swapped),exchanged.writes,exchanged.addresses[3]);fflush(stdout);
        assert(occupied==Change::occupied && !conflict.writes && lost.after_write_reads==unsigned(address_preflight()/800-2));
        assert(swapped==Change::source && !exchanged.writes && exchanged.addresses[3]==10);
        TestBus subset,dupe;
        old.sensor={Protocol::corrosion,8,1,0,3,10};
        assert(subset.read(old.sensor,9600,100).status==Status::valid);
        subset.sub_reads=true;subset.addresses[1]=8;subset.addresses[3]=15;
        assert(subset.read(old.sensor,9600,200).status==Status::valid);
        auto reverse=change_address(old,TestBus::assign,&subset,{100,200});
        dupe.addresses[2]=write.destination;
        assert(dupe.read(s,9600,150).status==Status::valid);
        write.sensor.address=1;
        write.mode=ProbeMode::recheck;
        auto two=change_address(write,TestBus::assign,&dupe,{100,200});
        printf("subset EC response: %u writes %u; FC04 remains at source: %u\n",
               unsigned(reverse),subset.writes,unsigned(two));fflush(stdout);
        assert(reverse==Change::source && !subset.writes && two==Change::uncertain);
    }
    uint8_t float_pair[]={0,0,0x41,0x48};
    assert(instrument(Protocol(9))->fields[0].read(float_pair,1)==12.5f);
    Config c=defaults();c.sensors[0]=s;
    strcpy(c.input_name[0],"倾倒开关");
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};c.commands[0]={1,100,5};
    auto &r=c.rules[0];r.trigger=Trigger::all;r.count=1;r.mask=1;r.cooldown_s=10;
    r.when[0]={1,Protocol(8),0,0,8,7};
    assert(validate(c)==Error::ok);
    Config restored{};uint32_t gen=0;
    auto record=pack(c,42);
    assert(unpack(record,restored,gen) && gen==42 && same_config(c,restored));
    assert(restored.rules[0].when[0].protocol==s.protocol && !strcmp(restored.input_name[0],c.input_name[0]));
    Stored history{},back{};
    history.snap.sensor=s;history.snap.end_ms=10000;history.snap.window.good=1;
    auto row=encode_entry(history);assert(decode_entry(row,back) && back.snap.sensor.protocol==s.protocol);
    catalog_history_tests(lib,raw,history);
    {
        auto older=c;
        older.sensors[0]={Protocol::ph,9,7,0,3,10};
        older.rules[0].enabled=1;older.rules[0].when[0]={9,Protocol::ph,0,0,8,7.5f};
        assert(validate(older)==Error::ok);
        Record pair[]={pack(older,41),record};
        static App test;
        auto check=[&](bool failed) {
            test.start(pair,false,true,12345,{nullptr,false,3});
            assert(test.screen().config_fault && test.screen().recoverable==!failed);
            assert(!enabled_plan(test.screen().config) && test.screen().decision.stopped);
            test.start(pair,false,true,12345,{&record,false,3});
            auto &d=test.screen();
            printf("catalog boot: error=%d, review=%d, enabled=%d, historic=%d\n",
                d.config_fault,d.recoverable,d.config.rules[0].enabled,decode_entry(row,back));
            assert(d.config_fault==failed && !d.config.rules[0].enabled);
            assert(decode_entry(row,back)!=failed);
            if(failed) {
                assert(!d.recoverable && d.decision.stopped);
                assert(!test.queue(older,false) && !test.queue(d.config,true));
                auto valid=pack(older,42);
                Record prior[]={pair[0],valid};
                auto next=record;
                // The complete map-dependent item may be the staged witness
                // or either physical bank, even if the other bank is valid.
                test.start(prior,true,true,12345,{&next,false,3});
                assert(test.screen().config_fault && !test.screen().recoverable);
                assert(!test.queue(test.screen().config,true));
                Record reversed[]={record,pair[0]};
                test.start(reversed,true,true,12345,{&next,false,3});
                assert(test.screen().config_fault && !test.screen().recoverable);
                assert(!test.queue(test.screen().config,true));
            }
            else assert(same_config(d.config,c));
        };
        check(false);
        catalog=nullptr;check(true);
        catalog=&lib;lib.entries[0].identity++;check(true);
        lib.entries[0].identity--;check(false);
        static Catalog expanded;
        static uint8_t merged[Catalog::capacity];
        expanded.read(fopen("FULL.BIN","rb"),merged);
        assert(expanded.size()==60 && !expanded.broken);
        catalog=&expanded;
        for(int i=4;i<64;i++) assert(instrument(Protocol(i)));
        assert(!memcmp(merged+8,raw+8,646));
        check(false);
        catalog=&lib;
        // Live extension must preserve long-lived references in readers. A
        // partial read or a rejected row must not expose a single new model.
        using R=CatalogResult;
        auto prior=instrument(Protocol(8));
        auto label=prior->map.field[1].title;
        auto intact=[&] {
            assert(lib.size()==2 && instrument(Protocol(8))==prior && instrument(Protocol(9)));
            assert(prior->map.field[1].title==label && !strcmp(label,"温度"));
            for(int i=4;i<64;i++) if(i!=8 && i!=9) assert(!instrument(Protocol(i)));
            assert(unpack(record,restored,gen) && decode_entry(row,back));
        };
        const size_t bytes=sizeof merged-1;
        assert(!lib.load(raw,657));
        intact();
        for(size_t i=0;i<bytes;i++) assert(lib.append(merged,i)==R::invalid);
        assert(lib.preview(merged,bytes)==R::additions);
        intact();
        auto mutate=[&](int off,uint8_t value,R expected) {
            uint8_t old=merged[off];
            auto seal=[&] {auto crc=checksum(merged,bytes-4);memcpy(merged+bytes-4,&crc,4);};
            merged[off]=value;seal();
            assert(lib.preview(merged,bytes)==expected);
            assert(lib.append(merged,bytes)==expected);
            intact();
            merged[off]=old;seal();
        };
        mutate(8+99+2,0,R::conflict);
        mutate(8+323*59,8,R::invalid);
        mutate(8+323*59+1,2,R::invalid);
        mutate(8+323*59+322,1,R::conflict);
        static CatalogRefresh reload;
        reload.active=&lib;
        using S=Reload;
        auto open=[&](){
            assert(reload.request() && !reload.request() && !reload.accept() && !reload.dismiss());
            reload.process("FULL.BIN",true);
            assert(reload.step()==S::review && !reload.request() && reload.additions()==58);
            assert(reload.code(57)==63 && reload.code(58)==0 && !reload.candidate(58));
            assert(!strcmp(reload.candidate(57)->model,"T-63"));
            intact();
        };
        auto fail=[&](const char *name,S expected,bool available=true) {
            open();
            assert(reload.accept() && !reload.accept() && !reload.dismiss());
            reload.process(name,available);
            assert(reload.step()==expected && !reload.accept() && !reload.candidate(0));
            intact();
        };
        open();
        assert(reload.dismiss() && !reload.accept() && !reload.candidate(0));
        fail("ABSENT.BIN",S::missing);
        fail("HC7MAP.BIN",S::changed);
        fail("FULL.BIN",S::io,false);
        auto write=[&](size_t n) {
            auto file=fopen("R81TEST.BIN","wb");
            assert(file && fwrite(merged,1,n,file)==n && !fclose(file));
        };
        write(bytes+1);
        fail("R81TEST.BIN",S::changed);
        assert(reload.request());
        reload.process("R81TEST.BIN",true);
        assert(reload.step()==S::bad);
        write(bytes-1);
        fail("R81TEST.BIN",S::changed);
        merged[bytes-1]^=1;
        write(bytes);
        merged[bytes-1]^=1;
        fail("R81TEST.BIN",S::changed);
        open();
        assert(reload.accept());
        reload.process("FULL.BIN",true);
        assert(reload.step()==S::installed && reload.additions()==58 && lib.size()==60);
        assert(reload.request());
        reload.process("FULL.BIN",true);
        assert(reload.step()==S::same && !reload.accept());
        assert(reload.request());
        reload.process("HC7MAP.BIN",true);
        assert(reload.step()==S::conflict);
        puts("PASS: reread before publish, file replacement, truncated, absent, trailing byte, unavailable, dismissed and retry");
        assert(lib.append(raw,658)==R::conflict && lib.append(merged,bytes)==R::unchanged);
        assert(instrument(Protocol(8))==prior && prior->map.field[1].title==label);
        for(unsigned id=4;id<=63;id++) {
            auto d=lib.get(id);
            assert(d && d->map.name==d->name && d->map.field[0].title==d->fields[0].title);
        }
        check(false);
        printf("PASS: live catalog preserved old pointers, configuration and history across %zu cuts and rejected changes, %zu bytes\n",bytes,sizeof lib);
        puts("PASS: previous plan inhibited during catalog loss, restored and expanded 2 to 60 without reinterpreting history");
    }
    lib.entries[0].identity++;
    assert(!decode_entry(row,back));
    assert(!unpack(record,restored,gen));
    lib.entries[0].identity--;
    strcpy(c.input_name[1],"倾倒开关");assert(validate(c)==Error::binding);
    strcpy(c.input_name[1],"K1");assert(validate(c)==Error::binding);
    memset(c.input_name[1],0,sizeof c.input_name[1]);
    puts("PASS: FC04, signed scaling, CDAB, CRC, DI names, model identity and rule round trip");
    static Display d{};
    d.config=c;d.pin_sample={100,0};d.now=100;d.levels[0]=0;
    ManualPulse m;m.channel=0;m.seconds=60;
    assert(!m.begin(d) && m.prepare(d) && m.begin(d) && !m.begin(d));
    d.now=10100;d.pin_sample={d.now,0};d.updates++;m.tick(d);
    assert(m.output()==100 && m.left()==50);
    d.changes[0]++;m.tick(d);assert(m.state==ManualPulse::cut && !m.output() && m.duration()==10);
    m.state=ManualPulse::setup;
    d.config.rules[0].enabled=true;assert(!m.prepare(d));
    d.config.rules[0].enabled=false;d.config.bindings[0].contact=Contact::nc;
    assert(!m.prepare(d));d.config=c;
    m.seconds=3601;assert(!m.prepare(d));m.seconds=1;
    assert(m.prepare(d) && m.begin(d));d.now+=1000;d.pin_sample={d.now,0};m.tick(d);
    assert(m.state==ManualPulse::elapsed && !m.output());
    assert(m.duration_ms()==1000);
    m.state=ManualPulse::setup;assert(m.prepare(d) && m.begin(d));
    d.now+=935;d.pin_sample={d.now,0};m.tick(d);m.stop();
    assert(!m.output() && m.duration_ms()==935);
    auto late=m;late.last=INT64_MAX;
    assert(late.duration_ms()==1000);
    m.state=ManualPulse::setup;assert(m.prepare(d));d.config_revision++;
    assert(!m.begin(d));m.tick(d);assert(!m.output());
    TrialBook trial_log{};
    assert(!trial_log.finish(m) && !trial_log.used);
    auto begin_pulse=[&] {
        m.state=ManualPulse::setup;
        d.config=c;
        d.levels[0]=0;d.levels[1]=1;d.pin_sample={d.now,0};
        strcpy(d.config.bindings[0].name,"进水泵");
        assert(m.prepare(d) && m.begin(d));
        trial_log.started(m);
    };
    begin_pulse();
    ++d.config_revision;
    d.config.bindings[0].guard=Guard::d2_open;
    strcpy(d.config.bindings[0].name,"备用");
    m.tick(d);
    assert(trial_log.finish(m) && !trial_log.finish(m) && !m.output());
    const auto &ref=trial_log.at(0);
    assert(!strcmp(ref.binding.name,"进水泵") && ref.binding.guard==Guard::d1_open &&
           !strcmp(ref.cause,"时间或配置已改变") && ref.final_input==-1);
    for(int t=980;t<=1020;t++) {
        begin_pulse();d.now+=t;d.pin_sample={d.now,0};
        d.levels[0]=1;m.tick(d);
        assert(trial_log.finish(m) && !trial_log.finish(m));
        const auto &recent=trial_log.at(0);
        assert(recent.result==ManualPulse::cut && recent.ambiguous==(t>=1000));
        assert(recent.final_input==1 && !strcmp(recent.cause,"输入联锁阻止"));
        assert(recent.ms==unsigned(t>=1000?1000:t));
    }
    assert(trial_log.used==16 && trial_log.total==42);
    for(int i=1;i<16;i++) assert(trial_log.at(i-1).began>trial_log.at(i).began);
    begin_pulse();d.now+=1000;d.pin_sample={d.now,0};m.tick(d);
    assert(trial_log.finish(m) && !trial_log.at(0).ambiguous && !trial_log.at(0).cause);
    assert(trial_log.at(0).result==ManualPulse::elapsed && trial_log.at(1).final_input==1);
    puts("PASS: bounded simulation receipts, frozen binding, no double count, 41 fault and expiry boundaries");
    raw[8]^=1;
    static Catalog damaged;catalog=&damaged;
    assert(!damaged.load(raw,12+323*2) && !instrument(s.protocol) && !unpack(record,restored,gen));
    catalog=nullptr;
    puts("PASS: bounded manual preview, stale confirmation, chatter, timer, occupied and NC exclusions");
}
