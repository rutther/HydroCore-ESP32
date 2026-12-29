#include "app.hpp"
#include "manual.hpp"
#include "installation.hpp"
#include "board.hpp"
#include "wifi_profile.hpp"
#include "radio_session.hpp"
#include "download.hpp"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hold_journal.hpp"
namespace {
using J=hc::HoldJournal;
using H=hc::Hold;
using P=hc::Pause;
struct DiskHold {
    uint32_t main,grant;
    int calls=0,fault=0;
    bool lost=false;
    uint32_t block=0;
    uint32_t read() const {
        auto v=J::recover(main,grant);
        return block?J::combine(v,block):v;
    }
    bool put(J::Key k,uint32_t word) {
        const bool bad=++calls==fault;
        if(!bad || lost) (k==J::Key::hold?main:k==J::Key::permission?grant:block)=word;
        return !bad;
    }
};
void journal_holds() {
    constexpr uint32_t run=J::run;
    unsigned n=0,uncertain=0;
    static_assert(J::unknown!=H::word(P::configuration));
    const P reasons[]={P::manual,P::pins,P::gap,P::command,P::unreadable,P::configuration};
    for(auto prior:reasons) {
        H h{};h.restore(prior,9);
        h.unconfirmed_config();
        assert(h.reason==prior && h.write==hc::PauseWrite::idle);
        assert(h.request(P::active));
        h.unconfirmed_config();
        assert(h.write==hc::PauseWrite::pending && h.reason!=P::active && h.requested==h.reason);
        assert(h.reason==(prior==P::unreadable?P::configuration:prior));
        assert(!h.confirm(P::active,true));
        assert(h.request(P::pins));
        assert(!h.confirm(P::configuration,true) && h.reason==P::pins);
        assert(h.target(4)==H::word(P::pins,prior==P::pins?13:4));
    }
    for(unsigned i=0;i<133;++i) {
        const auto prior=i<128?H::word(P::pins,i):i==128?H::word(P::manual):
            i==129?H::word(P::command):i==130?H::word(P::gap):i==131?J::unknown:H::word(P::configuration);
        assert(J::valid_stop(prior) && J::recover(prior,prior)==prior);
        assert(H::decode(~prior)==P::unreadable);
        for(unsigned bit=0;bit<32;bit++) {
            assert(J::recover(~prior^(1u<<bit),prior)!=run);
            assert(J::recover(~prior,prior^(1u<<bit))!=run);
        }
        // Cut before and after every write or lose each acknowledgement.
        for(int stage=0;stage<=4;stage++) for(int loss=0;loss<=1;loss++) {
            DiskHold d{prior,prior,0,stage,loss!=0};
            int checks=0;
            auto store=[&](J::Key key,uint32_t value){
                if(d.calls<4) assert(d.read()==prior);
                bool ok=d.put(key,value);
                if(d.calls<4) assert(d.read()==prior);
                else if(d.calls==4 && !ok && d.read()==run) ++uncertain;
                return ok;
            };
            auto check=[&](bool fresh){ ++checks;assert(fresh==(checks==3));return true; };
            const bool ok=J::save(run,prior,store,check,nullptr,0,0,prior);
            assert(ok==(stage==0));
            assert(d.read()==(ok?run:prior));
            assert(!ok || checks==4);
            ++n;
        }
        for(int cancel=1;cancel<=4;++cancel) {
            DiskHold d{prior,prior};
            int checks=0;
            auto store=[&](J::Key k,uint32_t v){return d.put(k,v);};
            assert(!J::save(run,prior,store,[&](bool){return ++checks!=cancel;},nullptr,0,0,prior));
            assert(checks==cancel && d.read()==prior);
            ++n;
        }
        // If the permission acknowledgement and subsequent revoke both
        // fail, an independent stop write can still invalidate the grant.
        DiskHold retry{prior,prior,0,4,true};
        auto fail_revoke=[&](J::Key k,uint32_t v) {
            if(retry.calls==4) {++retry.calls;return false;}
            return retry.put(k,v);
        };
        assert(!J::save(run,prior,fail_revoke,[](bool){return true;},nullptr,0,0,prior));
        assert(retry.calls==6 && retry.read()==prior && retry.main==prior);
        using R=J::Read;
        for(int which=0;which<3;++which) {
            DiskHold io{~prior,prior};
            auto store=[&](J::Key k,uint32_t v){return io.put(k,v);};
            bool uncertain=false;
            uint32_t recovered=J::boot({which==0?R::error:R::valid,io.main},
                {which==1?R::error:R::valid,io.grant},{which==2?R::error:R::missing,0},store,uncertain);
            assert(!uncertain && recovered!=run);
            if(which==2) assert(!io.block && J::valid_stop(io.main));
            else assert(J::valid_stop(io.block));
            recovered=J::boot({R::valid,io.main},{R::valid,io.grant},{R::valid,io.block},store,uncertain);
            assert(!uncertain && recovered!=run);
            if(H::decode(prior)==P::pins) assert(H::pins_in(recovered)==H::pins_in(prior));
            assert(J::save(run,recovered,store,[](bool){return true;}));
            assert(io.read()==run && !io.block);
        }
        DiskHold last{prior,prior};
        auto backup=[&](J::Key k,uint32_t v){
            if(last.calls==3) {last.put(k,v);return false;}
            if(last.calls==4 || last.calls==5) {++last.calls;return false;}
            return last.put(k,v);
        };
        assert(!J::save(run,prior,backup,[](bool){return true;},nullptr,0,0,prior));
        assert(last.calls==7 && last.block==prior && last.read()==prior);
        // A completely unwritable store cannot revoke an already committed grant.
        DiskHold frozen{prior,prior};
        auto unwritable=[&](J::Key k,uint32_t v){
            if(frozen.calls>=4) return false;
            bool ok=frozen.put(k,v);
            return ok && frozen.calls<4;
        };
        bool unconfirmed=false;
        assert(!J::save(run,prior,unwritable,[](bool){return true;},&unconfirmed,0,0,prior));
        assert(unconfirmed && frozen.read()==run);
        DiskHold normal{~prior,prior};
        auto save=[&](J::Key k,uint32_t v){return normal.put(k,v);};
        assert(normal.read()==run);
        assert(J::save(prior,run,save,[](bool){assert(false);return false;}));
        assert(normal.calls==1 && normal.read()==prior);
    }
    assert(uncertain==133);
    puts("PASS: 399 two-boot read errors latched, 133 fallback writes, fully unwritable post-commit limitation reproduced");
    printf("PASS: %u interrupted/normal hold transactions; %u post-commit lost ACK cuts identified before compensating write\n",n,uncertain);
}
}
using namespace hc;
static Record staging;
static Record banks[2]{};
static Record &slot_image(int i) { return i==staging_slot?staging:banks[i]; }
static bool fail_read,fail_commit;
static bool write_slot(int i,const Record &r,void *) {if(fail_commit && i!=staging_slot) return false;slot_image(i)=r;return true;}
static bool read_slot(int i,Record &r,void *) {r=slot_image(i);return !fail_read;}
static void network_tests() {
    RadioSession r;
    Network n{};
    Downloads jobs;
    WifiRequest pending{};
    pending.op=Operation::share;
    strcpy(n.ssid,"Site");
    auto ssid=reinterpret_cast<const uint8_t*>(n.ssid);
    auto start=[&](int64_t now){
        r.associate(n,jobs,ssid,4);
        assert(n.link==Link::starting && !r.stable(n,now));
        r.address(n,jobs,"10.0.0.10",now);
        assert(n.link==Link::online);
        pending.generation=n.generation;
        assert(r.may_share(n,pending));
        n.sharing=true;strcpy(n.token,"one");n.time.accepts=true;
        assert(jobs.begin(42,true));
    };
    auto closed=[&](){
        assert(!n.sharing && !n.token[0] && !n.time.accepts && !r.may_share(n,pending));
        assert(jobs.find(42).state==Delivery::unknown);
    };
    r.associate(n,jobs,ssid,3);
    r.address(n,jobs,"10.0.0.10",0);
    assert(n.link==Link::lost && !n.ip[0] && !r.stable(n,86400000));
    start(14000);
    assert(!r.stable(n,60000) && !r.stable(n,73999) && r.stable(n,74000));
    r.address(n,jobs,"10.0.0.10",75000);
    assert(r.stable(n,75001) && n.sharing && n.time.accepts && jobs.find(42).state==Delivery::sending);
    r.address(n,jobs,"10.0.0.11",76000);
    closed();
    assert(!r.stable(n,76000) && n.link==Link::online && !strcmp(n.ip,"10.0.0.11"));
    for(int t=0;t<60000;t+=137) {
        int64_t now=5000000000LL+t*1000000LL;
        start(now);
        r.lose(n,jobs,Link::lost,true);
        closed();
        assert(!n.ip[0] && !r.stable(n,now+86400000));
        r.address(n,jobs,"10.0.0.10",now+t);
        assert(!r.may_share(n,pending) && !r.stable(n,now+t+59999) && r.stable(n,now+t+60000));
        r.address(n,jobs,"0.0.0.0",now+t+60001);
        assert(!n.ip[0] && n.link==Link::lost);
        r.lose(n,jobs,Link::lost);
        r.address(n,jobs,"10.0.0.10",now+t+60002);
        assert(!n.ip[0] && !r.associated && !r.stable(n,now+t+200000));
    }
    puts("PASS: continuous 60s, DHCP renewal, replaced/lost IP, obsolete share and download revoked, late address ignored");
}
static void installation_tests() {
    InstallationBox box{};
    box.draft={defaults(),Zone{480},"HC-123",1766361600000LL};
    auto &c=box.draft.cfg;
    c.sensors[0]={Protocol::ph,9,7,0,3,10};
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.commands[0]={1,100,2};
    auto &r=c.rules[0];r.trigger=Trigger::all;r.mask=1;r.enabled=1;r.count=1;
    r.when[0]={9,Protocol::ph,0,0,8,7.5f};
    r.sustain_s=300;
    auto image=InstallImage::encode(box.draft);
    Installation loaded{};
    assert(image.decode(loaded) && enabled_plan(loaded.cfg) && !enabled_plan(loaded.paused()));
    assert(same_config(loaded.cfg,c) && loaded.zone.minutes==480 && loaded.stamp==box.draft.stamp);
    assert(loaded.paused().rules[0].sustain_s==300 && image.data.bytes[4]==4);
    {
        auto weekly=loaded;auto &day=weekly.cfg.rules[1];
        day.trigger=Trigger::daily;day.weekdays=64;day.minute=1035;day.mask=1;day.enabled=1;
        auto v5=InstallImage::encode(weekly);Installation back{};
        assert(v5.data.bytes[4]==5 && v5.decode(back));
        assert(!enabled_plan(back.paused()) && back.paused().rules[1].weekdays==64);
        assert(back.paused().rules[0].sustain_s==300);
        auto &period=weekly.cfg.rules[2];period.trigger=Trigger::interval;
        period.mask=1;period.enabled=1;period.interval_s=604800;
        auto v6=InstallImage::encode(weekly);
        assert(v6.data.bytes[4]==6 && v6.decode(back) && !enabled_plan(back.paused()));
        assert(back.paused().rules[2].interval_s==604800 && back.paused().rules[1].weekdays==64);
        auto &single=weekly.cfg.rules[3];
        single=day;single.weekdays=0;single.once_day=21243;
        auto v7=InstallImage::encode(weekly);
        assert(v7.data.bytes[4]==7 && v7.decode(back) && !enabled_plan(back.paused()));
        auto paused=back.paused();
        assert(paused.rules[3].once_day==21243 && paused.rules[3].minute==1035);
        assert(paused.rules[1].weekdays==64 && paused.rules[2].interval_s==604800);
        puts("PASS: V7 one-shot, weekday, interval and threshold survive backup without enabling");
        puts("PASS: V6 interval, V5 weekday and sustained thresholds share one restore image");
    }
    auto raw=reinterpret_cast<uint8_t*>(&image);
    for(size_t i=0;i<sizeof(image);i++) {
        raw[i]^=1;assert(!image.decode(loaded));raw[i]^=1;
    }
    Installation bad=loaded;bad.cfg.rules[0].when[0].address=12;
    assert(!InstallImage::encode(bad).decode(loaded));
    box.post(InstallationJob::write);box.process(".",false);assert(box.step()==InstallationJob::full);
    box.post(InstallationJob::write);box.process(".",true);assert(box.step()==InstallationJob::saved);
    assert(box.backup(c)==0 && box.unchanged(".",0));
    box.draft.code[0]='Z';box.post(InstallationJob::write);box.process(".",true);
    assert(box.step()==InstallationJob::failed && box.item[0].code[0]=='H');
    assert(image.body_size()+4==445 && image.header[7]=='1');
    c.commands[0]={1,100,11,2,3};
    r.hours={480,60,127};r.reduction.code=1;
    c.rules[1].trigger=Trigger::interval;c.rules[1].interval_s=17;c.rules[1].mask=1;
    auto extended=InstallImage::encode(box.draft);
    assert(extended.body_size()+4==477 && extended.header[7]=='2' && extended.data.bytes[4]==12);
    assert(extended.decode(loaded) && same_config(loaded.cfg,c));
    box.index=1;box.post(InstallationJob::write);box.process(".",true);
    assert(box.step()==InstallationJob::saved && box.unchanged(".",1));
    assert(box.item[1].paused().commands[0].off_s==3 && box.item[1].cfg.rules[0].reduction.code==1);
    assert(box.item[1].cfg.rules[0].hours.days==127 && !enabled_plan(box.item[1].paused()));
    puts("PASS: exact 445/477-byte V4 and V12 disk images round trip filtered thresholds and relay cycles");
    box.other=0;box.post(InstallationJob::verify);box.process(".",true);assert(box.step()==InstallationJob::checked);
    FILE *fp=fopen("HC7CFG1.BAK","ab");assert(fp);fputc(0,fp);fclose(fp);
    box.post(InstallationJob::verify);box.process(".",true);assert(box.step()==InstallationJob::changed);
    auto &pump=c.bindings[0];
    strcpy(pump.name,"一号缓蚀剂泵");
    auto labeled=InstallImage::encode(box.draft);
    assert(labeled.body_size()+4==591 && labeled.header[7]=='3' && labeled.data.bytes[4]==13);
    assert(labeled.decode(loaded) && same_config(loaded.cfg,c));
    box.index=2;box.post(InstallationJob::write);box.process(".",true);
    assert(box.step()==InstallationJob::saved && box.unchanged(".",2));
    strcpy(r.name,"一号夜间补水");
    auto named=InstallImage::encode(box.draft);
    assert(named.body_size()+4==705 && named.header[7]=='4' && named.data.bytes[4]==14);
    assert(named.decode(loaded) && same_config(loaded.cfg,c));
    // Reuse the test directory's deliberately damaged first backup slot.
    assert(remove("HC7CFG1.BAK")==0);
    box.index=0;box.post(InstallationJob::write);box.process(".",true);
    assert(box.step()==InstallationJob::saved && box.unchanged(".",0));
    for(int pass=0;pass<3;++pass) {
        assert(box.unchanged(".",0) && box.unchanged(".",1) && box.unchanged(".",2));
        assert(same_config(c,box.item[0].cfg) && !enabled_plan(box.item[0].paused()));
    }
    puts("PASS: one PSRAM input buffer rereads alternating 705, 477 and 591 byte backup slots");
    assert(!strcmp(box.item[0].paused().rules[0].name,r.name) && box.item[0].paused().rules[0].reduction.code==1);
    box.index=2;
    for(size_t n=0;n<sizeof named;n++) {
        auto &byte=reinterpret_cast<uint8_t*>(&named)[n];
        byte^=1;assert(!named.decode(loaded));byte^=1;
    }
    auto &other_name=c.rules[1].name;
    strcpy(other_name,"AB2");
    const char *invalid_names[]={"a b2","AB2","计划 02","计划3","K 4","DI1"," abc","abc ","1234567","a\"b"};
    for(auto v:invalid_names) {
        memset(r.name,0,sizeof r.name);strcpy(r.name,v);
        assert(validate(c)==Error::plan && !InstallImage::encode(box.draft).decode(loaded));
    }
    memset(r.name,0,sizeof r.name);memset(other_name,0,sizeof other_name);
    strcpy(c.rules[5].name,"A");
    assert(validate(c)==Error::plan);memset(c.rules[5].name,0,sizeof c.rules[5].name);
    assert(validate(c)==Error::ok && same_config(c,box.item[2].cfg));
    puts("PASS: V14 plan names, 705 damaged copies, repeated, reserved and orphaned names");
    auto &stored=box.item[2].cfg;
    assert(!strcmp(stored.bindings[0].name,pump.name) && stored.commands[0].on_s==2);
    pump.name[0]=0;assert(validate(c)==Error::binding);
    memset(pump.name,0,sizeof(pump.name));assert(protected_edit(stored,c));
    auto &name=pump.name;
    c.bindings[1]={Load::pump,Contact::no,Guard::none,"B2"};
    const char *cases[]={"B2","b2","B 2","K1","k 4","pwM 2","DI1","d i 2","\xE9\xBF\xBF"," A","B ","A123456","a\"b","a\\b","a\nb"};
    for(const char *bad_name:cases) {
        strcpy(name,bad_name);
        assert(validate(c)==Error::binding && !InstallImage::encode(box.draft).decode(loaded));
        memset(name,0,sizeof(name));
    }
    memset(name,'A',sizeof name);assert(validate(c)==Error::binding);
    memset(name,0,sizeof name);c.commands[0]={1,100,3};
    auto plain=InstallImage::encode(box.draft);assert(plain.decode(loaded) && !loaded.cfg.commands[0].patterned());
    for(size_t i=0;i<sizeof(plain);i++) {
        auto ptr=reinterpret_cast<uint8_t*>(&plain)+i;
        *ptr^=1;assert(!plain.decode(loaded));*ptr^=1;
    }
    puts("PASS: V13 channel labels, disk restore, enabled plan locks, strict validation, corrupt copies");
    fp=fopen("HC7CFG1.BAK","ab");assert(fp);fputc(0,fp);fclose(fp);
    fp=fopen("HC7CFG3.BAK","wb");assert(fp);fwrite(&labeled,1,labeled.body_size()+3,fp);fclose(fp);
    box.post(InstallationJob::scan);box.process(".",true);
    assert(box.slot[0]==CopySlot::damaged && box.slot[1]==CopySlot::good && box.slot[2]==CopySlot::damaged);
    puts("PASS: non-overwriting B22 settings, source mismatch, short file, corrupt refs, disabled import");
}
static void format_boot_test() {
    Config variants[4]={defaults(),defaults(),defaults(),defaults()};
    for(int k=0;k<4;k++) {
        auto &c=variants[k];
        c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
        c.commands[0]={1,100,11};
        if(k==1) {c.commands[0].on_s=2;c.commands[0].off_s=3;}
        if(k==2) strcpy(c.bindings[0].name,"B2");
        if(k==3) strcpy(c.rules[0].name,"夜间补水");
        auto &p=c.rules[0];p.enabled=p.mask=1;p.trigger=Trigger::interval;p.interval_s=10;
        assert(validate(c)==Error::ok);
    }
    static App app;
    Record slots[2]{};
    for(auto &first:variants) {
        slots[0]=pack(first,1);slots[1]={};
        app.start(slots,true,false,0,{slots,false,1});
        assert(!app.screen().config_fault && same_config(first,app.screen().config));
        for(auto &second:variants) for(unsigned flip=0;flip<2;flip++) {
            slots[flip]=pack(first,1);
            slots[1-flip]=pack(second,2);
            auto stage=slots[1-flip];
            app.start(slots,true,false,0,{&stage,false,3});
            assert(!app.screen().config_fault && same_config(second,app.screen().config));
            assert(!app.screen().decision.stopped && app.screen().config.rules[0].enabled);
            app.start(slots,true,false,0,{&slots[flip],false,3});
            assert(app.screen().recoverable && app.screen().decision.stopped);
            stage.bytes[4]=current_version+1;
            app.start(slots,true,false,0,{&stage,false,3});
            assert(app.screen().config_fault && !app.screen().recoverable && app.screen().decision.stopped);
        }
    }
    // A failed stage may differ from the active record. Saving the original
    // config again must actually clean the stage for reboot, even if unchanged.
    slots[0]=slots[1]={};
    auto incomplete=pack(variants[2],1);
    app.start(slots,false,false,0,{&incomplete,false,0});
    assert(!app.screen().config_fault && same_config(defaults(),app.screen().config));
    incomplete.bytes[4]=current_version+1;
    app.start(slots,false,false,0,{&incomplete,false,0});
    assert(app.screen().config_fault && !app.screen().recoverable && app.screen().decision.stopped);
    app.start(slots,false,false,0);
    auto write=[](int i,const Record &r,void *p){static_cast<Record*>(p)[i]=r;return true;};
    auto read=[](int i,Record &r,void *p){r=static_cast<Record*>(p)[i];return true;};
    Record disk[3]{};
    assert(app.queue(defaults()) && app.pending());
    app.persist(write,read,disk,1);
    assert(app.queue(variants[2]) && app.pending());
    app.persist(write,[](int,Record &,void *){return false;},disk,2);
    assert(app.screen().save==SaveState::failed && disk[2].size()==labeled_size);
    assert(app.queue(defaults()) && app.pending());
    app.persist(write,read,disk,3);
    slots[0]=disk[0];slots[1]=disk[1];
    app.start(slots,true,false,0,{disk+2,false,3});
    assert(!app.screen().config_fault && same_config(defaults(),app.screen().config));
    puts("PASS: failed staging forces a verified repair even on an unchanged configuration");
    puts("PASS: first boot, 32 mixed bank orders and staged writes across plain, patterned and named configs");
}
static void fallback_test() {
    format_boot_test();
    Config cfg=defaults();
    cfg.sensors[0]={Protocol::ph,9,1,0,3,10};
    cfg.bindings[0]={Load::pump,Contact::no,Guard::none};
    cfg.commands[0]={1,100,10};
    auto &r=cfg.rules[0];r.trigger=Trigger::interval;r.mask=1;r.interval_s=1;r.enabled=1;
    auto first=pack(cfg,1);
    r.enabled=0;auto second=pack(cfg,2);
    static App a;
    banks[0]=first;banks[1]={};
    a.start(banks,true,false,0,{&first,false,1});
    assert(a.screen().config.rules[0].enabled && !a.screen().config_fault);
    a.start(banks,true,false,0,{&second,false,1}); // second missing, only evidence left in staging
    assert(a.screen().recoverable && !a.screen().config.rules[0].enabled);
    auto paused=a.screen().config;
    for(size_t n=0;n<sizeof(Record);n++) {
        banks[1]=second;banks[1].bytes[n]^=1;
        a.start(banks,true,false,0,{&second,false,3});
        assert(a.screen().config_fault && a.screen().decision.stopped && !enabled_plan(a.screen().config));
        assert(!a.queue(cfg) && a.poller().due(5000)<0);
        a.restore_hold(Pause::active);a.set_hold(Pause::active);a.halt(false);
        a.decide(0,-1);a.decide(1000,-1);
        assert(a.screen().decision.stopped && !a.screen().decision.duty[0] && a.shadow(1000).empty());
    }
    banks[1]=second;banks[1].bytes[4]=current_version+1;
    a.start(banks,true,false,0,{nullptr,false,3});
    assert(!a.screen().recoverable && !a.queue(paused,true));
    banks[1]=second;
    a.start(banks,true,false,0,{nullptr,true,3});
    assert(a.screen().config_fault && !a.queue(paused,true));
    banks[1]=pack(cfg,1);
    a.start(banks,true,false,0);
    assert(a.screen().config_fault && !a.screen().recoverable);
    banks[1]=pack(cfg,5);a.start(banks,true,false,0);
    assert(a.screen().config_fault && !a.screen().recoverable);
    banks[1]=second;banks[1].bytes[51]^=1;
    a.start(banks,true,false,0,{&second,false,3});
    assert(a.screen().recoverable && a.screen().config_fault && !a.queue(defaults(),true));
    auto altered=paused;altered.rules[0].enabled=1;
    assert(!a.queue(altered,true) && !a.queue(paused));
    assert(a.queue(paused,true));fail_read=true;
    a.persist(write_slot,read_slot,nullptr,2);fail_read=false;
    assert(a.screen().recoverable && a.screen().decision.stopped && a.queue(paused,true));
    a.persist(write_slot,read_slot,nullptr,3);
    assert(!a.screen().config_fault && !a.screen().recoverable && !enabled_plan(a.screen().config));
    assert(a.poller().due(10000)==0 && !a.queue(paused,true));
    a.start(banks,true,false,0,{&staging,false,3});
    assert(!a.screen().config_fault && !enabled_plan(a.screen().config));
    banks[0]={};banks[1]={};staging={};
    puts("PASS: quarantine on torn disable, stage-only, unsupported format, unreadable peer, restore disabled");
}
static void channel_guard_tests() {
    static App a{};
    auto c=defaults();
    c.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    c.bindings[1]={Load::valve,Contact::no,Guard::none};
    c.commands[0]={1,100,2};
    auto &r=c.rules[0];r.trigger=Trigger::interval;r.interval_s=1;r.mask=r.enabled=1;r.tail_s=5;r.cooldown_s=3;
    auto boot=[&] {
        a.start(banks,false,true,0,{&staging,false,3});
        assert(!a.screen().config_fault);
    };
    auto simulate=[&](int64_t t,int k=0) {
        a.level(0,0);a.observe_outputs(0,t);a.decide(t,-1);
        ManualPulse m;m.channel=k;return m.prepare(a.screen()) && m.begin(a.screen());
    };
    banks[0]=pack(c,1);banks[1]=staging=pack(c,2);
    boot();
    assert(!simulate(0) && !simulate(8000) && !simulate(9000) && a.screen().decision.duty[0]);
    assert(!simulate(12000) && a.screen().decision.after_left[0]==4);
    r.enabled=0;
    assert(a.queue(c));a.persist(write_slot,read_slot,nullptr,12000);
    assert(!a.screen().config.rules[0].enabled && !simulate(12000) && simulate(12000,1));
    assert(!simulate(18999) && simulate(19000));
    assert(staging.size()==guard_size && recovered_guard(staging).seconds[0]==8);
    Config back{};uint32_t gen=0;
    assert(unpack(staging,back,gen) && same_config(back,c) && gen==3);
    for(unsigned i=0;i<guard_size;i++) {
        auto bad=staging;bad.bytes[i]^=1;
        assert(!unpack(bad,back,gen));
    }
    Installation from{},to{};from.cfg=c;strcpy(from.code,"B22");
    auto transfer=InstallImage::encode(from);
    assert(transfer.header[7]=='8' && transfer.decode(to) && same_config(to.cfg,c));
    assert(!recovered_guard(transfer.data).any());
    boot();assert(!simulate(0) && simulate(0,1));
    r={};assert(a.queue(c));a.persist(write_slot,read_slot,nullptr,30);
    boot();assert(!simulate(0) && !simulate(7999) && simulate(8000));
    strcpy(c.input_name[0],"倾倒开关");assert(a.queue(c));a.persist(write_slot,read_slot,nullptr,8000);
    assert(staging.size()<guard_size);
    ChannelGuard guard{};guard.seconds[0]=13;
    // A failed final field must not expose a partially encoded config.
    {
        auto bad=guard;
        bad.seconds[channels-1]=65535u+3601;
        Record empty{};
        auto rejected=pack(c,UINT32_MAX,&bad);
        assert(memcmp(&rejected,&empty,sizeof empty)==0);
        bad.seconds[channels-1]--;
        auto boundary=pack(c,UINT32_MAX,&bad);
        assert(unpack(boundary,back,gen) && gen==UINT32_MAX && same_config(c,back));
        assert(recovered_guard(boundary).seconds[channels-1]==65535u+3600);
    }
    auto old=pack(c,1),held=pack(c,2,&guard);
    for(int kind=0;kind<4;kind++){
        banks[0]=old;banks[1]=staging=held;
        if(kind==0) banks[0].bytes[10]^=4;
        if(kind==1) banks[1].bytes[10]^=4;
        if(kind==2) {banks[1].bytes[10]^=4;staging.bytes[10]^=4;}
        if(kind==3) banks[0]=banks[1]={};
        a.start(banks,false,true,0,{&staging,false,uint8_t(kind==3?0:3)});
        if(kind==3) {assert(a.screen().config_fault && !a.screen().recoverable);continue;}
        assert(a.screen().recoverable && a.queue(a.screen().config,true));
        a.persist(write_slot,read_slot,nullptr,1000);
        assert(!a.screen().config_fault && !simulate(1000));
        assert(a.screen().protected_until[0]==(kind==2?69135000:13000));
        if(kind!=2) assert(simulate(1000,1) && !simulate(12999) && simulate(13000));
    }
    // Restoring two older but internally consistent banks must not hide a
    // longer inhibition still present in a conflicting staging record.
    for(unsigned kind=0;kind<5;kind++) {
        const uint32_t latest=kind==3?UINT32_MAX:2;
        banks[0]=pack(c,latest-1);banks[1]=pack(c,latest);
        auto newer=c;
        if(kind==1) {
            auto &p=newer.rules[0];
            p.trigger=Trigger::interval;p.interval_s=1;p.tail_s=5;p.cooldown_s=12;p.mask=p.enabled=1;
        }
        staging=pack(newer,latest+(kind==2?0u:1u),&guard);
        if(kind==4) staging.bytes[10]^=4;
        a.start(banks,false,true,0,{&staging,false,3});
        assert(a.screen().recoverable && a.screen().config_fault && !enabled_plan(a.screen().config));
        assert(a.queue(a.screen().config,true));
        a.persist(write_slot,read_slot,nullptr,1000);
        const int64_t end=kind==1?17000:kind==4?69135000:13000;
        assert(!a.screen().config_fault && !enabled_plan(a.screen().config));
        const bool allowed=simulate(1000);
        printf("staging case %u: hold %lld, allowed %d at 1000 ms\n",kind,(long long)a.screen().protected_until[0],int(allowed));
        fflush(stdout);
        assert(!allowed && a.screen().protected_until[0]==end);
        if(kind!=4) assert(simulate(1000,1));
        boot();
        // The save was requested at t=0, before the 1s storage delay.
        assert(!simulate(end-1) && simulate(end));
    }
    puts("PASS: two intact banks never erase a disputed channel hold, including generation wrap");
    for(uint8_t present=1;present<=3;present+=2) {
        banks[0]=pack(c,1);banks[1]=present==3?pack(c,2):Record{};
        a.start(banks,true,true,0,{nullptr,false,present});
        assert(a.screen().recoverable && a.screen().config_fault && !enabled_plan(a.screen().config));
        assert(a.queue(a.screen().config,true));
        a.persist(write_slot,read_slot,nullptr,1000);
        assert(!a.screen().config_fault && !simulate(1000) && !simulate(1000,1));
        boot();
        assert(!simulate(69134999) && simulate(69135000));
    }
    puts("PASS: missing staging key cannot silently shorten a hold on one or two present banks");
    // A first-generation stage can also be the last remaining evidence of
    // an enabled schedule after losing its only committed slot.
    banks[0]=banks[1]={};
    auto armed=c;
    auto &plan=armed.rules[0];plan.trigger=Trigger::interval;plan.interval_s=1;
    plan.enabled=plan.mask=1;plan.cooldown_s=12;plan.tail_s=5;
    staging=pack(armed,1);
    a.start(banks,false,true,0,{&staging,false,0});
    assert(!a.screen().config_fault && same_config(a.screen().config,defaults()));
    assert(a.screen().protected_until[0]==17000 && !a.screen().protected_until[1]);
    assert(a.queue(c));a.persist(write_slot,read_slot,nullptr,1000);
    assert(!simulate(1000) && simulate(1000,1));
    a.start(banks,true,true,0,{&staging,false,1});
    assert(!a.screen().config_fault && !simulate(16999) && simulate(17000));
    // Pending K1 and committed K2 differ. Adoption must round up both
    // remaining intervals independently, regardless of write latency.
    ChannelGuard peer{};peer.seconds[1]=9;
    banks[0]=pack(c,1);banks[1]=pack(c,2,&peer);staging=pack(c,3,&guard);
    a.start(banks,true,true,0,{&staging,false,3});
    assert(a.screen().recoverable);
    a.decide(1501,-1);
    assert(a.queue(a.screen().config,true));a.persist(write_slot,read_slot,nullptr,1899);
    boot();
    assert(a.screen().protected_until[0]==12000 && a.screen().protected_until[1]==8000);
    puts("PASS: surviving first stage guards, independent channel maxima and 1501 ms rounding");
    // Interrupt each byte of the replacement of the old bank by the
    // adopted image. A torn peer may require review but never release K1.
    const auto committed=banks[0];
    for(size_t cut=0;cut<=sizeof(Record);cut++) {
        banks[0]=pack(c,1);
        memcpy(banks[0].bytes,committed.bytes,cut);
        a.start(banks,true,true,0,{&staging,false,3});
        assert(!enabled_plan(a.screen().config));
        assert(a.screen().protected_until[0]>=12000 && a.screen().protected_until[1]>=8000);
        if(!a.screen().config_fault) assert(!memcmp(&banks[0],&committed,sizeof(Record)));
    }
    printf("PASS: %zu torn adoption boundaries preserve both channels\n",sizeof(Record)+1);
    c.commands[0].seconds=20;
    r.trigger=Trigger::interval;r.interval_s=1;r.tail_s=1;r.cooldown_s=3;r.mask=r.enabled=1;
    banks[0]=pack(c,1);banks[1]=staging=pack(c,2);
    for(int cut=0;cut<3;cut++) {
        boot();simulate(0);simulate(4000);simulate(5000);assert(a.screen().decision.duty[0]);
        int when=cut==1?3000:10000;
        if(cut==0) {a.observe_outputs(0,when);a.supervision_gap();}
        if(cut==2) a.observe_outputs(1,when);
        a.decide(when,-1);
        assert(a.screen().protected_until[0]==(cut==1?9000:14000));
        assert(!a.screen().decision.duty[0]);
    }
    Engine e{};e.on_boot(c,INT64_MAX-500);
    assert(e.result().stopped && e.protected_until(0)==INT64_MAX);
    banks[0]=banks[1]=staging={};
    puts("PASS: local reservation after disarm, reboot, repeated edits, torn banks, clock rollback and supervision delay");
}
static void probe_guard_tests() {
    static App a{};
    Config c=defaults();
    c.baud=9600;c.sensors[0]={Protocol::ph,9,1,0,3,10};
    Config next=c;next.baud=19200;
    const Probe param{ProbeMode::parameter,c.sensors[0],9600,0,25};
    const Probe read{ProbeMode::read,{Protocol::ec,10,1,0,3,10},9600};
    auto assign=read;assign.mode=ProbeMode::assign;assign.destination=13;
    auto scan=read;scan.mode=ProbeMode::scan;
    Discovery bus{};
    auto boot=[&](bool fault=false) {
        banks[0]=staging=pack(c,1);banks[1]={};bus={};
        a.start(banks,false,true,0,{fault?nullptr:&staging,fault,1});
        assert(a.screen().config_fault==fault && registered(param,a.screen().config));
    };
    auto trial=[&]() {
        assert(bus.start(read,0));
        Sample good{};good.status=Status::valid;good.ms=1;bus.record(good);
        assert(bus.matches(read.sensor,9600,1));
    };
    unsigned failures=0;
    auto reject=[&](bool accepted,const char *what) {
        printf("RS485 %s: %s\n",what,accepted?"UNSAFE ACCEPT":"rejected");fflush(stdout);
        failures+=accepted;
    };
    boot();assert(a.begin_probe(bus,scan,0));
    reject(a.submit_config(bus,next),"save during scan");
    const Probe guarded[]={param,assign};
    for(auto p:guarded) {
        boot();trial();assert(a.submit_config(bus,next) && a.pending());
        reject(a.begin_probe(bus,p,2),p.mode==ProbeMode::assign?"assign during save":"parameter during save");
        boot(true);trial();
        reject(a.begin_probe(bus,p,2),p.mode==ProbeMode::assign?"assign on fault":"parameter on fault");
    }
    boot();trial();assert(a.submit_config(bus,next));a.persist(write_slot,read_slot,nullptr,2);
    assert(a.screen().config.baud==19200);
    reject(a.begin_probe(bus,assign,3),"assign from old bus evidence");
    assert(!failures);
    boot(true);
    assert(!a.begin_probe(bus,read,0) && a.begin_probe(bus,scan,0));
    assert(a.begin_probe(bus,{},0) && !bus.busy);
    boot();assert(a.begin_probe(bus,param,0));
    assert(!a.submit_config(bus,next) && !a.pending());
    assert(a.begin_probe(bus,{},1) && !bus.busy);
    trial();
    assert(a.begin_probe(bus,{},2) && !bus.matches(read.sensor,9600,2));
    assert(!a.begin_probe(bus,assign,2));
    trial();
    assert(a.submit_config(bus,c) && !a.pending() && bus.matches(read.sensor,9600,2));
    auto renamed=c;strcpy(renamed.input_name[0],"倾倒开关");
    assert(a.submit_config(bus,renamed) && a.pending());
    assert(!a.begin_probe(bus,scan,2) && !a.begin_probe(bus,assign,2) && !a.begin_probe(bus,read,2));
    a.persist(write_slot,read_slot,nullptr,3);
    assert(bus.matches(read.sensor,9600,3) && !a.begin_probe(bus,assign,60002));
    boot();trial();assert(a.begin_probe(bus,assign,60001));
    assert(!a.begin_probe(bus,{},60001) && !a.submit_config(bus,next) && !a.pending());
    bus.finish(Change::blocked);
    assert(!a.begin_probe(bus,assign,60001));
    for(int i=0;i<3;i++) {
        boot();trial();auto edited=c;
        if(!i) edited.sensors[0]={};
        if(i==1) edited.sensors[0].address=8;
        if(i==2) edited.sensors[0].protocol=Protocol::ec;
        if(i) {
            assert(!a.submit_config(bus,edited) && !a.pending());
            assert(a.begin_probe(bus,{ProbeMode::read,edited.sensors[0],edited.baud},1));
            Sample ok{};ok.status=Status::valid;ok.ms=1;bus.record(ok);
            a.decide(2,-1);
        }
        const auto version=bus.version;
        assert(a.submit_config(bus,edited) && bus.version!=version && !bus.matches(read.sensor,9600,2));
        a.persist(write_slot,read_slot,nullptr,3);
        assert(!a.pending() && !a.begin_probe(bus,assign,4));
    }
    boot();trial();assert(a.submit_config(bus,next));a.apply(false,4,nullptr,nullptr);
    assert(a.screen().save==SaveState::failed && !a.begin_probe(bus,assign,5));
    assert(a.begin_probe(bus,read,6));
    Sample good{};good.status=Status::valid;good.ms=7;bus.record(good);
    assert(a.begin_probe(bus,assign,8));
    boot();assert(!a.begin_probe(bus,read,-1) && a.begin_probe(bus,read,INT64_MAX-1));
    assert(!bus.reserve(a.poller(),INT64_MAX) && !bus.busy && bus.result.status==Status::stale);
    puts("PASS: shared bus gate, cancellation, retry, expiry and topology changes");
    banks[0]=banks[1]=staging={};
}
static void archive_change_tests() {
    struct Card {
        Record images[3]{};
        int fault=0,keys=0;
        unsigned count[2]{},good[2]{},bad[2]{};
        Snapshot last[2]{};
    };
    auto wr=[](int k,const Record &v,void *p) {
        auto &card=*static_cast<Card*>(p);
        ++card.keys;
        if(card.fault==1 && k==staging_slot) return false;
        if(card.fault==3 && k!=staging_slot) return false;
        card.images[k]=v;
        return true;
    };
    auto rd=[](int k,Record &v,void *p) {
        auto &card=*static_cast<Card*>(p);
        v=card.images[k];
        return !(card.fault==2 && k!=staging_slot);
    };
    auto collect=[](const Snapshot &s,void *p) {
        auto &card=*static_cast<Card*>(p);
        assert(s.index==0 || s.index==1);
        auto i=s.index;
        Stored disk{};
        assert(decode_entry(encode_entry({8,1766361600000LL+s.end_ms,s,TimeBasis::network}),disk));
        const auto &r=disk.snap;
        assert(r.index==i && r.sensor.address==s.sensor.address && r.sensor.persist_s==s.sensor.persist_s);
        assert(r.window.start_ms==s.window.start_ms && r.end_ms==s.end_ms);
        assert(!card.count[i] || card.last[i].end_ms<=r.window.start_ms);
        ++card.count[i];card.good[i]+=r.window.good;card.bad[i]+=r.window.errors;
        card.last[i]=r;
    };
    static App sim;
    Config original=defaults();
    original.sensors[0]={Protocol::ec,10,1,0,3,10};
    original.sensors[1]={Protocol::ph,9,7,0,3,10};
    auto seed=pack(original,1);
    Record banks[2]={seed,{}};
    int cases=0;
    {
        Card d{};d.images[0]=d.images[2]=seed;
        sim.start(banks,false,true,0,{&seed,false,1});
        auto next=original;
        auto save=[&](unsigned commit,unsigned revision){
            assert(sim.queue(next));sim.persist(wr,rd,&d,commit,collect);
            assert(sim.screen().save==SaveState::ok && sim.screen().config_revision==commit);
            assert(sim.screen().chart_revision==revision);
        };
        next.sensors[1].period_s=4;save(1,0);
        next.sensors[1].persist_s=20;save(2,0);
        next.sensors[1].selected=1;save(3,1);
        next.sensors[1].selected=7;save(4,2);
        next.sensors[0].address=11;save(5,3);
        next.sensors[0].protocol=Protocol::ph;save(6,4);
        puts("PASS phone trace revision changes with bindings and selected fields, survives timing edits");
    }
    {
        Card d{};d.images[0]=d.images[2]=seed;
        sim.start(banks,false,true,0,{&seed,false,1});
        auto next=original;
        const auto &screen=sim.screen();
        Sample stable{};stable.status=Status::valid;stable.values[0]=11;
        assert(sim.accept(0,stable,collect,&d));
        const uint8_t choices[]={5,6,5};
        int64_t tick=100;
        for(auto mask:choices) {
            next.sensors[1].selected=mask;
            assert(sim.queue(next));
            sim.persist(wr,rd,&d,tick,collect);
            assert(screen.save==SaveState::ok);
            assert(screen.traces[0][0].used==1 && screen.traces[0][0].at(0).value==11);
            for(int field=0;field<width;++field) {
                assert(!screen.traces[1][field].used);
                assert(!screen.live_at(1,field,tick).valid);
            }
            for(int i=0;i<3;++i) {
                Sample p{};p.ms=tick+3000*i;p.mode_observed=true;
                p.status=i==1?Status::timeout:Status::valid;
                p.values[0]=7;p.values[1]=24;p.values[2]=12;
                assert(sim.accept(1,p,collect,&d));
                for(int field=0;field<width;++field) {
                    bool on=mask&(1<<field);
                    assert(screen.traces[1][field].used==(on?i+1:0));
                    Point got=screen.live_at(1,field,p.ms);
                    assert(got.valid==(on && i!=1));
                    if(got.valid) assert(got.ms==p.ms && got.value==p.values[field]);
                }
            }
            tick+=8000;
        }
        sim.start(banks,false,true,0,{&seed,false,1});
        for(const auto &trace:screen.traces)
            assert(!trace.used && !trace.head && !trace.selected);
        puts("PASS: meter field change, silence, timeout, recovery, switch back and restart");
    }
    const int when[]={0,1,9999,10000,10001,20000};
    for(auto cut:when) for(int wall=0;wall<2;++wall) for(int mask=1;mask<=3;++mask) for(int fault=0;fault<=2;++fault) {
        Card d{};d.images[0]=seed;d.images[2]=seed;d.fault=fault;
        sim.start(banks,false,true,0,{&seed,false,1});
        assert(!sim.screen().config_fault);
        if(wall) {
            Clock clk{};
            assert(clk.adjust(0,1766361600000LL,false));
            sim.timing().wall=true;
            assert(sim.sync_archive(clk,0,collect,&d) && sim.timing().active);
        }
        auto next=original;
        if(mask==3) strcpy(next.input_name[0],"test");
        for(int i=0;i<2;++i) {
            Sample s{};s.status=i?Status::timeout:Status::valid;s.values[0]=4;
            assert(sim.accept(i,s,collect,&d));
            if(mask&(1<<i)) next.sensors[i].persist_s=i?15:5;
        }
        assert(sim.queue(next) && sim.pending());
        sim.persist(wr,rd,&d,cut,collect);
        auto &view=sim.screen();
        assert(!sim.pending() && d.keys==(fault==1?1:2));
        assert(view.save==(fault==2?SaveState::locked:fault?SaveState::failed:SaveState::ok));
        assert(view.config_fault==(fault==2));
        if(fault==2) assert(view.decision.stopped && !sim.queue(next));
        assert(same_config(view.config,fault?original:next));
        if(fault==1) {
            assert(d.count[0]==unsigned(cut>=10000) && d.count[1]==d.count[0]);
            d.fault=0;
            assert(sim.queue(next));sim.persist(wr,rd,&d,cut,collect);
            assert(view.save==SaveState::ok);
        }
        for(int i=0;i<2;++i) {
            bool roll=(mask&(1<<i)) && fault!=2;
            assert(d.count[i]==unsigned(roll || cut>=10000));
            if(d.count[i]) {
                assert(d.last[i].sensor.persist_s==10);
                assert(d.last[i].end_ms==(cut>=10000?10000:cut));
            }
            const auto &slot=sim.poller().slot(i);
            assert(slot.due_ms==3000 && view.quality[i].used==1 && view.traces[i][0].used==1);
            assert(slot.window.start_ms==(roll?cut:cut/10000*10000));
            Sample s{};s.ms=cut<3000?3000:cut;s.status=Status::valid;s.values[0]=7;
            s.mode_observed=i==1;
            assert(sim.accept(i,s,collect,&d));
        }
        sim.advance(60000,collect,&d);
        for(int i=0;i<2;++i) {
            assert(d.good[i]==unsigned(i?1:2) && d.bad[i]==unsigned(i));
            auto length=1000*view.config.sensors[i].persist_s;
            const auto &s=d.last[i];
            assert(1000*s.sensor.persist_s==length && s.end_ms>s.window.start_ms);
            if(wall) assert((1766361600000LL+s.end_ms)%length==0);
            else assert(s.end_ms==s.window.start_ms+length);
        }
        ++cases;
    }
    assert(cases==108);
    // The two boot banks and the pending image are independent media.
    // Vary the exact point at which visibility of committed bytes is lost.
    int cuts=0;
    for(int change=0;change<10;change++) for(int fault=1;fault<=3;fault++)
    for(int cut=9999;cut<=10001;cut++) {
        Card d{};d.images[0]=d.images[2]=seed;d.fault=fault;
        sim.start(banks,false,false,0,{&seed,false,1});
        auto next=original;
        unsigned mask=2;
        switch(change) {
            case 0: next.sensors[1].address=8;break;
            case 1: next.sensors[1]={};break;
            case 2: next.sensors[1].protocol=Protocol::ec;break;
            case 3: next.sensors[1].period_s=4;break;
            case 4: next.sensors[1].selected=3;break;
            case 5: next.sensors[0].address=9;next.sensors[1].address=10;mask=3;break;
            case 6: next.baud=19200;mask=3;break;
            case 7: next.sensors[1].persist_s=12;mask=0;break;
            case 8: strcpy(next.input_name[0],"tilt");mask=0;break;
            case 9: next.sensors[2]=next.sensors[1];next.sensors[1].address=8;break;
        }
        Telegram telegram{};telegram.size=5;
        Sample v{};v.status=Status::valid;v.ms=9000;v.values[0]=7;
        for(int i=0;i<2;i++) {v.mode_observed=i==1;assert(sim.accept(i,v,collect,&d,&telegram));}
        assert(sim.queue(next));
        sim.persist(wr,rd,&d,cut,collect);
        const bool locked=fault!=1;
        assert(sim.screen().config_fault==locked && same_config(sim.screen().config,original));
        if(!locked) mask=0;
        else assert(sim.screen().decision.stopped && !sim.queue(next));
        assert(!lookup(sim.poller().config().sensors[2].protocol));
        for(int i=0;i<2;i++) {
            bool paused=mask&(1u<<i);
            const auto &view=sim.screen();
            assert(view.samples[i].status==(paused?Status::suspended:Status::valid));
            assert(view.wire[i].size==(paused?0:5) && view.quality[i].used==!paused);
            assert(view.traces[i][0].used==1 && view.traces[i][0].at(0).ms==9000);
            assert(view.live_at(i,0,cut-1).valid && view.live_at(i,0,cut).valid==!paused);
            assert(view.live_at(i,0,11000).valid==!paused);
            assert(view.quality[i].skipped==3);
            assert(view.attempted.baud==(locked?next.baud:0));
            if(locked) assert(view.attempted.sensors[i].address==next.sensors[i].address);
            assert(d.count[i]==unsigned(paused || cut>=10000));
            if(d.count[i]) assert(d.last[i].end_ms==(cut>=10000?10000:cut));
            assert(bool(lookup(sim.poller().config().sensors[i].protocol))==!paused);
        }
        for(int i=0;i<2;i++) {
            bool paused=mask&(1u<<i);
            v.ms=12000;v.mode_observed=i==1;
            assert(sim.accept(i,v,collect,&d)!=paused);
        }
        sim.advance(25000,collect,&d);
        for(int i=0;i<2;i++) {
            assert(d.good[i]==((mask&(1u<<i))?1u:2u));
            assert(!d.bad[i] && d.last[i].sensor.address==original.sensors[i].address);
        }
        Record boot[2]={d.images[0],d.images[1]};
        sim.start(boot,false,false,0,{&d.images[2],false,uint8_t(fault==2?3:1)});
        assert(same_config(sim.screen().config,fault==2?next:original));
        assert(sim.screen().config_fault==(fault==3));
        assert(!sim.screen().attempted.baud);
        if(fault==3) {
            assert(sim.screen().recoverable && sim.poller().due(0)<0);
            assert(sim.screen().samples[0].status==Status::suspended);
            d.fault=0;
            assert(sim.queue(original,true));sim.persist(wr,rd,&d,1);
            assert(!sim.screen().config_fault && sim.screen().samples[0].status==Status::waiting);
        }
        ++cuts;
    }
    assert(cuts==90);
    for(int instant=0;instant<2;instant++) for(int err=0;err<2;err++) {
        Card d{};d.images[0]=seed;d.fault=2;
        sim.start(banks,false,false,0,{&seed,false,1});
        Sample s{};s.ms=instant?10000:9999;s.status=err?Status::timeout:Status::valid;
        s.values[0]=0.4f;assert(sim.accept(0,s,collect,&d));
        auto edit=original;edit.baud=19200;assert(sim.queue(edit));
        sim.persist(wr,rd,&d,s.ms,collect);
        assert(d.count[0]==1 && d.last[0].end_ms==s.ms && d.good[0]==unsigned(!err));
        assert(d.last[0].window.start_ms==(instant?10000:0));
        assert(sim.screen().live_at(0,0,s.ms).valid==!err);
        assert(!sim.screen().live_at(0,0,s.ms+1).valid);
    }
    puts("PASS: 90 uncertain binding cuts with independent bank restart and recovery");
    // Exercise the same timestamp and admission code used before xQueueSend.
    // Leave just one free slot in the 32-item fallback, then cut two meters.
    struct Fifo {
        App *app;
        PendingWindow entries[42]{};
        unsigned used=0,limit=32;
        void drain(int64_t epoch) {
            for(unsigned i=0;i<used;++i) {
                const auto &packet=entries[i];
                Stored got{};
                assert(decode_entry(encode_entry({1,packet.stamp,packet.sample,packet.basis}),got));
                assert(got.epoch_ms==epoch+got.snap.end_ms && got.basis==TimeBasis::network);
                assert(got.snap.sensor.persist_s==10 && got.snap.index==int(i>31));
                assert(got.snap.window.good==1 && got.snap.window.errors==0);
                assert(got.snap.window.last[0]==float(i));
                app->archive_done(AppendResult::confirmed,packet.extra);
            }
            assert(!app->screen().queued && app->screen().records==used);
            used=0;
        }
    };
    auto push=[](const Snapshot &s,void *p) {
        auto &q=*static_cast<Fifo*>(p);
        q.app->offer_window(s,true,[&](const PendingWindow &entry){
            if(q.used>=q.limit) return false;
            q.entries[q.used++]=entry;
            return true;
        });
    };
    for(int full=0;full<2;++full) for(int fault=2;fault<=3;++fault) {
        constexpr int64_t utc=1766361600000LL,base=310000;
        Card d{};d.images[0]=seed;d.fault=fault;
        Fifo q{&sim};q.limit=full?40:42;
        sim.ordinary_limit(q.limit-slots);
        sim.start(banks,false,true,0,{&seed,false,1});
        sim.storage(Media::writable);
        Clock clk{};assert(clk.adjust(0,utc,false));
        assert(sim.sync_archive(clk,0,push,&q));
        Sample s{};s.status=Status::valid;
        for(int i=0;i<33;i++) {
            s.ms=i==32?base:i*10000;s.values[0]=float(i);s.mode_observed=i==32;
            assert(sim.accept(int(i==32),s,push,&q));
        }
        auto edit=original;edit.baud=19200;
        assert(sim.queue(edit) && !sim.commit(wr,rd,&d));
        sim.apply(false,base+3500,push,&q,&clk);
        assert(q.entries[32].extra==bool(full));
        fprintf(stderr,"fault %d capacity %u accepted %u lost %u\n",fault,q.limit,q.used,unsigned(sim.screen().lost));
        assert(q.used==33);
        for(unsigned i=31;i<q.used;i++) {
            const auto &sent=q.entries[i].sample;
            assert(sent.sensor.address==(i==31?10:9) && sent.end_ms==base+3500);
        }
        q.drain(utc);
        for(int i=0;i<2;i++) {s.ms=base+5000;assert(!sim.accept(i,s,push,&q));}
        sim.advance(base+20000,push,&q);
        assert(sim.screen().records==33 && !sim.screen().lost && !sim.screen().missed && !q.used);
    }
    puts("PASS: 4 uncertain shared UART changes, queue pressure, exact old short windows and late replies");
    // Full external and fallback queues. Track the tag of each entry, not
    // just the tail length: borrowed slots can outlive older normal items.
    struct Backlog {
        App *app;
        unsigned used,head,capacity;
        PendingWindow entries[Recorder::pending_capacity+2*slots];
        void pop(AppendResult result) {
            assert(used>head);
            app->archive_done(result,entries[head].extra);
            if(!keep_queued(result)) ++head;
            assert(app->screen().queued==used-head);
        }
    };
    static Backlog q8{};
    auto offer=[](const Snapshot &s,void *p) {
        auto &q=*static_cast<Backlog*>(p);
        q.app->offer_window(s,true,[&](const PendingWindow &entry){
            if(q.used-q.head>=q.capacity) return false;
            assert(q.used<sizeof(q.entries)/sizeof(q.entries[0]));
            q.entries[q.used++]=entry;
            return true;
        });
    };
    unsigned count8=0;
    const unsigned limits[]={32,Recorder::pending_capacity};
    for(auto n:limits) for(int edit=0;edit<5;edit++) for(int fault=0;fault<4;fault++)
    for(int phase=0;phase<3;phase++) for(int reserve=0;reserve<2;reserve++) {
        constexpr int64_t utc=1766361600000LL;
        auto c=defaults();
        for(int i=0;i<slots;i++) c.sensors[i]={Protocol::ec,uint8_t(i+1),1,0,6,10};
        assert(validate(c)==Error::ok);
        Record image[2]={pack(c,1),{}};
        sim.start(image,false,false,0,{&image[0],false,1});
        sim.storage(Media::writable);
        sim.ordinary_limit(n);
        q8.app=&sim;q8.head=q8.used=0;q8.capacity=n+reserve*slots;
        Clock clk{};assert(clk.adjust(0,utc,false));
        assert(sim.sync_archive(clk,0,offer,&q8));
        auto feed=[&](int64_t ms){
            for(int i=0;i<slots;i++) {
                Sample sample{};sample.ms=ms;sample.status=Status::valid;sample.values[0]=float(i+1);
                assert(sim.accept(i,sample,offer,&q8));
            }
        };
        int64_t at=0;
        for(unsigned j=0;j<=n/slots;j++,at+=10000) feed(at);
        at-=10000;
        assert(q8.used==n && sim.screen().queued==n && !sim.screen().lost);
        auto target=c;
        if(!edit) target.baud=19200;
        if(edit==1) target.sensors[7].address=40;
        if(edit==2) for(auto &s:target.sensors) s.persist_s=12;
        if(edit==3) strcpy(target.input_name[0],"tilt");
        if(edit==4) for(auto &s:target.sensors) s.period_s=8;
        Card d{};d.images[0]=image[0];d.fault=fault;
        assert(sim.queue(target) && sim.commit(wr,rd,&d)==(fault==0));
        if(phase==2) assert(clk.adjust(at+8999,utc+at+7500,false));
        auto apply_ms=at+(phase?10001:3500);
        sim.apply(!fault,apply_ms,offer,&q8,&clk);
        unsigned protect=(fault==1 || edit==3 || (edit==2 && fault))?0:edit==1?1:slots;
        unsigned added=reserve?protect:0;
        assert(q8.used==n+added);
        assert(sim.screen().lost==(phase?slots:protect)-added);
        for(unsigned i=n;i<q8.used;i++) {
            auto &p=q8.entries[i];
            assert(p.extra && p.sample.sensor.address==(edit==1?8:i-n+1));
            assert(p.sample.end_ms==at+(phase==2?8999:phase?10000:3500));
            assert(p.stamp==utc+p.sample.end_ms && p.sample.sensor.persist_s==10);
            assert(p.sample.window.good==1 && p.sample.window.last[0]==float(p.sample.sensor.address));
        }
        if(!fault && !edit && reserve) {
            q8.pop(AppendResult::not_started);
            for(int i=0;i<slots;i++) q8.pop(AppendResult::confirmed);
            feed(apply_ms+1);
            sim.advance(apply_ms+10001,offer,&q8);
            assert(q8.used==n+2*slots && !sim.screen().lost);
            for(unsigned i=n+slots;i<q8.used;i++) assert(!q8.entries[i].extra);
            while(q8.head<n) q8.pop(AppendResult::confirmed);
            q8.pop(AppendResult::not_started);
            q8.pop(AppendResult::uncertain);
            q8.pop(AppendResult::invalid);
            assert(sim.screen().missed==1 && sim.screen().unconfirmed==1);
        }
        while(q8.used>q8.head) q8.pop(AppendResult::confirmed);
        assert(!sim.screen().queued);
        count8++;
    }
    assert(count8==240);
    printf("PASS: %u storage cuts, ordinary 32/512, reserve 0/8, clock, 8 meters, FIFO reuse; item %zu bytes\n",count8,sizeof(PendingWindow));
    for(int full=0;full<2;++full) for(int adjust=0;adjust<2;++adjust) for(int early=0;early<2;++early) {
        constexpr int64_t utc=1766361600000LL,base=310000;
        Card d{};d.images[0]=seed;
        Fifo q{&sim};q.limit=full?32:34;
        sim.ordinary_limit(q.limit);
        sim.start(banks,false,true,0,{&seed,false,1});
        sim.storage(Media::writable);
        Clock clk{};assert(clk.adjust(0,utc,false));
        sim.timing().wall=true;assert(sim.sync_archive(clk,0,push,&q));
        Sample s{};s.status=Status::valid;
        for(int i=0;i<33;i++) {
            s.ms=i==32?base:i*10000;s.values[0]=float(i);s.mode_observed=i==32;
            assert(sim.accept(int(i==32),s,push,&q));
        }
        assert(q.used==31 && sim.screen().queued==31);
        auto edit=original;
        edit.sensors[0].persist_s=edit.sensors[1].persist_s=5;
        assert(sim.queue(edit) && sim.commit(wr,rd,&d));
        if(adjust) assert(clk.adjust(base+9999,utc+base+8749,false));
        assert(sim.sync_archive(clk,base+10001,push,&q));
        sim.apply(true,base+10001,push,&q);
        assert(q.used==unsigned(full?32:33) && sim.screen().queued==q.used);
        assert(q.entries[31].sample.end_ms==base+(adjust?9999:10000));
        assert(sim.screen().lost==unsigned(full) && sim.screen().missed==unsigned(full));
        q.drain(utc);
        for(int i=0;i<2;i++) {
            s.ms=base+(early?10500:12000);s.values[0]=float(4+i);s.mode_observed=i==1;
            assert(sim.accept(i,s,push,&q));
        }
        // After the backward step the corrected clock crosses a boundary
        // at +11250. An empty prefix must not extend the next full window.
        const int64_t due=base+(adjust?(early?11250:16250):15000);
        sim.advance(due-1,push,&q);assert(!q.used);
        sim.advance(due,push,&q);assert(q.used==2 && sim.screen().queued==2);
        for(int i=0;i<2;i++) {
            const auto &packet=q.entries[i];
            assert(packet.sample.index==i && packet.sample.window.start_ms==base+(adjust&&!early?11250:10001));
            assert(packet.sample.sensor.persist_s==5 && packet.sample.end_ms==due);
            assert(packet.stamp==utc+base+(adjust&&early?10000:15000) && packet.basis==TimeBasis::network);
            assert(packet.sample.window.good==1 && packet.sample.window.last[0]==float(4+i));
            sim.archive_done(AppendResult::confirmed);
        }
        assert(!sim.screen().queued && sim.screen().records+sim.screen().lost==35);
    }
    puts("PASS: two simultaneous closures, 31 queued, one or three free slots, -1250 ms correction and delayed decode");
    original.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    original.commands[0]={1,100,2};
    auto &rule=original.rules[0];
    rule.trigger=Trigger::all;rule.count=1;rule.enabled=1;rule.mask=1;
    rule.when[0]={10,Protocol::ec,0,0,8,7};
    assert(validate(original)==Error::ok);
    banks[0]=pack(original,1);
    // Offline transaction model. Capture the state seen by a new process
    // after each successful/failed write, including a lost acknowledgement.
    {
        using G=ConfigGate;
        using K=J::Key;
        using R=J::Read;
        struct Fixture {
            J::Field fields[5]{};
            unsigned calls=0,bad=0;
            bool lost=false;
            uint32_t inspect(uint8_t subject=0,uint64_t seal=0) const {
                bool uncertain=false;
                return J::boot(fields[0],fields[1],fields[2],
                    [](K,uint64_t){return true;},uncertain,fields[3],subject,seal,{},fields[4]);
            }
        };
        static Fixture state;
        auto read=[](K k){return state.fields[unsigned(k)];};
        auto put=[](K k,uint64_t value) {
            const bool fault=++state.calls==state.bad;
            if(k==K::reserve && value) value|=state.fields[4].value;
            if(!fault || state.lost) state.fields[unsigned(k)]={R::valid,uint32_t(value),uint32_t(value>>32)};
            return !fault;
        };
        {
            unsigned narrow=0, overwritten=0, gap=0;
            const auto all=H::word(P::configuration);
            const uint32_t subjects[]={H::review(33),J::tagged(H::word(P::pins,6),33)};
            for(unsigned i=0;i<=2;i+=2) for(auto other:subjects) {
                state={};
                state.fields[i]={R::valid,all};
                state.fields[2-i]={R::valid,other};
                if(H::review_in(state.inspect())!=G::several) ++narrow;
                G gate{read,put};assert(gate.prepare(81,true));gate.settle(true,22);
                if(gate.prior!=G::several || gate.object!=G::several) ++narrow;
            }
            for(unsigned i=1;i<128;++i) for(unsigned j=1;j<128;j<<=1) {
                state={};
                state.fields[0]={R::valid,J::tagged(H::word(P::pins,uint8_t(i)),33)};
                state.fields[1]=state.fields[2]={R::valid,0};
                bool uncertain=false;
                auto value=J::boot({R::error,0},state.fields[1],state.fields[2],put,uncertain);
                sim.start(banks,false,true,0,{&banks[0],false,1});
                sim.restore_marker(value);
                sim.latch_outputs(uint8_t(j));
                const auto seen=J::inspect(read);
                sim.retain_stop(seen);
                auto &h=sim.screen().hold;
                auto prior=J::tagged(J::stopped(h.reason,h.previous_pins),sim.screen().review_object);
                assert(J::save(sim.hold_target(),prior,put,[](bool){return true;},nullptr,0,0,0,&seen));
                auto after=state.inspect();
                if(H::pins_in(after)!=(i|j) || H::review_in(after)!=33) ++overwritten;
            }
            Config dormant=original; dormant.rules[0].enabled=false;
            Record quiet_banks[2]={pack(dormant,1),{}};
            sim.start(quiet_banks,false,true,0,{&quiet_banks[0],false,1});
            assert(sim.queue(original) && sim.pending());
            assert(sim.configuration_ready(Contacts::limit_ms,0));
            assert(!sim.configuration_ready(Contacts::limit_ms+1,0));
            if(sim.screen().hold.write==PauseWrite::idle || !sim.screen().decision.stopped) ++gap;
            fprintf(stderr,"full review narrowed=%u overwritten after read error=%u gap bypass=%u\n",narrow,overwritten,gap);
            // Exercise the same gate callback as the P4 before the bank
            // write, before unlock and on either side of its witness.
            static int step,stop_at;
            auto fresh=[]() {
                return sim.configuration_ready(500,++step==stop_at?249:250);
            };
            for(stop_at=0;stop_at<=4;++stop_at) {
                step=0;state={};
                Card test{};test.images[0]=test.images[2]=quiet_banks[0];
                sim.start(quiet_banks,false,true,0,{&quiet_banks[0],false,1});
                assert(sim.queue(original));
                G gate{read,put,fresh};
                auto ok=sim.commit_guarded(gate,wr,rd,&test);
                sim.apply(ok,550,nullptr,nullptr,nullptr,&gate);
                const auto seal=sim.stamp().seal();
                if(stop_at==1) {
                    assert(!ok && !test.keys && !state.calls && gate.refused);
                } else {
                    assert(ok && sim.screen().config.rules[0].enabled);
                    auto recovered=state.inspect(sim.stamp().subject,seal);
                    assert((recovered==J::run)==!stop_at);
                    if(stop_at) assert(H::review_in(recovered)==G::plan && gate.release_failed);
                }
                if(stop_at) assert(sim.screen().decision.stopped && sim.screen().hold.reason==P::gap);
            }
            // A retry must carry both masks even if the first primary
            // reread still fails and we can only persist to the other key.
            for(unsigned m=1;m<128;++m) for(unsigned unread=0;unread<=2;unread+=2) {
                state={};
                const auto hidden=J::tagged(H::word(P::pins,uint8_t(m)),53);
                state.fields[unread]={R::valid,hidden};
                auto partial=[&](K k) {return unsigned(k)==unread?J::Field{R::error,0}:read(k);};
                const auto seen=J::inspect(partial);
                const auto recent=H::word(P::pins,8);
                assert(!J::save(recent,recent,put,[](bool){return true;},nullptr,0,0,0,&seen));
                assert(state.fields[unread].value==hidden && state.fields[2-unread].value==recent);
                const auto reboot=state.inspect();
                assert(H::pins_in(reboot)==(m|8) && H::review_in(reboot)==53);
            }
            puts("PASS 254 persistent read faults, first enable at 250 ms and four 251 ms cut points");
            assert(!narrow && !overwritten && !gap);
        }
        {
            unsigned lost_trips=0,lost_cause=0,released=0,checked=0;
            const P reasons[]={P::gap,P::command};
            for(auto cause:reasons) {
                state={};state.fields[0]={R::valid,H::word(cause)};
                state.fields[1]=state.fields[2]={R::valid,0};
                bool uncertain=false;state.bad=1;
                auto missing=J::boot({R::error,0},state.fields[1],state.fields[2],put,uncertain);
                assert(uncertain);
                sim.start(banks,false,true,0,{&banks[0],false,1});
                sim.restore_marker(missing,true);sim.unconfirmed_stop();sim.set_hold(P::manual);
                const auto seen=J::inspect(read,true);
                sim.retain_stop(seen);
                auto target=sim.hold_target();
                assert(J::save(target,target,put,[](bool){return true;},nullptr,0,0,0,&seen));
                sim.confirm_marker(target,true);
                if(state.inspect()!=H::word(cause) || sim.screen().hold.reason!=cause) ++lost_cause;
            }
            const unsigned sets[]={3,5,6,7};
            for(unsigned i:sets) for(unsigned m=1;m<128;++m) {
                state={};state.fields[0]={R::valid,J::run};
                state.fields[1]=state.fields[2]={R::valid,0};state.fields[3]={R::valid,37,5};
                const auto seal=state.fields[3].seal();
                unsigned failures=i;
                auto transient=[&](K key) {
                    const auto bit=1u<<unsigned(key);
                    if(failures&bit) {failures^=bit;return J::Field{R::error,0};}
                    return read(key);
                };
                assert(!J::inspect(transient).readable);
                failures=i;
                assert(J::inspect(transient,true).readable);
                auto bad_read=[&](K key) {return i&(1u<<unsigned(key))?J::Field{R::error,0}:read(key);};
                const auto observed=J::inspect(bad_read,true);
                const auto stop=J::tagged(H::word(P::pins,uint8_t(m)),33);
                assert(!J::save(stop,stop,put,[](bool){return true;},nullptr,0,0,0,&observed));
                const auto reboot=state.inspect(80,seal);
                if(H::pins_in(reboot)!=m || H::decode(reboot)!=P::pins ||
                   H::review_in(reboot)!=(i==7?G::several:33)) {++lost_trips;continue;}
                auto seen=J::inspect(read);
                assert(seen.stop==reboot && seen.readable);
                auto trace=[&](K k,uint64_t word){
                    assert(put(k,word));++checked;
                    auto cold=state.inspect(80,seal);
                    if(cold!=(k==K::permission && word==reboot?J::run:reboot)) ++released;
                    return true;
                };
                assert(J::save(J::run,reboot,trace,[](bool){return true;},nullptr,80,seal,seen.primary,&seen));
                assert(state.inspect(80,seal)==J::run);
            }
            fprintf(stderr,"multi-read lost pin stops=%u/508 lost cause=%u/2 wrong resume=%u/%u\n",
                    lost_trips,lost_cause,released,checked);
            assert(!lost_trips && !lost_cause && !released);
        }
        {
            unsigned bypass=0;
            for(unsigned e=1;e<8;++e) for(unsigned prepared=0;prepared<=1;++prepared) {
                state={};
                const auto old=H::word(P::manual);
                state.fields[0]={R::valid,prepared?~old:J::run};
                state.fields[1]={R::valid,prepared?old:0};
                state.fields[2]={R::valid,0};
                auto partial=[&](K k) {return e&(1u<<unsigned(k))?J::Field{R::error,0}:read(k);};
                bool uncertain=false;
                auto result=J::boot(partial(K::hold),partial(K::permission),partial(K::lock),put,uncertain);
                assert(result!=J::run);
                if(state.inspect()==J::run) ++bypass;
            }
            for(unsigned m=1;m<128;++m) {
                state={};state.fields[0]={R::valid,J::run};
                state.fields[2]={R::valid,0};
                const auto marker=J::tagged(H::word(P::pins,uint8_t(m)),33);
                for(int bit=0;bit<32;++bit) {
                    state.fields[1]={R::valid,~marker^(1u<<bit)};
                    assert(state.inspect()!=J::run);
                }
                state.fields[1]={R::valid,~marker};
                G gate{read,put};
                assert(gate.prepare(33) && gate.prior==33 && state.fields[0].value==marker);
                gate.settle(true,55);
                assert(state.inspect(33,55)==marker);
            }
            fprintf(stderr,"boot read error allowed next boot=%u/14\n",bypass);
            assert(!bypass);
        }
        {
            unsigned stale=0,restart=0,overwritten=0;
            for(int n=0;n<4;n++) {
                sim.start(banks,false,true,0,{&banks[0],false,1});
                sim.restore_hold(P::manual);sim.level(0,1);
                HoldIntent shown(sim.screen(),P::active);
                if(n<2) {
                    sim.level(0,n?-1:0);if(n) sim.level(0,1);
                    if(sim.request_hold(shown)) ++stale;
                } else {
                    sim.level(1,0);
                    assert(sim.request_hold(shown));
                    sim.level(0,n==2?-1:0);
                    sim.confirm_marker(J::run,true);
                    if(!sim.screen().decision.stopped) ++restart;
                }
            }
            for(unsigned m=1;m<128;++m) {
                state={};state.fields[0]={R::valid,J::run};state.fields[2]={R::valid,0};
                state.fields[1]={R::valid,~J::tagged(H::word(P::pins,uint8_t(m)),33)};
                bool doubt=false;
                auto err=J::Field{R::error,0};
                J::boot(err,err,err,put,doubt);
                if(H::pins_in(state.inspect())!=m) ++overwritten;
            }
            fprintf(stderr,"stale consent=%u/2, released during change=%u/2, overwritten emergency=%u/127\n",
                    stale,restart,overwritten);
            assert(!stale && !restart && !overwritten);
        }
        {
            // Simulate losing each transport in sequence. The spare bit
            // keys remain writable even when the full words cannot change.
            unsigned ran=0,partial=0,lostmask=0,examined=0;
            const J::Field err{R::error,0};
            for(int attempt=0;attempt<3;++attempt) {
                state={};state.fields[0]={R::valid,J::run};
                state.fields[1]=state.fields[2]={R::valid,0};
                bool doubt=false;
                auto io=[&](K k,uint64_t v){
                    return (k==K::reserve || (attempt==0 && k!=K::hold)) && put(k,v);
                };
                if(attempt<2) {
                    auto cold=J::boot(attempt?err:read(K::hold),read(K::permission),read(K::lock),
                                      io,doubt,{},0,0,{},attempt?J::Field{}:err);
                    assert(cold!=J::run);
                } else {
                    auto m=H::word(P::manual);
                    state.fields[0].value=m;
                    bool landed=false;
                    auto final=[&](K k,uint64_t v){
                        if(!landed && k==K::permission && v==m) {landed=true;put(k,v);return false;}
                        return landed?io(k,v):put(k,v);
                    };
                    assert(!J::save(J::run,m,final,[](bool){return true;},&doubt));
                    assert(landed && doubt);
                }
                if(state.inspect()==J::run) ++ran;
            }
            // One write per bit on the real board. After any prefix of
            // setting B, all existing A bits must remain. After any prefix
            // of erase, the positive primary must contain their union.
            for(int a=1;a<=127;a++) for(int b=1;b<=127;b++) {
                state={};state.fields[0]={R::valid,J::run};state.fields[2]={R::valid,0};
                state.fields[4]={R::valid,uint32_t(a)};
                auto add=[&](K k,uint64_t v){
                    assert(k==K::reserve && v==unsigned(b));
                    for(unsigned mask=1;mask<128;mask<<=1) if(v&mask) {
                        put(k,mask);
                        if((H::pins_in(state.inspect())&a)!=a) ++lostmask;
                    }
                    return true;
                };
                auto unknown=J::inspect([&](K){return err;},true);
                auto trip=H::word(P::pins,uint8_t(b));
                assert(!J::save(trip,trip,add,[](bool){return true;},nullptr,0,0,0,&unknown));
                auto prior=state.inspect();
                assert(H::pins_in(prior)==(a|b) && H::review_in(prior)==G::several);
                auto observed=J::inspect(read);
                auto clear=[&](K k,uint64_t v) {
                    if(k!=K::reserve) return put(k,v);
                    assert(!v);
                    for(int bit=0;bit<8;++bit) {
                        state.fields[4].value&=~(1u<<bit);
                        ++examined;
                        if(state.inspect()!=prior) ++partial;
                    }
                    return true;
                };
                assert(J::save(J::run,prior,clear,[](bool){return true;},nullptr,0,0,observed.primary,&observed));
                assert(state.inspect()==J::run);
            }
            fprintf(stderr,"fallback restart=%u/3 lost prior=%u partial clear=%u/%u\n",ran,lostmask,partial,examined);
            assert(!ran && !lostmask && !partial);
        }
        // A previous positive release belongs to that stop, even if
        // another configuration revision now requires its own review.
        unsigned wrong=0;
        for(unsigned mask=1;mask<128;++mask) {
            const auto old=J::tagged(H::word(P::pins,uint8_t(mask)),33);
            state={};state.fields[0]={R::valid,~old};state.fields[1]={R::valid,old};
            state.fields[2]={R::valid,H::review(71)};state.fields[3]={R::valid,11,4};
            if(state.inspect(71,22)!=H::review(71)) ++wrong;
            state.fields[1].value=0;
            assert(H::pins_in(state.inspect(71,22))==mask && H::review_in(state.inspect(71,22))==1);
        }
        unsigned unsafe=0;
        for(unsigned source=0;source<2;source++) {
            state={};state.fields[0]={R::valid,J::run};state.fields[1]={R::valid,0};
            state.fields[2]={R::valid,0};state.fields[3]={R::valid,11,4};
            state.fields[source*2].value=H::word(P::configuration);
            assert(state.inspect(33,state.fields[3].seal())!=J::run);
            G gate{read,put};assert(gate.prepare(81,true));
            gate.settle(true,22);
            if(state.inspect(gate.object,22)==J::run || gate.prior!=G::several) ++unsafe;
        }
        fprintf(stderr,"after-release misidentified=%u, old review lost or unlabelled=%u\n",wrong,unsafe);
        assert(!wrong && !unsafe);
        unsigned missing_review=0,revived=0,read_revived=0;
        const uint32_t extra_stops[]={H::word(P::manual),H::word(P::gap),H::word(P::command),H::word(P::pins,69)};
        for(auto stop:extra_stops) {
            for(unsigned source=0;source<=2;source+=2) {
                state={};
                state.fields[source]={R::valid,H::word(P::configuration)};
                state.fields[2-source]={R::valid,stop};
                auto current=state.inspect();
                if(H::review_in(current)!=G::several || H::decode(current)!=H::decode(stop) ||
                   H::pins_in(current)!=H::pins_in(stop)) ++missing_review;
            }
        }
        for(unsigned mask=1;mask<128;++mask) {
            const auto old=J::tagged(H::word(P::pins,uint8_t(mask)),33);
            state={};state.fields[0]={R::valid,~old};state.fields[1]={R::valid,old};
            state.fields[2]={R::valid,H::review(71)};state.fields[3]={R::valid,11,4};
            auto fresh=state;
            bool uncertain=true;
            auto read_failed=J::boot(state.fields[0],state.fields[1],{R::error,0},put,uncertain,state.fields[3],71,22);
            if(uncertain || read_failed!=H::review(71) || state.inspect(71,22)!=H::review(71)) ++read_revived;
            state=fresh;
            auto trace=[&](K key,uint64_t value) {
                bool ok=put(key,value);
                const auto current=state.inspect(71,22);
                if(current!=(key==K::permission && value?J::run:H::review(71))) ++revived;
                return ok;
            };
            assert(J::save(J::run,H::review(71),trace,[](bool){return true;},nullptr,71,22));
        }
        fprintf(stderr,"mixed legacy lost=%u revived=%u lock-error revived=%u\n",missing_review,revived,read_revived);
        assert(!missing_review && !revived && !read_revived);
        unsigned pin_overwrite=0,old_trip=0;
        for(unsigned mask=1;mask<128;++mask) {
            sim.start(banks,false,true,0,{&banks[0],false,1});
            sim.restore_marker(H::word(P::configuration));
            sim.latch_outputs(uint8_t(mask));
            auto previous=J::tagged(H::word(P::pins,uint8_t(mask)),sim.screen().review_object);
            state={};
            assert(J::save(sim.hold_target(),previous,put,[](bool){return true;}));
            if(H::review_in(state.inspect())!=G::several || H::pins_in(state.inspect())!=mask) ++pin_overwrite;
            auto old=H::word(P::pins,uint8_t(mask)),late=H::word(P::gap);
            state={};state.fields[0]={R::valid,~old};state.fields[1]={R::valid,old};state.fields[2]={R::valid,late};
            assert(state.inspect()==late);
            auto check_write=[&](K key,uint64_t value) {
                auto ok=put(key,value);
                if(state.inspect()!=(key==K::permission && value?J::run:late)) ++old_trip;
                return ok;
            };
            assert(J::save(J::run,late,check_write,[](bool){return true;}));
        }
        fprintf(stderr,"legacy review overwritten=%u previous trip revived=%u\n",pin_overwrite,old_trip);
        assert(!pin_overwrite && !old_trip);
        // The lock was unreadable once. The original tap cannot
        // approve a pin discrepancy previously hidden behind that error.
        for(unsigned mask=1;mask<128;++mask) for(int edited=0;edited<2;++edited) {
            sim.start(banks,false,true,0,{&banks[0],false,1});
            state={};state.fields[0]={R::valid,J::run};state.fields[3]={R::valid,77,9};
            auto pins=J::tagged(H::word(P::pins,uint8_t(mask)),33);
            state.fields[2]={R::valid,pins};
            bool uncertain=false;
            auto shown=J::boot(state.fields[0],{},{R::error,0},put,uncertain,state.fields[3],33,state.fields[3].seal());
            assert(shown==H::review(33) && !uncertain);
            sim.restore_marker(shown);
            if(edited) {
                G gate{read,put};assert(gate.prepare(81,true));gate.settle(true,88);
            }
            sim.set_hold(P::active);
            auto count=state.calls;
            assert(!sim.verify_resume(shown,J::inspect(read)));
            assert(sim.screen().decision.stopped && sim.screen().hold.previous_pins==mask &&
                   sim.screen().review_object==33 && sim.screen().hold.reason==P::pins && state.calls==count);
            sim.observe_outputs(0,100);
            sim.set_hold(P::active,100);
            assert(!sim.verify_resume(pins,{0,0,false}));
            assert(sim.screen().decision.stopped && sim.screen().hold.write==PauseWrite::failed);
            sim.set_hold(P::active,100);
            assert(sim.verify_resume(pins,J::inspect(read)));
        }
        puts("PASS 254 additional stops found before release, including edit and unreadable retry");
        unsigned runs=0,edges=0;
        for(int start=0;start<8;start++) for(int fault=0;fault<=3;fault++)
        for(unsigned bad=0;bad<5;bad++) for(int lost=0;lost<2;++lost) {
            state={};state.bad=bad;state.lost=lost;
            if(start) state.fields[0]={R::valid,start==2?H::word(P::manual):
                start==3?H::word(P::pins,69):start==4?H::word(P::command):
                start==5?H::word(P::gap):start==6?J::tagged(H::word(P::pins,69),33):J::run};
            if(start==7) state.fields[2]={R::valid,H::review(33)};
            Card d{};d.images[0]=d.images[2]=banks[0];d.fault=fault;
            sim.start(banks,false,true,0,{&banks[0],false,1});
            const auto initial=state.inspect();
            sim.restore_marker(initial);
            auto next=original;next.sensors[1].selected=3;
            assert(sim.queue(next) && sim.pending());
            G gate{read,put};
            auto guarded_write=[](int k,const Record &v,void *p) {
                auto &card=*static_cast<Card*>(p);
                assert(state.inspect()!=J::run && H::review_in(state.inspect()));
                ++card.keys;
                if((card.fault==1 && k==staging_slot) || (card.fault==3 && k!=staging_slot)) return false;
                card.images[k]=v;return true;
            };
            bool ok=sim.commit_guarded(gate,guarded_write,rd,&d);
            sim.apply(ok,4999,collect,&d,nullptr,&gate);
            const auto stamp=sim.stamp();
            if(ok) {
                const auto &r=d.images[stamp.slot-1];
                assert(stamp.subject==gate.object && stamp.subject==r.subject());
                assert(stamp.crc==checksum(r.bytes,r.size()-4));
            }
            const auto recovered=state.inspect(stamp.subject,stamp.seal());
            const auto &snap=sim.screen();
            if(gate.refused) {
                assert(!ok && !d.keys && snap.save==SaveState::failed && snap.gate_refused);
                assert(snap.config.sensors[1].selected==7);
            } else {
                assert(d.keys==(fault==1?1:2) && ok==!fault);
                if(fault>=2 || gate.release_failed || start>=6) {
                    assert(snap.decision.stopped && recovered!=J::run);
                    assert(H::review_in(recovered)==(start>=6?1:17));
                    assert(snap.review_object==H::review_in(recovered));
                } else assert(recovered==initial);
            }
            if(start==3 || start==6) assert(H::pins_in(recovered)==69);
            if(start>=2 && start<=5) assert(H::decode(recovered)==H::decode(initial));
            ++runs;
        }
        for(unsigned id=1;id<=255;++id) for(unsigned bit=0;bit<32;++bit) {
            auto damaged=H::review(uint8_t(id))^(1u<<bit);
            assert(!J::valid_stop(damaged) && H::decode(damaged)==P::unreadable);
        }
        // A new stop can supersede a resume after the lock was cleared
        // and before the new permission is durable. Both reasons survive.
        for(unsigned mask=0;mask<=127;++mask) for(int attempt=0;attempt<2;++attempt) {
            const auto reason=mask?P::pins:P::gap;
            const auto prior=J::tagged(H::word(P::manual),33);
            state={};
            state.fields[0]={R::valid,H::word(P::manual)};state.fields[2]={R::valid,H::review(33)};
            assert(!J::save(J::run,prior,put,[](bool fresh){return !fresh;}));
            assert(state.fields[2].value==0 && state.inspect()==prior);
            if(attempt) state.bad=state.calls+1;
            assert(J::save(H::word(reason,uint8_t(mask)),prior,put,[](bool){return true;})==!attempt);
            auto restored=state.inspect();
            assert(H::review_in(restored)==33 && H::decode(restored)==reason && H::pins_in(restored)==mask);
            sim.start(banks,false,true,0,{&banks[0],false,1});
            sim.restore_marker(restored);
            assert(sim.screen().log.used && sim.screen().log.at(0).pause==reason);
        }
        // The readable primary may be conservatively stopped on transient
        // lock read failure. An unread pin mask must not be overwritten.
        for(int mask=1;mask<=127;++mask) {
            state={};
            auto old=J::tagged(H::word(P::pins,uint8_t(mask)),33);
            state.fields[0]={R::valid,J::run};state.fields[2]={R::valid,old};
            state.fields[3]={R::valid,1234,9};
            bool uncertain=true;
            auto r=J::boot(state.fields[0],state.fields[1],{R::error,0},put,uncertain,state.fields[3],33,state.fields[3].seal());
            assert(!uncertain && r!=J::run && state.fields[2].value==old && state.inspect(33,state.fields[3].seal())==old);
        }
        constexpr uint64_t seal=0x123456789abcdef0ull;
        for(unsigned missing=0;missing<16;missing++) {
            state={};state.fields[0]={R::valid,J::run};state.fields[1]={R::valid,0};
            state.fields[2]={R::valid,H::review(81)};state.fields[3]={R::valid,0x12,345};
            for(unsigned i=0;i<4;i++) if(missing&(1u<<i)) state.fields[i]={};
            bool uncertain=true;
            auto prior=J::boot(state.fields[0],state.fields[1],state.fields[2],put,uncertain,state.fields[3],81,seal);
            assert(!uncertain && H::review_in(prior)==81 && H::review_in(state.inspect(81,seal))==81);
        }
        // Lock cleared in an older snapshot, unrelated approval from a
        // different slot or generation, and first config after wrapping.
        for(unsigned n=0;n<2;++n) {
            const auto revision=n?seal:uint64_t(0);
            state={};
            state.fields[0]={R::valid,J::run};state.fields[2]={R::valid,0};
            assert(H::review_in(state.inspect(81,revision))==81);
            assert(put(K::witness,revision));
            assert(state.inspect(81,revision)==J::run);
            for(unsigned bit=0;bit<64;bit++)
                assert(H::review_in(state.inspect(81,revision^(uint64_t(1)<<bit)))==81);
        }
        {
            bool uncertain=true;
            state={};state.fields[0]={R::valid,J::run};
            auto prior=J::boot(state.fields[0],{},{},put,uncertain,{},0,0,{R::valid,H::review(81)});
            assert(!uncertain && H::review_in(prior)==81);
            state.fields[2]={R::valid,0};state.fields[3]={R::valid,1234,1};
            assert(H::review_in(state.inspect(0,seal))==1);
            assert(state.inspect(0,state.fields[3].seal())==J::run);
            for(unsigned missing=0;missing<16;missing++) {
                state={};
                if(!(missing&1)) state.fields[0]={R::valid,J::run};
                if(!(missing&2)) state.fields[1]={R::valid,0};
                if(!(missing&4)) state.fields[2]={R::valid,H::review(71)};
                if(!(missing&8)) state.fields[3]={R::valid,123,5};
                auto stop=J::boot(state.fields[0],state.fields[1],state.fields[2],put,uncertain,state.fields[3],71,seal);
                assert(!uncertain && H::review_in(stop)==71);
                G gate{read,put};
                assert(gate.prepare(80,true) && gate.object==71 && gate.prior==71);
                gate.settle(true,seal+1);
                assert(H::review_in(state.inspect(71,seal+1))==71);
            }
        }
        // Inject a request at each side of the final NVS clear, and test
        // refusing an edit while an earlier stop is not yet confirmed.
        static unsigned checkpoint,interrupt;
        auto ready=[](){return ++checkpoint!=interrupt;};
        for(int stage=0;stage<=1;stage++) for(unsigned when=1;when<=(stage?3u:4u);when++) for(int kind=0;kind<=1;kind++) {
            interrupt=when;checkpoint=0;state={};
            Card d{};d.images[0]=d.images[2]=banks[0];d.fault=stage;
            sim.start(banks,false,true,0,{&banks[0],false,1});
            sim.level(0,0);
            Sample s{};s.status=Status::valid;s.values[0]=6;
            assert(sim.accept(0,s,collect,&d));
            for(int t=0;t<3000;t+=100) sim.decide(t,-1);
            s.ms=3000;s.values[0]=8;assert(sim.accept(0,s,collect,&d));
            sim.decide(3000,-1);
            assert(sim.screen().decision.duty[0]==100);
            auto next=original;
            if(kind) next.sensors[0].persist_s=6;else next.sensors[1].selected=3;
            assert(sim.queue(next));
            G gate{read,put,ready};
            auto saved=sim.commit_guarded(gate,wr,rd,&d);
            sim.apply(saved,4999,collect,&d,nullptr,&gate);
            if(when==1) {
                assert(gate.refused && !saved && !state.calls && !d.keys);
            } else {
                assert(saved==!stage && sim.screen().release_failed && sim.screen().decision.stopped);
                assert(sim.screen().interrupted==1 && sim.screen().running_at_save==1);
                assert(H::review_in(state.inspect(sim.stamp().subject,sim.stamp().seal()))==(kind?16:17));
            }
        }
        puts("PASS 256 superseded resumes, 127 lock read errors, independent record loss and 12 interrupted releases");
        const unsigned subject_ids[]={1,17,33,53,71,81};
        for(unsigned id:subject_ids) for(unsigned k=0;k<=133;++k) {
            const auto before=k<128?H::word(P::pins,uint8_t(k)):k==128?H::word(P::manual):
                k==129?H::word(P::gap):k==130?H::word(P::command):k==131?J::unknown:
                k==132?H::word(P::configuration):H::review(uint8_t(id));
            // A pre-ID review plus any narrower tag requires a full
            // review, including after an interruption of its own release.
            const auto expected=k==132?unsigned(G::several):id;
            const auto prior=J::tagged(before,uint8_t(expected));
            assert(J::valid_stop(prior) && H::review_in(prior)==expected);
            for(int bit=0;bit<32;++bit) {
                assert(!J::valid_stop(prior^(1u<<bit)));
                assert(J::recover(~prior^(1u<<bit),prior)!=J::run);
            }
            for(unsigned bad=0;bad<=6;bad++) for(int lost=0;lost<2;++lost) {
                state={};state.bad=bad;state.lost=lost;
                state.fields[0]={R::valid,before};state.fields[2]={R::valid,H::review(uint8_t(id))};
                const bool ok=J::save(J::run,prior,put,[](bool){return true;},nullptr,uint8_t(id),seal);
                const auto after=state.inspect(uint8_t(id),seal);
                assert(ok==!bad && (after==J::run)==ok);
                if(!ok) {
                    assert(H::review_in(after)==expected && H::pins_in(after)==H::pins_in(before));
                    if(k!=131) assert(H::decode(after)==H::decode(before));
                }
                ++edges;
            }
        }
        for(unsigned key=0;key<4;key++) {
            state={};state.fields[key].status=R::error;
            G gate{read,put};assert(!gate.prepare(17) && !state.calls);
        }
        printf("PASS protected configuration %u transactions and %u resume interruptions, 4 unreadable fields\n",runs,edges);
    }
    // Hold the display snapshot constant across the deadline. A save receipt
    // must distinguish an interrupted cycle from a normally completed one.
    for(int fault=0;fault<=3;fault++) for(int cut=4999;cut<=5001;cut++) for(int restart=0;restart<=1;restart++) {
        Card d{};d.images[0]=d.images[2]=banks[0];
        sim.start(banks,false,true,0,{&banks[0],false,1});
        const auto &receipt=sim.screen();
        assert(!receipt.interrupted && !receipt.running_at_save);
        sim.level(0,0);
        Sample s{};s.status=Status::valid;s.values[0]=6;
        assert(sim.accept(0,s,collect,&d));
        for(int t=0;t<3000;t+=100) sim.decide(t,-1);
        s.ms=3000;s.values[0]=8;
        assert(sim.accept(0,s,collect,&d));
        for(int t=3000;t<=4990;t+=10) sim.decide(t,-1);
        assert(receipt.decision.duty[0]==100 && receipt.decision.started_ms[0]==3000);
        auto edit=original;
        if(restart) edit.sensors[1].selected=3;
        else edit.sensors[0].persist_s=6;
        assert(sim.queue(edit));
        d.fault=fault;
        sim.persist(wr,rd,&d,cut,collect);
        const bool stopped=fault>=2 || (restart && !fault);
        assert(receipt.hold.reason==(fault>=2?Pause::configuration:Pause::active));
        assert(receipt.hold.write==(fault>=2?PauseWrite::pending:PauseWrite::idle));
        if(fault>=2) {
            auto word=sim.hold_target();
            assert(Hold::decode(word)==Pause::configuration);
            sim.confirm_marker(word,true);
            assert(receipt.decision.stopped && receipt.hold.write==PauseWrite::idle);
            assert(!sim.request_hold({receipt,Pause::active},cut));
        }
        assert(receipt.running_at_save==(cut<5000));
        assert(receipt.interrupted==(cut<5000 && stopped));
        assert(receipt.save==(!fault?SaveState::ok:fault==1?SaveState::failed:SaveState::locked));
        // The operator may not see the first frame until after the pulse expires.
        for(int t=cut;t<=5120;t+=10) sim.decide(t,-1);
        assert(!receipt.decision.duty[0] && sim.shadow(5120).empty());
        assert(receipt.running_at_save==(cut<5000));
        assert(receipt.interrupted==(cut<5000 && stopped));
        if(!fault) {
            assert(sim.queue(edit));
            assert(!sim.pending() && !receipt.interrupted && !receipt.running_at_save);
        }
    }
    puts("PASS: 24 exact-deadline save receipts, delayed display and replay");
    for(int event=0;event<7;++event) {
        Card d{};d.images[0]=d.images[2]=banks[0];
        sim.start(banks,false,true,0,{&banks[0],false,1});
        sim.level(0,0);
        Sample s{};s.status=Status::valid;s.values[0]=6;
        assert(sim.accept(0,s,collect,&d));
        for(int t=0;t<3000;t+=100) sim.decide(t,-1);
        s.ms=3000;s.values[0]=8;
        assert(sim.accept(0,s,collect,&d));sim.decide(3000,-1);
        assert(sim.screen().decision.duty[0]==100);
        auto edit=original;edit.sensors[0].persist_s=6;
        if(event==5) edit.sensors[1].selected=3; // Mixed edit must keep the existing disarm path.
        assert(sim.queue(edit));
        if(event==1) sim.level(0,1);
        if(event==2) sim.level(0,-1);
        if(event==3) sim.halt(true,3020);
        if(event==4) d.fault=2;
        if(event==6) d.fault=1;
        sim.decide(3050,-1);
        sim.persist(wr,rd,&d,3100,collect);
        const bool running=event==0 || event==6;
        assert(bool(sim.screen().decision.duty[0])==running && sim.shadow(3100).empty()!=running);
        if(event==1 || event==2) assert(sim.screen().decision.state[0]==Decision::interlock);
        if(event==3 || event==4) assert(sim.screen().decision.stopped);
        if(running) {
            for(int t=3100;t<5000;t+=100) {
                sim.decide(t,-1);
                assert(sim.screen().decision.started_ms[0]==3000 && sim.screen().decision.duty[0]==100);
            }
            sim.decide(4999,-1);assert(sim.screen().decision.duty[0]==100);
            sim.decide(5000,-1);assert(!sim.screen().decision.duty[0] && sim.shadow(5000).empty());
        }
    }
    puts("PASS: exact running deadline, DI trip and loss, pause, uncertain commit, mixed write and refused staging");
    // Treat flash latency and skipped RTU frames independently. Keep the
    // input and decision task running while the bus task is committing.
    original.sensors[0].period_s=1;
    banks[0]=pack(original,1);
    const int arrivals[]={2999,3000,3010,3991};
    for(int at:arrivals) for(int full=0;full<2;++full) {
        Card d{};d.images[0]=d.images[2]=banks[0];
        sim.start(banks,false,false,0,{&banks[0],false,1});
        sim.level(0,0);
        Sample s{};s.status=Status::valid;s.values[0]=6;
        assert(sim.accept(0,s,collect,&d));
        for(int t=0;t<1990;t+=100) sim.decide(t,-1);
        s.ms=1990;s.values[0]=8;assert(sim.accept(0,s,collect,&d));sim.decide(1990,-1);
        assert(sim.screen().decision.duty[0]==100);
        if(full) for(unsigned k=0;k<Recorder::pending_capacity;++k) sim.archive_queued();
        auto edit=original;edit.sensors[0].persist_s=5;
        assert(sim.queue(edit));
        for(int t=2000;t<at;t+=100) sim.decide(t,-1);
        assert(sim.commit(wr,rd,&d));
        auto overflow=[](const Snapshot &,void *p) {static_cast<App*>(p)->stored(false);};
        if(full) sim.apply(true,at,overflow,&sim);
        else sim.apply(true,at,collect,&d);
        assert(sim.screen().missed==unsigned(full) && sim.screen().lost==unsigned(full));
        assert(sim.screen().queued==(full?Recorder::pending_capacity:0));
        assert(sim.poller().slot(0).due_ms==2000);
        s.ms=at;assert(sim.accept(0,s,collect,&d));sim.decide(at,-1);
        assert(sim.screen().samples[0].skipped==unsigned(at>=3000));
        assert(bool(sim.screen().decision.duty[0])==(at<3000));
        assert(sim.shadow(at).empty()==(at>=3000));
    }
    puts("PASS: 8 delayed replies across a storage save, 2999 vs 3000 ms, simulated queue overflow reported once");
    puts("PASS: 108 archive edits, two meters, aligned and relative, retry and uncertain, exact HCW2 cuts");
}
static void display_preference_tests() {
    using R=LightStore::Read;
    using Word=LightStore::Word;
    struct Disk {
        Word lcd{},theme{};
        int writes=0,fail=0;
        bool landed=false,mismatch=false;
        Word &slot(const char *key) {
            assert(!strcmp(key,"lcd") || !strcmp(key,"lcd_theme"));
            return !strcmp(key,"lcd")?lcd:theme;
        }
        LightSave edit(Lighting before,Lighting value) {
            return LightStore::edit(before,value,[&](const char *key) {return slot(key);},
                [&](const char *key,uint32_t bits) {
                    bool lost=++writes==fail;
                    if(!lost || landed) slot(key)={R::valid,bits^unsigned(mismatch)};
                    return !lost;
                });
        }
        LightSave boot(Lighting &value) const {return LightStore::restore(lcd,theme,value);}
    };
    Lighting lamp{30,15,false};
    Disk fresh;
    assert(fresh.boot(lamp)==LightSave::idle && lamp.dark && lamp.brightness==100 && !lamp.delay_min);
    const auto failed=LightSave::failed,ok=LightSave::ok;
    assert(fresh.edit({},{19,1})==failed && fresh.edit({},{80,129})==failed && !fresh.writes);
    const uint8_t delays[]={0,1,5,15};
    int count=0;
    for(uint8_t level=20;level<=100;level++) for(auto delay:delays) {
        // Independent 295 format. A legacy reader validates all eight delay bits.
        uint32_t old=level+(delay<<8);
        old|=(old^0xffffu)<<16;
        Disk disk{{R::valid,old}};
        assert(disk.boot(lamp)==LightSave::idle && lamp.dark && lamp.brightness==level && lamp.delay_min==delay);
        assert(!disk.writes && disk.theme.status==R::missing);
        for(int i=0;i<2;i++) {
            auto before=lamp;
            lamp.dark=i;
            assert(disk.edit(before,lamp)==ok && disk.lcd.bits==old && disk.writes==i+1);
            assert(disk.boot(lamp)==LightSave::idle && lamp.dark==i && lamp.brightness==level && lamp.delay_min==delay);
            for(int bit=0;bit<32;bit++) {
                Disk bad=disk;
                bad.theme.bits^=1u<<bit;
                Lighting out;
                assert(bad.boot(out)==LightSave::damaged && out.dark && out.brightness==level && out.delay_min==delay);
                bad=disk;
                bad.lcd.bits^=1u<<bit;
                assert(bad.boot(out)==LightSave::damaged && out.dark==i && out.brightness==100 && !out.delay_min);
            }
        }
        disk={{R::valid,old^0x80008000u}};
        assert(disk.boot(lamp)==LightSave::idle && lamp.dark && lamp.brightness==level && lamp.delay_min==delay);
        assert(disk.edit(lamp,lamp)==ok && disk.lcd.bits==old && disk.writes==1);
        disk={{R::valid,old^0x80008000u}};
        assert(disk.edit(lamp,{level,delay,false})==ok && disk.lcd.bits==old && disk.writes==2);
        count++;
    }
    assert(count==324);
    // A 295 rollback can update the LCD word without disturbing a stored theme.
    assert(fresh.edit({},{70,1})==ok && fresh.edit({70,1},{70,1,false})==ok && fresh.writes==2);
    fresh.lcd.bits=0xfeaf0150u;
    assert(fresh.boot(lamp)==LightSave::idle && lamp.brightness==80 && lamp.delay_min==1 && !lamp.dark);
    assert(fresh.edit(lamp,{35,5,false})==ok && fresh.writes==3 && fresh.theme.bits==LightStore::day);
    for(int fail=1;fail<=2;fail++) for(int landed=0;landed<=1;landed++) {
        Disk cut{};
        cut.fail=fail;cut.landed=landed;
        assert(cut.edit({},{100,0,false})==failed && cut.writes==fail);
        assert(cut.boot(lamp)==LightSave::idle && lamp.dark==!(fail==2 && landed));
        assert(lamp.brightness==100 && !lamp.delay_min);
        assert(cut.edit({},{100,0,false})==ok && cut.boot(lamp)==LightSave::idle && !lamp.dark);
        assert(cut.writes>fail);
    }
    for(int theme=0;theme<=1;theme++) {
        Disk bad=fresh;
        (theme?bad.theme:bad.lcd).status=R::error;
        assert(bad.boot(lamp)==LightSave::damaged);
        auto changed=lamp;
        if(theme) changed.dark=!lamp.dark;
        else changed.brightness=70;
        assert(bad.edit(lamp,changed)==failed && bad.writes==3);
        bad=fresh;
        bad.mismatch=true;
        assert(bad.edit({35,5,false},theme?Lighting{35,5,true}:Lighting{50,5,false})==failed);
        assert(bad.boot(lamp)==LightSave::damaged);
    }
    for(int theme=0;theme<=1;theme++) {
        Disk disk{{R::valid,Lighting{60,5}.pack()},{R::valid,LightStore::day}};
        auto &sibling=theme?disk.lcd:disk.theme;
        sibling.status=R::error;
        auto unknown=sibling.bits;
        assert(disk.boot(lamp)==LightSave::damaged);
        auto target=lamp;
        if(theme) target.dark=true;
        else target.brightness=70;
        auto only=theme?LightSave::theme_only:LightSave::brightness_only;
        disk.fail=1;disk.landed=true;
        assert(disk.edit(lamp,target)==failed && disk.writes==1);
        disk.fail=2;
        assert(disk.edit(lamp,target)==failed && disk.writes==2);
        assert(disk.edit(lamp,target)==only && disk.writes==3);
        assert(sibling.bits==unknown && sibling.status==R::error);
        assert(disk.boot(lamp)==LightSave::damaged && lamp.dark && lamp.pack()==target.pack());
        sibling.status=R::valid;
        assert(disk.boot(lamp)==LightSave::idle && lamp.dark==theme && lamp.delay_min==5);
        assert(lamp.brightness==(theme?60:70));
    }
    puts("PASS: 324 legacy LCD words, both themes, rollback edits, bit flips, interrupted writes and readback failure");
}

static void storage_checksum_compatibility() {
    const uint8_t standard[]="123456789";
    assert(hc::checksum(standard,9)==0xcbf43926u);
    assert(hc::checksum(nullptr,0)==0 && hc::extend_checksum(17,nullptr,0)==17);
    // Independent byte-by-byte oracle. Check every prefix and chunk seam
    // for journal records and longer settings, files and streamed payloads.
    static uint8_t buf[16384+8];
    uint32_t seed=17;
    for(auto &byte:buf){seed=seed*1664525u+1013904223u;byte=uint8_t(seed>>24);}
    unsigned checked=0;
    for(unsigned shift=0;shift<8;shift++) {
        const auto *p=buf+shift;
        uint32_t v=~0u;
        for(unsigned n=1;n<=16384;++n) {
            v^=p[n-1];
            for(int bit=0;bit<8;bit++)v=(v>>1)^((v&1)?0xedb88320u:0u);
            if(n>256 && n%997 && n!=16384 && (n&(n-1)))continue;
            assert(hc::checksum(p,n)==~v);
            for(unsigned j=0;j<=n;j+=(n>256?257:1)){
                auto prior=hc::checksum(p,j);
                assert(hc::extend_checksum(prior,p+j,n-j)==~v);
                checked++;
            }
        }
    }
    printf("PASS: archive checksum alignment, record compatibility and %u streaming boundaries\n",checked);
}
void storage_tests() {
    storage_checksum_compatibility();
    archive_change_tests();
    probe_guard_tests();
    channel_guard_tests();
    fallback_test();
    installation_tests();
    assert(checksum(reinterpret_cast<const uint8_t*>("123456789"),9)==0xcbf43926u);
    for(int t=-720;t<=840;t+=15) {
        Zone z{t},back{};
        assert(Zone::unpack(z.pack(),back) && back.minutes==t);
        for(int b=0;b<32;b++) assert(!Zone::unpack(z.pack()^(1u<<b),back));
        for(unsigned j=0;j<1440;j++) {
            assert(z.local(j)<1440 && z.universal(z.local(j))==j);
            assert(z.universal(j)<1440 && z.local(z.universal(j))==j);
        }
    }
    assert(Zone{480}.universal(1)==961 && Zone{-210}.local(0)==1230 && !Zone{-735}.valid());
    puts("PASS: all 105 fixed offsets, daily UTC minute round-trip and bit-flip rejection");
    display_preference_tests();
    Lighting lamp{80,1},restored{};
    assert(Lighting::unpack(lamp.pack(),restored) && restored.delay_min==1 && restored.brightness==80);
    for(int i=0;i<32;i++) assert(!Lighting::unpack(lamp.pack()^(1u<<i),restored));
    Lighting low{0,1},delay{80,255};
    assert(!low.valid() && !delay.valid());
    IdleDim dim;
    dim.restart(UINT32_MAX-30000);
    assert(dim.update(29998,lamp)==80 && dim.update(29999,lamp)==10);
    assert(dim.touch(30010,true) && dim.touch(30030,true) && dim.touch(30100,false));
    assert(dim.update(30101,lamp)==80 && !dim.touch(30102,true));
    assert(dim.update(106000,lamp)==80 && !dim.touch(106000,false));
    assert(dim.update(166000,lamp)==10);
    puts("PASS: dim timer rollover, touch held, wake consumes complete gesture, light storage bit flips");
    Contacts contacts;
    for(int i=0;i<8;i++) {
        assert(!contacts.observe(i*10,false,true));
        assert(contacts.state[0]==(i==7?0:-1));
    }
    assert(!contacts.observe(320,false,true));
    assert(contacts.observe(571,false,true) && contacts.max_gap==251);
    assert(contacts.state[0]<0 && contacts.state[1]<0);
    for(int i=1;i<=7;i++) contacts.observe(571+10*i,false,true);
    assert(contacts.state[0]==0 && contacts.state[1]==1);
    static App hold;
    hold.start(banks,false,false,0);
    const Pause reasons[]={Pause::manual,Pause::active,Pause::gap,Pause::pins,Pause::command};
    for(auto reason:reasons) {
        auto raw=Hold::word(reason);
        assert(Hold::decode(raw)==reason);
        for(int i=0;i<32;i++) assert(Hold::decode(raw^(1u<<i))==Pause::unreadable);
    }
    hold.set_hold(Pause::manual);
    assert(hold.screen().decision.stopped);
    hold.set_hold(Pause::active);
    hold.confirm_hold(hold.screen().hold.requested,false);
    assert(hold.screen().decision.stopped && hold.screen().hold.write==PauseWrite::failed);
    hold.set_hold(Pause::manual);hold.confirm_hold(hold.screen().hold.requested,true);
    hold.restore_hold(Hold::decode(Hold::word(hold.screen().hold.reason)));
    hold.set_hold(Pause::active);
    assert(hold.screen().decision.stopped);
    hold.confirm_hold(hold.screen().hold.requested,false);assert(hold.screen().decision.stopped);
    hold.set_hold(Pause::active);hold.confirm_hold(hold.screen().hold.requested,true);
    assert(!hold.screen().decision.stopped);
    hold.set_hold(Pause::gap);hold.confirm_hold(hold.screen().hold.requested,true);
    assert(hold.screen().decision.stopped && hold.screen().hold.reason==Pause::gap);
    puts("PASS: restart hold encoding, no resume on failed readback, contact requalification on gap");
    hold.set_hold(Pause::active);
    hold.set_hold(Pause::gap);
    hold.confirm_hold(Pause::active,true);
    assert(hold.screen().decision.stopped && hold.screen().hold.reason==Pause::gap);
    assert(hold.screen().hold.write==PauseWrite::pending);
    hold.confirm_hold(Pause::gap,false);
    assert(hold.screen().decision.stopped && hold.screen().hold.write==PauseWrite::failed);
    hold.set_hold(Pause::gap);hold.confirm_hold(Pause::gap,true);
    puts("PASS: stale resume readback cannot release a newer supervision stop");
    {
        auto *trace=fopen("pins.txt","w");assert(trace);
        for(const auto &p:board::inactive) fprintf(trace,"%d %d\n",p.pin,p.level);
        for(int bits=0;bits<128;bits++) {
            int i=0;
            uint8_t mask=board::deviations([&](int){return (bits>>i++)&1;});
            fprintf(trace,"%d\n",int(mask));
        }
        assert(!fclose(trace));
    }
    for(int flip=-1;flip<7;flip++) {
        int read=0;
        auto mask=board::deviations([&](int pin){
            int pins[]={36,31,30,29,28,4,3};
            assert(pin==pins[read]);
            int n=read++;return int(n<5)^(n==flip);
        });
        assert(read==7 && mask==(flip<0?0:1<<flip));
    }
    hold.set_hold(Pause::active);
    hold.observe_outputs(1,16500);
    auto &pins=hold.screen().pin_sample;
    assert(pins.current(16499)==-1 && pins.current(16750)==1 && pins.current(16751)==-1);
    hold.confirm_hold(Pause::active,true);
    assert(hold.screen().hold.write==PauseWrite::pending && hold.screen().hold.requested==Pause::pins);
    hold.confirm_hold(Pause::pins,true);
    hold.observe_outputs(0,16800);
    assert(pins.current(16801)==0 && hold.screen().pin_fault==1 && hold.screen().decision.stopped);
    hold.latch_outputs(64);
    assert(pins.current(16810)==64 && pins.current(17051)==-1);
    assert(hold.screen().hold.write==PauseWrite::pending && Hold::pins_in(hold.hold_target())==65);
    hold.confirm_marker(Hold::word(Pause::pins,1),true);
    assert(hold.screen().hold.write==PauseWrite::pending);
    hold.confirm_marker(hold.hold_target(),true);
    hold.observe_outputs(64,16999);
    assert(pins.current(17000)==64 && hold.screen().pin_fault==65);
    puts("PASS: live pin readback differs from the latched mask and expires at the observation deadline");
    hold.halt(false);
    hold.decide(17000,-1);
    assert(hold.screen().decision.stopped && hold.screen().pin_fault==65);
    hold.set_hold(Pause::active);
    assert(hold.screen().hold.write==PauseWrite::idle);
    puts("PASS: B22 idle polarity and pin mismatch survives pending resume");
    for(int value=1;value<=127;value++) {
        auto word=Hold::word(Pause::pins,value);
        assert(Hold::decode(word)==Pause::pins && Hold::pins_in(word)==value);
        for(int i=0;i<32;i++) assert(Hold::decode(word^(1u<<i))==Pause::unreadable);
    }
    auto word=hold.hold_target();
    hold.start(banks,false,false,0);
    hold.restore_hold(Hold::decode(word),Hold::pins_in(word));
    assert(hold.screen().hold.previous_pins==65 && !hold.screen().pin_fault && hold.screen().decision.stopped);
    hold.set_hold(Pause::active,0);
    assert(hold.screen().hold.write==PauseWrite::idle);
    hold.observe_outputs(0,1);
    hold.set_hold(Pause::active,252);
    assert(hold.screen().hold.write==PauseWrite::idle);
    hold.observe_outputs(0,253);hold.set_hold(Pause::active,254);
    // A stop arriving after the resume was queued must retain the old mask.
    hold.set_hold(Pause::manual,254);
    hold.confirm_marker(Hold::word(Pause::active),true);
    assert(hold.screen().decision.stopped && hold.hold_target()==word);
    hold.confirm_marker(word,true);
    assert(hold.screen().hold.reason==Pause::pins && hold.screen().hold.previous_pins==65);
    hold.set_hold(Pause::active,254);
    puts("PASS: late manual stop cancels resume without downgrading the saved pin mask");
    hold.confirm_marker(Hold::word(Pause::active),false);
    assert(hold.screen().hold.previous_pins==65 && hold.screen().decision.stopped);
    hold.set_hold(Pause::active,255);hold.latch_outputs(2);
    hold.confirm_marker(Hold::word(Pause::active),true);
    assert(Hold::pins_in(hold.hold_target())==67 && hold.screen().decision.stopped);
    word=hold.hold_target();hold.confirm_marker(word,true);
    hold.start(banks,false,false,0);hold.restore_hold(Hold::decode(word),Hold::pins_in(word));
    hold.observe_outputs(0,5);hold.set_hold(Pause::active,6);hold.supervision_gap();
    hold.confirm_marker(Hold::word(Pause::active),true);
    assert(hold.screen().decision.stopped && hold.hold_target()==word && hold.screen().hold.write==PauseWrite::pending);
    hold.confirm_marker(word,true);
    hold.observe_outputs(0,500);hold.set_hold(Pause::active,501);hold.confirm_marker(hold.hold_target(),true);
    assert(!hold.screen().hold.previous_pins && !hold.screen().decision.stopped);
    hold.start(banks,false,false,0);
    hold.restore_hold(Pause::pins,67);
    hold.observe_outputs(0,5);
    HoldIntent earlier(hold.screen(),Pause::active);
    assert(hold.request_hold(earlier,6));
    hold.supervision_gap();
    hold.confirm_marker(Hold::word(Pause::active),true);
    hold.confirm_marker(word,false);
    assert(hold.screen().hold.write==PauseWrite::failed && hold.screen().decision.stopped);
    assert(!hold.request_hold(earlier,7));
    assert(!hold.request_hold({hold.screen(),Pause::active},7));
    assert(hold.request_hold({hold.screen(),Pause::pins},8));
    assert(hold.hold_target()==word);
    hold.confirm_marker(word,true);
    assert(hold.screen().decision.stopped && hold.screen().hold.previous_pins==67);
    assert(hold.request_hold({hold.screen(),Pause::active},9));
    hold.confirm_marker(hold.hold_target(),false);
    assert(hold.screen().decision.stopped);
    // An explicit stop during a failed resume must never retry the resume.
    assert(hold.request_hold({hold.screen(),Pause::manual},10));
    assert(hold.hold_target()==word);
    hold.confirm_marker(word,true);
    assert(hold.screen().decision.stopped);
    HoldIntent stale_edit(hold.screen(),Pause::active);
    ++stale_edit.revision;
    assert(!hold.request_hold(stale_edit,11));
    journal_holds();
    hold.start(banks,false,false,0);
    hold.restore_hold(Pause::unreadable);
    hold.unconfirmed_stop();
    assert(hold.screen().decision.stopped && hold.screen().hold.write==PauseWrite::failed);
    assert(!hold.request_hold({hold.screen(),Pause::active},1));
    assert(hold.request_hold({hold.screen(),Pause::manual},1));
    hold.confirm_marker(hold.hold_target(),true);
    assert(hold.screen().hold.reason==Pause::manual && hold.screen().decision.stopped);
    assert(hold.request_hold({hold.screen(),Pause::active},2));
    hold.unconfirmed_stop();
    assert(hold.screen().hold.write==PauseWrite::failed && hold.screen().hold.requested==Pause::manual);
    assert(!hold.request_hold({hold.screen(),Pause::active},3));
    hold.latch_outputs(2);
    hold.unconfirmed_stop();
    assert(hold.screen().hold.write==PauseWrite::pending && hold.hold_target()==Hold::word(Pause::pins,2));
    for(int m=1;m<=127;++m) {
        App rebooted{};
        hold.start(banks,false,false,0);
        hold.restore_hold(Pause::pins,uint8_t(m));
        hold.observe_outputs(0,5);
        assert(hold.request_hold({hold.screen(),Pause::active},6));
        const auto active=hold.hold_target(),prior=Hold::word(Pause::pins,m);
        DiskHold disk{prior,prior};
        auto write=[&](J::Key key,uint32_t value){return disk.put(key,value);};
        auto check=[&](bool fresh){
            if(fresh) hold.supervision_gap();
            return hold.hold_target()==active;
        };
        const bool ok=J::save(active,prior,write,check);
        assert(!ok && disk.read()==prior);
        hold.confirm_marker(active,ok);
        assert(hold.screen().decision.stopped);
        disk.fault=disk.calls+1;
        auto stop=hold.hold_target();
        assert(stop==prior);
        bool repaired=J::save(stop,prior,write,check);
        assert(!repaired);
        hold.confirm_marker(stop,repaired);
        rebooted.start(banks,false,false,0);
        rebooted.restore_hold(Hold::decode(disk.read()),Hold::pins_in(disk.read()));
        assert(rebooted.screen().decision.stopped && rebooted.screen().hold.previous_pins==m);
    }
    puts("PASS: 127/127 restarted stopped after gap and failed stop repair");
    puts("PASS: stale intent, interrupted pin restore, failed stop and explicit retry retain original mask");
    puts("PASS: 127 masks, every single-bit mutation, pending expansion, stale sample, retry and verified reboot recovery");
    network_tests();
    WifiRequest network{Operation::join,"Test-only","12345678"},out{};
    WifiImage image{};
    assert(wifi_pack(network,image) && wifi_unpack(image,out) && !strcmp(out.ssid,network.ssid));
    for(auto &b:image.bytes) {
        b^=1;assert(!wifi_unpack(image,out) && !out.ssid[0] && !out.pass[0]);b^=1;
    }
    network.pass[7]=0;assert(!wifi_pack(network,image));
    memset(network.pass,'W',sizeof(network.pass)-1);memset(network.ssid,'Q',sizeof(network.ssid)-1);
    assert(wifi_pack(network,image) && wifi_unpack(image,out));
    network.pass[63]='0';assert(!wifi_pack(network,image));
    puts("PASS: remembered network, maximum lengths, invalid password, damaged profile rejected");
    Identity name{"1号循环水控制机","机房 2 / 3F","HC-07"},back{};
    unsigned chinese=0;
    for(unsigned cp=0;cp<=0x10000;cp++) chinese+=keyboard_glyph(cp);
    assert(chinese==6763 && !keyboard_glyph(0xffffffffu));
    assert(!valid_identity({"\xE9\xBF\xBF","",""}) && valid_identity({"备用加药泵","",""}));
    assert(same_label("b 2","B2") && !same_label("一号泵","二号泵") && !terminal_label("K1泵"));
    puts("PASS: LCD dictionary coverage, reserved terminals and spacing/case collisions");
    assert(valid_identity(name) && read_identity(identity_record(name),back) && !memcmp(&name,&back,sizeof(back)));
    auto id_image=identity_record(name);id_image.bytes[24]^=1;
    assert(!read_identity(id_image,back));
    assert(!valid_identity({" ","",""}));
    assert(!valid_identity({"abc","\"",""}));
    assert(!valid_identity({"12345678901234567","",""}));
    assert(!valid_identity({"abc","","中"}));
    assert(!valid_identity({"abc","\xe4\xb8",""}));
    TimeSource srv{TimeMode::local,"192.168.0.10"},decoded{};
    assert(srv.valid() && TimeSource{}.valid());
    auto encoded=SourceImage::pack(srv);
    assert(encoded.unpack(decoded) && decoded==srv);
    for(size_t i=0;i<sizeof(encoded);i++) {
        auto bad=encoded;reinterpret_cast<unsigned char*>(&bad)[i]^=8;
        assert(!bad.unpack(decoded));
    }
    const char *wrong[]={"","192.168.1","192.168..1","192.168.00.1","127.0.0.1","1.1.1.256",
                         "224.0.0.1","0.0.0.0","1.1.1.1.","1.1.1.1:123","abcd"};
    for(auto ip:wrong) {strcpy(srv.ip,ip);assert(!srv.valid());}
    memset(srv.ip,'1',sizeof(srv.ip));assert(!srv.valid());
    TimeLink link{decoded,TimeSave::ok,12,false};
    assert(link.current(12,true) && !link.current(11,true) && !link.current(12,false));
    link.save=TimeSave::damaged;assert(!link.current(12,true));
    Clock switching{};Network joined{};
    assert(switching.adjust(0,1766361600000LL,false));
    switching.remove_source();
    assert(switching.update(joined,1000)<0 && !joined.synced);
    assert(switching.adjust(2000,1766361660000LL,true));
    switching.remove_source();
    assert(switching.update(joined,3000)==1766361661000LL && joined.manual);
    assert(switching.schedule_minute(joined.utc_ms)==-1);
    puts("PASS: time source CRC, address, stale callback, pause and manual clock preservation");
    Clock clock{};Network net{};
    assert(clock.update(net,0)==-1 && !net.synced);
    assert(!clock.adjust(0,123,true));
    assert(clock.adjust(100,1766361600000LL,true));
    assert(clock.schedule_minute(clock.date(100))==-1);
    assert(clock.schedule_minute(clock.date(101))==1766361600000LL/60000);
    assert(clock.date(99)==-1 && clock.update(net,100)==1766361600000LL && net.manual);
    assert(clock.update(net,100+day_ms)==-1 && net.expired && net.utc_ms==1766361600000LL+day_ms);
    assert(clock.basis(99)==TimeBasis::unsynced && clock.basis(99+day_ms)==TimeBasis::manual);
    assert(clock.basis(100+day_ms)==TimeBasis::estimated);
    assert(clock.decision_date(99)==0 && clock.decision_date(100)==1766361600000LL);
    assert(clock.decision_date(99+day_ms)==1766361600000LL+day_ms-1);
    assert(clock.decision_date(100+day_ms)==0);
    assert(clock.adjust(100+day_ms,1766361600000LL+day_ms,false));
    assert(clock.basis(101+day_ms)==TimeBasis::network);
    assert(clock.update(net,101+day_ms)>0 && !net.expired && !net.manual);
    Saved saved{};
    assert(!recover(banks,saved));
    auto cfg=defaults();
    cfg.sensors[0]={Protocol::ec,1,31,0,3,10};
    assert(save_checked(saved,cfg,write_slot,read_slot,nullptr));
    assert(saved.bank==0 && saved.generation==1);
    auto old=saved;
    cfg.sensors[0].address=2;
    fail_read=true;
    assert(!save_checked(saved,cfg,write_slot,read_slot,nullptr));
    assert(saved.generation==old.generation && saved.bank==old.bank);
    fail_read=false;
    assert(recover(banks,saved) && saved.bank==0 && saved.cfg.sensors[0].address==1);
    fail_commit=true;
    assert(!save_checked(saved,cfg,write_slot,read_slot,nullptr));
    assert(recover(banks,saved) && saved.bank==0 && saved.cfg.sensors[0].address==1);
    fail_commit=false;
    assert(save_checked(saved,cfg,write_slot,read_slot,nullptr));
    for(size_t n=0;n<config_size;n++) {
        banks[1].bytes[n]^=1;
        assert(recover(banks,saved) && saved.bank==0);
        banks[1].bytes[n]^=1;
    }
    assert(recover(banks,saved) && saved.bank==1 && saved.cfg.sensors[0].address==2);
    banks[0]=pack(cfg,UINT32_MAX);
    banks[1]=pack(cfg,0);
    assert(recover(banks,saved) && saved.bank==1);
    static App app;
    app.start(banks,true,false,10);
    app.identify(name,IdentityState::ok);
    assert(!app.screen().config_fault);
    Sample s{};
    s.ms=10; s.status=Status::valid;
    Telegram packet{};packet.tx[0]=2;packet.rx[0]=2;packet.finish(5,440);
    assert(app.accept(0,s,nullptr,nullptr,&packet));
    assert(!app.accept(0,s,nullptr,nullptr,&packet) && app.screen().quality[0].used==1);
    packet.rx[0]=0;
    assert(app.screen().wire[0].rx[0]==2 && app.screen().wire[0].duration==440);
    packet.finish(65,5);assert(packet.transport_error && !packet.size);
    cfg.sensors[0].address=3;
    assert(app.queue(cfg));
    assert(!app.queue(cfg));
    static int partials;
    app.persist(write_slot,read_slot,nullptr,20,[](const Snapshot &p,void*) {
        assert(p.sensor.address==2 && p.window.good==1 && p.end_ms==20);
        ++partials;
    });
    assert(partials==1);
    assert(!strcmp(name.title,app.screen().identity.title) && app.screen().identity_state==IdentityState::ok);
    assert(app.screen().samples[0].status==Status::waiting && app.screen().traces[0][0].used==0);
    assert(app.screen().config.sensors[0].address==3);
    assert(!app.screen().wire[0].size && !app.screen().wire[0].tx[0]);
    assert(!app.screen().quality[0].used);
    {
        static App app;
        app.start(banks,false,true,20);
        Sample s{};s.status=Status::valid;
        const auto delta=1000LL*cfg.sensors[0].period_s;
        s.ms=20+delta-1;
        assert(app.accept(0,s,nullptr,nullptr) && !app.screen().quality[0].skipped);
        s.ms=20+2*delta;
        assert(app.accept(0,s,nullptr,nullptr) && app.screen().quality[0].skipped==1);
        assert(!app.accept(0,s,nullptr,nullptr) && app.screen().quality[0].skipped==1);
        s.status=Status::timeout;s.ms=20+6*delta;
        assert(app.accept(0,s,nullptr,nullptr) && app.screen().quality[0].skipped==4);
        assert(app.screen().quality[0].summary().counts[0]==1 && app.screen().samples[0].skipped==3);
        auto same=cfg;same.sensors[0].address=4;
        assert(app.queue(same));
        Record local[3]{};
        app.persist([](int i,const Record &r,void *ctx){static_cast<Record*>(ctx)[i==staging_slot?2:i]=r;return true;},
                    [](int i,Record &r,void *ctx){r=static_cast<Record*>(ctx)[i==staging_slot?2:i];return true;},local,s.ms+5);
        assert(!app.screen().quality[0].skipped);
        puts("PASS: missed poll slots are distinct from failed responses and reset on meter edits");
    }
    {
        Quality q{};
        Telegram wire{};
        Sample entry{};
        entry.status=Status::timeout;wire.duration=524;q.add(entry,&wire);
        entry.status=Status::bad_crc;wire.duration=0;q.add(entry,&wire);
        for(int i=0;i<30;i++) {
            entry.ms=i+2;entry.status=Status::valid;q.add(entry,nullptr);
        }
        auto frozen=q;
        auto r=q.summary();
        assert(r.good==30 && !r.streak && r.counts[0]==1 && r.counts[1]==1 && r.peak==524);
        entry.status=Status::wrong_slave;q.add(entry,nullptr);
        assert(q.summary().peak==0 && q.summary().timed && q.at(0)==Status::bad_crc);
        entry.status=Status::exception;entry.exception=2;q.add(entry,nullptr);
        assert(!q.summary().timed && q.summary().streak==2 && q.exception==2);
        assert(q.summary().counts[2]==1 && q.summary().counts[3]==1 && frozen.summary().peak==524);
        for(int i=0;i<63;i++) {
            entry.status=i%2?Status::orp:Status::io;q.add(entry,nullptr);
        }
        assert(q.summary().counts[4]==16 && q.summary().counts[5]==16 && !q.summary().good);
        assert(q.summary().streak==32 && q.used==32);
        puts("PASS: poll quality wrap, late recovery, duplicate and reset, absent versus zero latency");
    }
    puts("PASS: snapshot owns RX, bounds and clears on meter reassignment");
    // Simulate a blocked flash write while level monitoring keeps its own scheduling clock.
    cfg.bindings[0]={Load::pump,Contact::no,Guard::d1_open};
    cfg.commands[0]={1,100,2};
    auto &r=cfg.rules[0];
    r.trigger=Trigger::all;r.count=1;r.enabled=1;r.mask=1;r.cooldown_s=40;
    r.when[0]={3,Protocol::ec,0,0,8,7};
    assert(app.queue(cfg));app.persist(write_slot,read_slot,nullptr,21);
    {
        auto check=[&](Config next) {
            assert(validate(next)==Error::ok && source_locks(cfg,next)==1);
            assert(!app.queue(next) && !app.pending() && app.screen().save==SaveState::locked);
            assert(same_config(cfg,app.screen().config));
        };
        Config next=cfg;
        next.baud=19200;check(next);
        next.rules[0].enabled=0;check(next);
        auto paused=cfg;paused.rules[0].enabled=0;
        assert(!protected_edit(paused,next));
        next.rules[0].enabled=1;
        assert(protected_edit(paused,next));
        assert(!protected_edit(paused,cfg));
        next=cfg;next.rules[0].when[0].address=next.sensors[0].address=4;check(next);
        next=cfg;next.sensors[1]={Protocol::ec,4,1,0,3,10};
        assert(!protected_edit(cfg,next));
        auto two=next;
        next.rules[0].when[0].address=4;check(next);
        assert(!protected_edit(two,next));
        next=cfg;next.sensors[0].persist_s+=1;assert(!protected_edit(cfg,next));
        // Acquisition period determines both evidence span and accepted age.
        Discovery idle{};
        for(unsigned period=2;period<=4;period+=2) {
            next=cfg;next.sensors[0].period_s=period;
            assert(validate(next)==Error::ok);
            assert(!app.submit_config(idle,next) && !app.pending() && app.screen().save==SaveState::locked);
            check(next);
            assert(protected_edit(paused,next));
            next.rules[0].enabled=0;check(next);
            assert(!protected_edit(paused,next));
        }
        next=two;next.sensors[1].period_s++;
        assert(!protected_edit(two,next));
        auto mixed=two;
        mixed.rules[4]=mixed.rules[0];mixed.rules[4].when[0].address=4;
        mixed.rules[2]=mixed.rules[0];mixed.rules[2].count=2;mixed.rules[2].when[1]=mixed.rules[4].when[0];
        const Trigger choices[]={Trigger::all,Trigger::any};
        for(auto trigger : choices) for(unsigned code=0;code<=12;code++) {
            mixed.rules[2].trigger=trigger;mixed.rules[2].reduction.code=code;
            next=mixed;next.sensors[1].period_s++;
            assert(validate(next)==Error::ok && source_locks(mixed,next)==20);
            next.sensors[0].period_s++;
            assert(source_locks(mixed,next)==21);
        }
        puts("PASS: period lock on acquisition only, both directions, mixed ALL/ANY, all reductions");
        auto clock=cfg;
        clock.rules[0]={};clock.rules[0].trigger=Trigger::daily;
        clock.rules[0].mask=clock.rules[0].enabled=1;
        next=clock;next.baud=19200;assert(!protected_edit(clock,next));
        for(auto &rule:two.rules) rule=cfg.rules[0];
        next=two;next.baud=19200;assert(source_locks(two,next)==63);
        puts("PASS: active source and bus changes require prior disarm, unrelated edits and schedules preserved");
        auto cycle=clock;
        cycle.bindings[0]={Load::pump,Contact::no,Guard::none};
        cycle.rules[0].trigger=Trigger::interval;
        cycle.rules[0].interval_s=7;
        assert(validate(cycle)==Error::ok);
        static App sim;
        Record seed[2]={pack(cycle,1),{}},local[3]={seed[0],{},seed[0]};
        sim.start(seed,false,true,0,{&seed[0],false,1});
        for(int t=0;t<=7000;t+=100) sim.decide(t,-1);
        assert(sim.screen().decision.duty[0]==100);
        cycle.baud=19200;
        assert(sim.queue(cycle));
        sim.persist([](int i,const Record &v,void *ctx){static_cast<Record*>(ctx)[i]=v;return true;},
                    [](int i,Record &v,void *ctx){v=static_cast<Record*>(ctx)[i];return true;},local,7100);
        assert(sim.screen().save==SaveState::ok && !sim.screen().decision.duty[0]);
        sim.decide(7100,-1);
        assert(sim.screen().decision.interval_left[0]==7 && !sim.screen().decision.duty[0]);
        seed[0]=local[0];seed[1]=local[1];
        sim.start(seed,false,true,0,{&local[2],false,3});
        sim.decide(0,-1);
        assert(!sim.screen().config_fault && sim.screen().config.baud==19200 && sim.screen().config.rules[0].enabled);
        assert(!sim.screen().decision.duty[0] && sim.screen().decision.interval_left[0]==7);
        puts("PASS: changing bus interrupts current duty, restarts interval and preserves timer after reboot");
    }
    app.level(0,1);app.level(0,-1);app.level(0,1);
    assert(!app.screen().changes[0]);
    app.level(1,0);app.level(1,-1);app.level(1,1);
    assert(app.screen().changes[1]==1 && !app.screen().changes[0]);
    app.level(0,0);
    assert(app.screen().changes[0]==1 && check_guard(cfg.bindings[0],app.screen().levels)==Interlock::pass);
    app.level(0,-1);
    assert(check_guard(cfg.bindings[0],app.screen().levels)==Interlock::unknown);
    app.level(0,0);assert(app.screen().changes[0]==1);
    puts("PASS: dry-contact transition counts, unsteady inputs inhibit without false edge");
    s.ms=22;s.values[0]=6;assert(app.accept(0,s,nullptr,nullptr));app.decide(22,-1);
    s.ms=3022;s.values[0]=8;assert(app.accept(0,s,nullptr,nullptr));app.decide(3022,-1);
    assert(app.screen().decision.duty[0]==100);
    assert(!app.shadow(3022).relay_n[0] && app.shadow(3273).empty());
    {
        static int writes=0;
        auto before=app.screen().updates;
        auto resave=app.screen().config;
        assert(app.queue(resave));
        app.persist([](int i,const Record &v,void *p) {++writes;return write_slot(i,v,p);},
                    read_slot,nullptr,3023);
        assert(app.screen().decision.duty[0]==100 && !app.shadow(3023).relay_n[0]);
        assert(!writes && app.screen().save==SaveState::ok && app.screen().updates==before);
        assert(!app.pending());
        puts("PASS: unchanged submit during an active plan keeps the deadline and avoids NVS");
        strcpy(resave.rules[0].name,"夜间加药");
        assert(app.queue(resave) && app.pending());
        auto prior_stamp=app.stamp();
        app.persist(write_slot,read_slot,nullptr,3024);
        auto persisted=app.stamp();
        assert(persisted.generation==prior_stamp.generation+1 && persisted.slot>=1 && persisted.slot<=2);
        const auto &written=slot_image(persisted.slot-1);
        assert(persisted.crc==checksum(written.bytes,written.size()-4));
        assert(app.screen().decision.duty[0]==100 && !app.shadow(3024).relay_n[0]);
        assert(same_config(app.screen().config,resave) && same_config(app.poller().config(),resave));
        assert(app.screen().samples[0].ms==3022 && app.screen().save==SaveState::ok);
        assert(app.queue(cfg) && app.pending());
        app.persist(write_slot,read_slot,nullptr,3025);
        assert(app.screen().decision.duty[0]==100 && !app.shadow(3025).relay_n[0]);
        assert(same_config(app.screen().config,cfg));
        puts("PASS: adding and removing plan names does not interrupt active decisions or reset samples");
        auto archive=cfg;
        ++archive.sensors[0].persist_s;
        auto before_slot=app.poller().slot(0);
        assert(app.queue(archive) && app.pending());
        static Snapshot closed{};
        static int calls=0;
        app.persist(write_slot,read_slot,nullptr,3026,[](const Snapshot &x,void*){closed=x;++calls;});
        const auto &after=app.poller().slot(0);
        fprintf(stderr,"archive edit calls %d good %u duty %u due %lld -> %lld latest %lld -> %lld\n",
                calls,unsigned(closed.window.good),unsigned(app.screen().decision.duty[0]),
                (long long)before_slot.due_ms,(long long)after.due_ms,
                (long long)before_slot.latest.ms,(long long)after.latest.ms);
        assert(calls==1 && closed.index==0 && closed.sensor.persist_s==cfg.sensors[0].persist_s);
        assert(closed.window.good==2 && closed.end_ms==3026 && after.window.start_ms==3026);
        assert(!after.window.good && same_config(app.poller().config(),archive));
        assert(app.screen().decision.duty[0]==100 && !app.shadow(3026).relay_n[0]);
        assert(after.due_ms==before_slot.due_ms && after.latest.ms==3022);
        assert(app.screen().samples[0].ms==3022 && !app.accept(0,s,nullptr,nullptr));
        cfg=archive;
    }
    cfg.sensors[1]={Protocol::ph,9,7,0,5,15};
    assert(app.queue(cfg));
    auto slow=[](int index,const Record &value,void *ctx) {
        auto &a=*static_cast<App*>(ctx);
        if(index==staging_slot) {
            assert(a.pending() && !a.queue(a.screen().config));
            a.level(0,1);a.decide(3032,-1);
            assert(a.shadow(3032).empty() && !a.screen().decision.duty[0] && a.screen().log.at(0).result==Decision::interlock);
            assert(a.screen().log.at(0).blockers==1 && a.screen().log.at(0).load==Load::pump);
            assert(a.screen().config.sensors[1].protocol==Protocol::none);
        }
        return write_slot(index,value,nullptr);
    };
    assert(app.commit(slow,read_slot,&app));
    app.apply(true,3500,nullptr,nullptr);
    assert(app.screen().config.sensors[1].address==9);
    app.level(0,0);app.decide(3501,-1);
    assert(app.screen().decision.state[0]==Decision::cooldown);
    puts("PASS: independent interlock evaluation during NVS writes, atomic cutover, cooldown");
    cfg.sensors[1].address=8;
    assert(app.queue(cfg));
    fail_read=true;
    app.persist(write_slot,read_slot,nullptr,3600);
    fail_read=false;
    assert(!app.screen().config_fault && app.queue(cfg));
    auto failed_final=[](int i,Record &v,void *ctx) {
        return i==staging_slot && read_slot(i,v,ctx);
    };
    app.persist(write_slot,failed_final,nullptr,3700);
    app.halt(false);
    assert(app.screen().config_fault && app.screen().decision.stopped && !app.queue(cfg));
    assert(app.screen().config.sensors[1].address==9);
    {
        const auto &p=app.poller();
        Sample late{};
        late.ms=8501;late.status=Status::valid;late.mode_observed=true;late.values[0]=9;
        static int old_rows=0;
        auto observe=[](const Snapshot &r,void*) {
            if(r.sensor.address==9 && r.window.good) old_rows++;
        };
        Saved current{};
        assert(recover(banks,current));
        bool accepted=app.accept(1,late,observe,nullptr);
        app.advance(19000,observe,nullptr);
        fprintf(stderr,"uncertain live address=%d bank=%d scheduled=%d accepted=%d rows=%d\n",
                int(app.screen().config.sensors[1].address),int(current.cfg.sensors[1].address),
                int(p.config().sensors[1].address),int(accepted),old_rows);
        assert(!accepted && !old_rows && p.config().sensors[1].protocol==Protocol::none);
    }
    app.start(banks,true,false,0);
    assert(!app.screen().config_fault && app.screen().config.sensors[1].address==8);
    puts("PASS: staging retry, failed final read locks re-save and resume, reboot reconciles");
    // Exercise both starts on the same object, including a valid bank whose
    // activation must be inhibited. An earlier reply cannot survive either.
    for(int pass=0;pass<3;pass++) {
        Sample good{};good.ms=30000;good.status=Status::valid;
        good.mode_observed=true;good.values[0]=7.25f;
        assert(app.accept(1,good,nullptr,nullptr));
        assert(app.poller().slot(1).latest.ms==good.ms);
        BootEvidence fault{};
        fault.io_fault=true;
        app.start(banks,true,false,100,fault);
        assert(app.screen().config_fault && app.screen().decision.stopped);
        assert(app.screen().samples[1].status==Status::suspended);
        assert(same_config(app.poller().config(),defaults()));
        for(auto &plan:app.screen().config.rules) assert(!plan.enabled);
        assert(!app.accept(1,good,nullptr,nullptr));
        app.start(banks,true,false,200);
        assert(!app.screen().config_fault);
        assert(same_config(app.poller().config(),app.screen().config));
        assert(app.poller().config().sensors[1].address==8);
        const auto &slot=app.poller().slot(1);
        assert(slot.due_ms==200 && !slot.latest.ms && !slot.window.good);
    }
    puts("PASS: repeated boot inhibits polling on unreadable state and discards old readings");
    memset(banks,0,sizeof(banks));
    static App corrupt;
    corrupt.start(banks,true,false,0);
    assert(corrupt.screen().config_fault && !corrupt.queue(cfg));
    app.start(banks,true,false,0);
    assert(app.screen().config_fault && app.screen().config.sensors[0].protocol==Protocol::none);
    puts("PASS: NVS image corruption, generation rollover, readback, stale trace prevention");
}
