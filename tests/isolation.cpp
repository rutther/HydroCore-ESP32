// Independent controllers in a private directory. The drive stub is shared
// across all translation units, including the real configuration writer.
#include "installation.hpp"
#include "emblem.hpp"
#include "inspection.hpp"
#include "card_input.hpp"
#include <assert.h>
#include <stdio.h>
using namespace hc;
static bool fault;
extern "C" uint32_t hc_sd_failure(){return fault;}
extern "C" void hc_sd_abort(){fault=true;}
enum Moment {offline,before,after_verify,after_request,on_stage,change_stage,on_final,healthy};
static Moment when;
static Record slots_[3];
static unsigned writes;
static bool put(int i,const Record &r,void*){
    slots_[i]=r;++writes;
    if(i!=staging_slot && when==on_final) fault=true;
    return true;
}
static bool get(int i,Record &r,void*){
    r=slots_[i];
    if(i==staging_slot && when==on_stage) fault=true;
    if(i==staging_slot && when==change_stage) Journal::discontinuity();
    return true;
}
static void restore(Moment m,bool prior){
    when=m;writes=0;fault=false;
    App app;Discovery bus{};Record blank[2]{};
    for(auto &s:slots_)s={};
    if(prior)blank[0]=slots_[0]=slots_[staging_slot]=pack(defaults(),1);
    app.start(blank,false,true,0,prior?BootEvidence{&slots_[staging_slot],false,1}:BootEvidence{});
    assert(!app.screen().config_fault && app.screen().config.baud==9600);
    app.storage(Media::writable);
    InstallationBox box{};
    installations=&box;
    box.post(InstallationJob::scan);box.process(".",true);
    assert(box.slot[0]==CopySlot::good && box.item[0].cfg.baud==19200);
    box.post(InstallationJob::verify);
    if(m==before)fault=true;
    box.process(".",true);
    assert((box.step()==InstallationJob::checked)==(m!=before));
    if(m==offline)app.storage(Media::inaccessible);
    if(m==after_verify)fault=true;
    bool accepted=app.submit_config(bus,box.item[0].cfg,Submission::restore,1);
    assert(accepted==(m>=after_request));
    if(m==after_request)fault=true;
    if(accepted)app.persist(put,get,nullptr,2);
    auto rate=app.screen().config.baud;
    printf("restore %d writes=%u baud=%u\n",int(m),writes,unsigned(rate));
    assert(!app.pending() && !app.screen().config_fault && rate==(m>=on_final?19200:9600));
    assert(writes==(m>=on_final?2u:m>=on_stage?1u:0u));
    if(fault){
        assert(app.screen().storage_issue() && !app.screen().local_copy_ready());
        assert(app.screen().receipt().matches(app.screen().receipt()));
        Recent r{};r.capture(app.screen(),true);assert(r.storage==AuditState::unavailable);
        app.offer_window({},true,[](PendingWindow){abort();return true;});
        assert(app.screen().missed==1);
    }
    installations=nullptr;
    fault=false;
    Record banks[2]={slots_[0],slots_[1]};
    uint8_t present=(banks[0].bytes[4]?1:0)|(banks[1].bytes[4]?2:0);
    app.start(banks,false,true,0,{slots_[staging_slot].bytes[4]?&slots_[staging_slot]:nullptr,false,present});
    auto &d=app.screen();
    bool review=prior && (m==on_stage || m==change_stage);
    assert(d.config.baud==rate && d.recoverable==review && d.config_fault==review);
    if(review)for(auto &plan:d.config.rules)assert(!plan.enabled);
    printf("restart prior=%d review=%d baud=%u\n",prior,review,unsigned(d.config.baud));
}
static int closed,reading;
static int close_package(FILE *file) {
    ++closed;
    int result=fclose(file);
    if(reading==4)fault=true;
    return reading==3?EOF:result;
}
static void package(int id){
    reading=id;closed=0;fault=false;
    struct Slot{
        bool stopped=false,finished=false;
        bool start(size_t n){return n==8192;}
        bool write(const uint8_t*,size_t){return true;}
        void abort(){stopped=true;}
        void progress(unsigned n){if(reading==5 && n==99)fault=true;}
        Install finish(const Candidate&){assert(closed==1 && !fault);finished=true;return Install::staged;}
    } dest;
    uint8_t data[8193]{},scratch[1024];
    Candidate c{};c.bytes=8192;
    FILE *stream=fopen("input.test","w+b");
    assert(stream);
    size_t n=8192+(id==1)-(id==2);
    assert(fwrite(data,1,n,stream)==n);
    rewind(stream);
    {
        CardInput file(stream,close_package);
        assert(file.read(c.prefix,sizeof(c.prefix)));
        auto r=transfer(c,c,file,dest,scratch,sizeof(scratch));
        assert(r==(id==0?Install::staged:id==1?Install::changed:Install::io));
        assert(dest.finished==(id==0) && dest.stopped==(id!=0));
    }
    assert(closed==1);
    fault=false;
}
int main(){
    setbuf(stdout,nullptr);
    for(int i=0;i<6;++i)package(i);
    puts("PASS 6 package reads including long, short, failed close and two isolation timings");
    static InstallationBox seed{};
    seed.draft.cfg=defaults();seed.draft.cfg.baud=19200;
    seed.post(InstallationJob::write);seed.process(".",true);assert(seed.step()==InstallationJob::saved);
    for(int m=offline;m<=healthy;++m){restore(Moment(m),false);restore(Moment(m),true);}
    EmblemBox images{};
    for(auto &s:images.status)s=EmblemStep::preview;
    images.post(EmblemStep::read);
    images.process(".",nullptr,[](int i)->FILE*{if(i==2)fault=true;return nullptr;});
    assert(images.step()==EmblemStep::error);
    for(auto s:images.status)assert(s!=EmblemStep::preview);
    fault=false;
    Journal j;Recorder w;
    assert(j.capacity(w,0,true,export_floor) && w.permitted());
    auto epoch=Journal::epoch();
    fault=true;
    assert(!w.permitted() && w.state()==Media::isolated && !w.inspect(90000));
    assert(epoch!=Journal::epoch() && !j.capacity(w,90000,true,export_floor));
    assert(keep_queued(j.try_append(".",0,{},0,TimeBasis::network)));
    assert(copy_csv(".",{},422).state==FileState::read_failed);
    Report r{};
    assert(!visit(".",{},[](const Stored &,void*){return true;},nullptr,r));
    assert(read_health()==ReadHealth::unresolved);
    puts("PASS: 16 restore and restart boundaries, missing last emblem, stale permissions, no queue or history admission");
}
