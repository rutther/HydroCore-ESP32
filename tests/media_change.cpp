// Directory and SD capacity failures, using the actual single-writer path.
// Each run requires a new isolated working directory.
#include "trend.hpp"
#include "download.hpp"
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
using namespace hc;
static constexpr int64_t past=1766400000000LL,today=past+86400000;
static unsigned errors;
static void check(bool ok,const char *task) {
    printf("%s %s\n",ok?"PASS":"FAIL",task);errors+=!ok;
}
static void folder(const char *name) {
#ifdef _WIN32
    assert(!_mkdir(name));
#else
    assert(!mkdir(name,0755));
#endif
}
static Snapshot sample() {
    Snapshot row{};
    row.sensor={Protocol::ph,9,1,0,3,10};
    row.end_ms=10000;
    Sample value{};value.status=Status::valid;value.values[0]=7;
    row.window.add(value,1);
    return row;
}
static void fill(const char *path,unsigned n,int64_t stamp) {
    auto row=encode_entry({2,stamp,sample(),TimeBasis::manual});
    assert(row.bytes[0]);
    auto file=fopen(path,"wb");assert(file);
    for(unsigned i=0;i<n;++i) assert(fwrite(&row,sizeof row,1,file)==1);
    assert(!fclose(file));
}
static long length(const char *path) {
    struct stat s{};return stat(path,&s)?-1:long(s.st_size);
}
static void outage(Journal &log,bool full=false) {
    Recorder recorder;
    log.capacity(recorder,1,full,full?journal_floor-1:0);
    assert(!recorder.permitted() && recorder.inspect(60001));
    log.capacity(recorder,60001,true,3*journal_floor);
    assert(recorder.permitted());
}
static void lost_cursor() {
    folder("m");folder("m/HC7LOG");
    const char *old="m/HC7LOG/00000003.HC7",*newer="m/HC7LOG/00000009.HC7";
    fill(old,1,past);
    Journal log;
    assert(log.append("m",7,sample(),past));
    assert(!rename(old,"m/kept"));
    fill(newer,1,today);
    outage(log);
    assert(log.append("m",7,sample(),today));
    check(length(old)<0 && length(newer)==256,"capacity failure: rediscover segment 9, never recreate 3");
}
static void readback(bool full,bool sealed) {
    const char *root=sealed?"s":full?"f":"t";
    folder(root);
    Journal log;
    auto n=sealed?segment_size/sizeof(Entry):128;
    char path[80];snprintf(path,sizeof(path),"%s/HC7LOG/00000001.HC7",root);
    for(unsigned i=0;i<128;i++) assert(log.append(root,7,sample(),past));
    if(sealed) fill(path,n,past);
    static Accumulator work;
    static Trend out;
    work.index={};
    Query q{{today,today+3600000},60000,1,1,{{9,Protocol::ph,0}},Statistic::mean};
    assert(read_trend(root,q,out,work) && !out.any);
    assert(read_trend(root,q,out,work) && !out.any);
    assert(work.index.skipped+work.index.skipped_blocks);
    fill(path,n,today);
    outage(log,full);
    assert(log.append(root,11,sample(),today));
    Report r{};
    assert(csv(root,q.range,[](const char*,size_t,void*){return true;},nullptr,r));
    assert(r.records==n+1 && !r.corrupt);
    assert(read_trend(root,q,out,work));
    printf("date CSV %u, trend %u\n",r.records,out.report.records);
    check(out.any && out.report.records==n+1 && out.stats[0].count==n+1,
          sealed?"complete segment cache after outage":full?"tail block after full":"tail block after outage");
}
static void drift(int mode) {
    char dir[]="d0", path[]="d0/HC7LOG/00000001.HC7";
    dir[1]=path[1]=char('0'+mode);
    folder(dir);
    Journal writer;
    assert(writer.append(dir,1,sample(),past) && writer.append(dir,1,sample(),past));
    if(!mode) assert(!remove(path));
    else fill(path,mode==1?1:3,past);
    auto size=length(path);
    auto epoch=Journal::epoch();
    auto result=writer.try_append(dir,2,sample(),today,TimeBasis::manual);
    check(result==AppendResult::not_started && length(path)==size && Journal::epoch()!=epoch,
          "unexpected active size or disappearance: retain queued window, no bytes issued");
}
static int checks,cut;
static CopySpace disturb() {
    if(cut==9 && !checks) {
        auto f=fopen("c/00000009.TMP/00000002.CSV","wb");
        assert(f && fwrite("keep",1,4,f)==4 && !fclose(f));
    }
    if(++checks==cut) {
        Journal log;
        outage(log);
    }
    return CopySpace::ready;
}
static void crossing() {
    folder("c");folder("c/HC7LOG");
    fill("c/HC7LOG/00000001.HC7",3,today);
    Report report{};
    auto interrupted=[](const Stored &,void *) {
        if(++checks==3) {Journal log;outage(log);}
        return true;
    };
    checks=0;
    check(!visit("c",{},interrupted,nullptr,report) && checks==3,"outage on final callback rejects visit");
    for(cut=1;cut<=2;cut++) {
        checks=0;
        auto status=copy_csv("c",{},cut,disturb,1);
        printf("crossing part %d, state=%d residue=%d\n",cut,int(status.state),int(status.residue));
        check(status.state==FileState::read_failed && status.residue && !status.parts &&
              !status.name[0],"interrupted mount: no publish, no cleanup by foreign path");
    }
    assert(copy_csv("c",{},3,nullptr,1).state==FileState::done);
    checks=0;cut=9;
    auto duplicate=copy_csv("c",{},9,disturb,1);
    check(duplicate.state==FileState::failed && duplicate.residue &&
          length("c/00000009.TMP/00000002.CSV")==4,"foreign part unchanged");
    Journal w;
    Recorder r;
    w.capacity(r,0,true,0);
    auto before=Journal::epoch();
    w.capacity(r,60000,true,0);
    check(Journal::epoch()==before,"unchanged full medium allows long reads");
}
static void aliases() {
    folder("names");folder("names/HC7LOG");
    fill("names/HC7LOG/00000001.HC7",1,past);
    fill("names/HC7LOG/0000000a.hC7",1,today);
    Journal j;
    auto result=j.try_append("names",7,sample(),today,TimeBasis::manual);
    Report r{};
    bool ok=csv("names",{},[](const char*,size_t,void*){return true;},nullptr,r);
    printf("case aliases: csv=%u first=%ld last=%ld\n",r.records,
           length("names/HC7LOG/00000001.HC7"),length("names/HC7LOG/0000000a.hC7"));
#if defined(_WIN32) || defined(ESP_PLATFORM)
    check(ok && r.records==3 && archived(result) && length("names/HC7LOG/00000001.HC7")==128 &&
          length("names/HC7LOG/0000000a.hC7")==256,"case alias read and append share segment ID");
#else
    check(!ok && keep_queued(result),"ambiguous spelling on case-sensitive mounts rejected");
#endif
}
static void revoke() {
    Journal j;Recorder budget;
    for(int n=0;n<128;n++) {
        j.capacity(budget,100,true,3*journal_floor);
        for(int k=0;k<n;k++) budget.written(101,true);
        assert(budget.permitted());
        Journal::discontinuity();
        if(budget.permitted() || !budget.inspect(102) || !budget.defer()) {
            check(false,"other task revoked outstanding write allowance");
            return;
        }
    }
    check(true,"external fault revokes 1 through 128 remaining credits");
    auto old=Journal::probe();
    Journal::discontinuity();
    j.capacity(budget,103,true,3*journal_floor,old);
    assert(!budget.permitted() && budget.inspect(103));
    folder("budget");
    assert(keep_queued(j.try_append("budget",8,sample(),today,TimeBasis::manual,nullptr,&budget)));
    assert(length("budget/HC7LOG/00000001.HC7")==-1);
    j.capacity(budget,104,true,3*journal_floor);
    assert(budget.permitted());
    assert(archived(j.try_append("budget",8,sample(),today,TimeBasis::manual,nullptr,&budget)));
    assert(length("budget/HC7LOG/00000001.HC7")==128);
}
static void unchanged_full() {
    folder("steady");folder("steady/HC7LOG");
    auto path="steady/HC7LOG/00000001.HC7";
    fill(path,128,past);
    Journal j;Recorder r;
    j.capacity(r,0,true,0);
    static TimeIndex index{};
    Report report{};
    Span d{today,today+1};
    auto receive=[](const Stored&,void*){return true;};
    assert(visit("steady",d,receive,nullptr,report,nullptr,&index) && !report.records);
    assert(visit("steady",d,receive,nullptr,report,nullptr,&index) && index.skipped_blocks);
    fill(path,128,today);
    auto epoch=Journal::epoch();
    j.capacity(r,60000,true,0);
    assert(epoch==Journal::epoch());
    assert(visit("steady",d,receive,nullptr,report,nullptr,&index) && report.records==128);
    check(true,"full-to-full rechecks discard stale ranges without revoking in-flight downloads");
}
static void exhausted() {
    folder("spent");folder("spent/HC7LOG");
    auto path="spent/HC7LOG/00000001.HC7";
    fill(path,128,past);
    Journal j;Recorder r;
    j.capacity(r,0,true,3*journal_floor);
    for(int i=0;i<128;i++) r.written(i,true);
    assert(!r.permitted() && r.state()==Media::writable);
    Journal::discontinuity();
    static TimeIndex index{};
    Report report{};
    Span d{today,today+1};
    auto receive=[](const Stored&,void*){return true;};
    assert(visit("spent",d,receive,nullptr,report,nullptr,&index) && !report.records);
    fill(path,128,today);
    auto epoch=Journal::epoch();
    j.capacity(r,1000,true,3*journal_floor);
    assert(visit("spent",d,receive,nullptr,report,nullptr,&index));
    printf("zero credits: epoch %u -> %u records=%u\n",epoch,Journal::epoch(),report.records);
    check(r.permitted() && epoch!=Journal::epoch() && report.records==128,"recovery after final credit");
}
static void withdrawn() {
    Journal j;Recorder r;
    j.capacity(r,0,true,3*journal_floor);
    assert(r.permitted());
    Journal::discontinuity();
    auto outcome=j.try_append("spent",7,sample(),today,TimeBasis::manual,nullptr,&r);
    r.attempted(200,outcome);
    check(keep_queued(outcome) && r.inspect(200) && !r.permitted(),"withdrawal before I/O needs no failure cooldown");
}
static void legacy_overhang() {
    folder("extra");folder("extra/HC7LOG");
    auto path="extra/HC7LOG/00000001.HC7";
    fill(path,32768,past);
    auto row=encode_entry({9,today,sample(),TimeBasis::manual});
    auto f=fopen(path,"ab");assert(f && fwrite(&row,sizeof row,1,f)==1 && !fclose(f));
    Journal j;static TimeIndex index{};Report r{};
    auto receive=[](const Stored&,void*){return true;};
    auto found=visit("extra",{today,today+1},receive,nullptr,r,nullptr,&index);
    check(found && r.records==1 && !r.corrupt,"one historical overflow row remains readable");
    auto outcome=j.try_append("extra",10,sample(),today,TimeBasis::manual);
    check(archived(outcome) && length(path)==4194432 && length("extra/HC7LOG/00000002.HC7")==128,
          "legacy overhang never extended, new row retained");
    check(visit("extra",{today,today+1},receive,nullptr,r,nullptr,&index) && r.records==2 && !r.corrupt,
          "old overflow row and new segment both reachable");
    check(csv("extra",{},[](const char*,size_t,void*){return true;},nullptr,r) && r.records==32770 && !r.corrupt,
          "all 32770 records in streamed download");
}
static void space_notice() {
    Journal j;Recorder r;
    assert(j.capacity(r,0,true,export_floor));
    auto epoch=Journal::epoch();
    Journal::observe_free(export_floor-1);
    Journal::observe_free(journal_floor);
    assert(r.permitted());
    for(int i=0;i<129;i++) {
        for(int k=0;k<i;k++) r.written(k,true);
        auto observed=Journal::probe();
        Journal::observe_free(i?journal_floor-1:0);
        assert(r.state()==Media::full && !r.permitted() && r.inspect(201));
        assert(Journal::epoch()==epoch);
        assert(!j.capacity(r,202,true,export_floor,observed));
        assert(!r.permitted() && r.inspect(202));
        assert(j.capacity(r,203,true,export_floor) && r.permitted());
        epoch=Journal::epoch();
    }
    assert(j.capacity(r,204,true,0) && r.state()==Media::full);
    epoch=Journal::epoch();
    for(int i=0;i<60;i++) {
        Journal::observe_free(0);
        assert(j.capacity(r,205+i,true,0) && !r.permitted() && Journal::epoch()==epoch);
    }
    check(true,"capacity notifications: 129 balances, two distinct floors and 60 stable full probes");
}
static Trend reading;
static Accumulator accumulator;
static const char *changing;
static bool replaced;
static void rewrite(unsigned blocks,bool newer) {
    auto f=fopen(changing,"wb");assert(f);
    auto other=sample();
    other.window={};
    Sample value{};value.status=Status::valid;value.values[0]=9;
    other.window.add(value,1);
    for(unsigned i=0;i<128*blocks;i++) {
        // This file keeps every seam identical, including the last row.
        auto item=encode_entry({2,(blocks==3 && i/128==1)?past:today,
                                newer && i%128!=127?other:sample(),TimeBasis::manual});
        assert(fwrite(&item,sizeof item,1,f)==1);
    }
    assert(!fclose(f));
}
static unsigned file_blocks;
static bool exchange() {
    if(!replaced && reading.report.records==1) {
        rewrite(file_blocks,true);
        replaced=true;
    }
    return false;
}
static Query day_query() {
    return {{today,today+3600000},60000,1,1,{{9,Protocol::ph,0}},Statistic::mean};
}
static void cross_trend(bool gap) {
    auto root=gap?"gap":"inflight";
    folder(root);folder(gap?"gap/HC7LOG":"inflight/HC7LOG");
    changing=gap?"gap/HC7LOG/00000001.HC7":"inflight/HC7LOG/00000001.HC7";
    replaced=false;file_blocks=gap?3:2;
    rewrite(file_blocks,false);
    accumulator.index={};
    auto q=day_query();
    if(gap) assert(read_trend(root,q,reading,accumulator) && reading.stats[0].sum==1792);
    auto epoch=Journal::epoch();
    bool ok=read_trend(root,q,reading,accumulator,exchange);
    printf("indexed gap=%d ok=%d n=%u sum=%.0f reads=%u\n",gap,ok,reading.report.records,
           reading.stats[0].sum,reading.report.payload_reads);
    check(replaced && !ok && !reading.ok && reading.report.records==128 && epoch!=Journal::epoch(),
          "same seam, changing values: no cross-file trend");
    assert(read_trend(root,q,reading,accumulator) && reading.stats[0].sum==2300);
}
static void old_footer(bool closed) {
    const char *root=closed?"old":"tail";
    folder(root);folder(closed?"old/HC7LOG":"tail/HC7LOG");
    auto f=fopen(closed?"old/HC7LOG/00000001.HC7":"tail/HC7LOG/00000001.HC7","wb");assert(f);
    Seal seal{1,0,0,0,0};
    for(unsigned i=0;i<samples_per_seal;i++) {
        auto item=encode_entry({2,i==16384?today:past,sample(),TimeBasis::manual});
        assert(fwrite(&item,sizeof item,1,f)==1);
        seal.include(past);
    }
    auto e=seal.encode();assert(fwrite(&e,sizeof e,1,f)==1 && !fclose(f));
    if(closed) fill("old/HC7LOG/00000002.HC7",1,past);
    auto q=day_query();
    accumulator.index={};
    for(int i=0;i<2;i++) {
        bool ok=read_trend(root,q,reading,accumulator);
        printf("footer closed=%d warm=%d records=%u reads=%u\n",closed,i,reading.report.records,reading.report.payload_reads);
        check(ok && reading.report.records==1 && reading.stats[0].sum==7 && reading.any,
              "index uses actual middle record despite valid obsolete summary");
    }
    Report report{};
    check(csv(root,q.range,[](const char*,size_t,void*){return true;},nullptr,report) && report.records==1,
          "dated CSV finds middle record");
}
static void stale_chart() {
    folder("queued");folder("queued/HC7LOG");
    auto path="queued/HC7LOG/00000001.HC7";
    fill(path,1,today);
    auto q=day_query();
    accumulator.index={};
    assert(read_trend("queued",q,reading,accumulator) && reading.ok && reading.any);
    float values[60]{};
    CopyControl job{};job.reset();
    ChartCapture captures[3]{};
    Contents modes[]={Contents::summary,Contents::period,Contents::selected};
    for(int i=0;i<3;i++) {
        auto &c=captures[i];
        c.values=values;c.capacity=60;
        assert(c.freeze({&reading,11,modes[i],1,{0}}));
    }
    Journal::discontinuity();
    // Same row on both sides. No need to change the data or access real media.
    for(int i=0;i<3;i++) {
        auto r=copy_csv("queued",q.range,90+i,nullptr,max_part_rows,nullptr,nullptr,&captures[i]);
        printf("queued chart mode=%d state=%d name=%s\n",i,int(r.state),r.name);
        check(r.state==FileState::read_failed && !r.residue && !r.parts && !*r.name,
              "chart queued before outage rejected before staging");
        assert(r.ticket==11 && r.content==modes[i]);
        assert(!captures[i].freeze({&reading,11,modes[i],1,{0}}));
    }
    auto status=copy_csv("queued",{},93,nullptr,max_part_rows,&job);
    check(status.state==FileState::read_failed && !status.residue && !status.parts && !*status.name,
          "raw download queued before outage rejected");
    assert(!job.claim(CopyControl::stop)); // Rejected job already settled.
    job.reset();
    assert(job.claim(CopyControl::stop));
    assert(copy_csv("queued",{},93,nullptr,max_part_rows,&job).state==FileState::cancelled);
    job.reset();
    assert(read_trend("queued",q,reading,accumulator));
    for(int i=0;i<3;i++) {
        auto &c=captures[i];
        assert(c.freeze({&reading,12,modes[i],1,{0}}));
        job.reset();
        auto r=copy_csv("queued",q.range,90+i,nullptr,max_part_rows,&job,nullptr,&c);
        assert(r.state==FileState::done && r.ticket==12 && r.rows);
    }
    job.reset();
    assert(copy_csv("queued",{},93,nullptr,max_part_rows,&job).state==FileState::done);
}
static void remote_reader() {
    int calls=0;
    auto peer=[&](int fd){assert(fd==4);return ++calls==2;};
    RemoteRead web{Journal::epoch(),4};
    for(int i=0;i<10000;i++) assert(!web.stopped(500+i/100,peer));
    assert(calls==1 && web.stopped(600,peer) && web.stopped(900,peer) && calls==2);
    RemoteRead api{Journal::epoch(),-1};
    assert(!api.stopped(901,peer) && calls==2);
    Journal::discontinuity();
    assert(api.stopped(902,peer) && calls==2);
    check(true,"browser peer checks throttled, explicit API half-close, out-of-date requests stopped");
}
// A capacity probe grants the next write. Only durable success can clear a
// previous write failure, even if a higher priority fault intervenes.
static void failed_then_full() {
    unsigned scenarios=0,lost=0;
    constexpr AppendResult cases[]={AppendResult::not_started,AppendResult::uncertain,AppendResult::verified_after_close};
    for(auto kind:cases) {
        for(int route=0;route<6;++route) {
            Journal j;Recorder r;
            assert(j.capacity(r,0,true,export_floor));
            r.attempted(1,kind);
            assert(r.state()==Media::write_error && !r.permitted() && !r.inspect(60000));
            auto probe=Journal::probe();
            if(route==1 || route==3){
                assert(j.capacity(r,60001,false,0));
                assert(r.state()==Media::inaccessible && !r.permitted() && !r.inspect(120000));
            }
            if(route==2 || route==3){
                assert(j.capacity(r,120001,true,0));
                assert(r.state()==Media::full && !r.permitted() && !r.inspect(180000));
            }
            if(route>=4){
                if(route==4) Journal::discontinuity();
                else Journal::observe_free(journal_floor-1);
                assert(!j.capacity(r,60001,true,export_floor,probe));
                assert(!r.permitted() && r.inspect(60001));
            }
            assert(j.capacity(r,180001,true,export_floor));
            assert(r.permitted() && !r.defer() && readable(r.state()));
            ++scenarios;
            if(r.state()!=Media::write_error) ++lost;
            r.attempted(180002,AppendResult::invalid);
            r.attempted(180003,AppendResult::recheck);
            assert(!r.permitted() && r.inspect(180003));
            assert(j.capacity(r,180004,true,export_floor));
            assert(r.permitted());
            if(r.state()!=Media::write_error) ++lost;
            r.attempted(180005,AppendResult::confirmed);
            assert(r.state()==Media::writable && r.permitted());
        }
    }
    printf("recovery routes=%u wrong healthy observations=%u of %u\n",scenarios,lost,2*scenarios);
    check(lost==0,"capacity restoration alone cannot clear a write failure");
    Recorder fresh;Journal file;
    assert(file.capacity(fresh,0,false,0) && file.capacity(fresh,60000,true,0));
    assert(file.capacity(fresh,120000,true,export_floor) && fresh.state()==Media::writable);
    for(int i=0;i<128;i++) fresh.attempted(120000+i,AppendResult::confirmed);
    assert(fresh.state()==Media::writable && !fresh.permitted() && fresh.inspect(120128));
    assert(file.capacity(fresh,120128,true,export_floor));
    for(int i=1;i<=2;++i) {
        fresh.attempted(i*180000,AppendResult::not_started);
        fresh.written(i*180000+1,true); // no grant, can't clear
        assert(file.capacity(fresh,i*180000+60000,true,export_floor));
        assert(fresh.state()==Media::write_error && fresh.permitted());
    }
    fresh.attempted(420001,AppendResult::confirmed);
    assert(fresh.state()==Media::writable);
    fresh.attempted(420002,AppendResult::not_started,UINT32_MAX);
    fresh.released(UINT32_MAX);assert(!fresh.inspect(420003));
    fresh.released(0);assert(fresh.inspect(420003) && !fresh.permitted());
    fresh.capacity(420004,true,0);fresh.released(1);assert(!fresh.inspect(420005));
    fresh.capacity(480005,true,export_floor);
    fresh.attempted(480006,AppendResult::uncertain,1);
    fresh.released(2);assert(!fresh.inspect(480007));
    assert(fresh.inspect(540006));
}
int main() {
    failed_then_full();
    remote_reader();
    stale_chart();
    cross_trend(false);
    cross_trend(true);
    old_footer(false);
    old_footer(true);
    fflush(stdout);
    space_notice();
    exhausted();
    withdrawn();
    legacy_overhang();
    fflush(stdout);
    unchanged_full();
    revoke();
    aliases();
    for(int i=0;i<3;i++) drift(i);
    crossing();
    lost_cursor();
    readback(false,false);
    readback(true,false);
    readback(false,true);
    return errors?1:0;
}
