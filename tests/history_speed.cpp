// Storage fixture. Run only from tools/history_speed.py in its private temporary directory.
#include "archive.hpp"
#include <stdio.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <time.h>
using namespace hc;
static void measure(bool sealed) {
    constexpr unsigned segments=6;
    constexpr int64_t date=1766361600000LL;
    Snapshot sample{};
    sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};s.status=Status::valid;s.values[0]=6.5f;s.values[1]=26;
    sample.window.add(s,3);
    const char *dir=sealed?"sealed":"legacy";
    for(unsigned k=1;k<=segments;k++) {
        char name[192];snprintf(name,sizeof(name),"%s/HC7LOG/%08X.HC7",dir,k);
        FILE *f=fopen(name,"wb");assert(f);
        int64_t ms=date+100000*k;
        auto e=encode_entry({k,ms,sample});
        Seal bound{k,0,0,0,0};
        for(unsigned n=0;n<samples_per_seal;n++) {
            bound.include(ms);
            assert(fwrite(&e,sizeof(e),1,f)==1);
        }
        if(sealed) {
            auto last=bound.encode();
            assert(fwrite(&last,sizeof(last),1,f)==1);
        }
        assert(!fclose(f));
    }
    auto accept=[](const Stored &s,void*){return s.snap.window.last[0]==6.5f;};
    Report rep{};
    static TimeIndex index{};
    index={};
    clock_t begin=clock();
    for(int n=0;n<3;n++) {
        assert(visit(dir,{date+segments*100000,date+segments*100000+1},accept,nullptr,rep,nullptr,&index));
        assert(rep.records==samples_per_seal && !rep.corrupt && !rep.undated);
        assert(rep.sealed_skips==(sealed && n?segments-1:0));
        assert(rep.payload_reads==(segments+1-rep.sealed_skips)*256);
        printf("%s pass %d: %u blocks including checks\n",dir,n,rep.payload_reads);
    }
    double elapsed=double(clock()-begin)/CLOCKS_PER_SEC;
    printf("host %s 3 queries %.3f s, %u excluded segments, %u records each\n",dir,elapsed,rep.sealed_skips,rep.records);
    assert(visit(dir,{},accept,nullptr,rep) && rep.records==segments*samples_per_seal && !rep.corrupt);
}
int main(int argc,char**) {
    measure(false);measure(true);
    if(argc==1) return 0;
    Snapshot sample{};sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};s.status=Status::valid;s.values[0]=6.5f;s.values[1]=26;
    sample.window.add(s,3);
    Journal journal;
    for(unsigned n=0;n<=samples_per_seal;n++)
        assert(journal.append("durable",7,sample,n==305?1255:1000));
    auto accept=[](const Stored &,void*){return true;};
    Report r{};
    assert(visit("durable",{},accept,nullptr,r) && r.records==samples_per_seal+1 && !r.corrupt);
    static TimeIndex index{};
    assert(visit("durable",{1255,1256},accept,nullptr,r,nullptr,&index) && r.records==1 && !r.sealed_skips);
    assert(visit("durable",{1256,1257},accept,nullptr,r,nullptr,&index) && r.records==0 && r.sealed_skips==1);
    puts("PASS real writer: 32768 durable appends, rollover, min/max, full count");
}
