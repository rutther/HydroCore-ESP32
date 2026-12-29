// Windows host time only, running on identical immutable test files.
#include "archive.hpp"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
using namespace hc;
constexpr unsigned segments=6;
constexpr int64_t date=1766361600000LL;
static void prepare() {
    Snapshot sample{};
    sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};s.status=Status::valid;s.values[0]=6.5f;s.values[1]=26;
    sample.window.add(s,3);
    for(unsigned k=1;k<=segments;k++) {
        char path[56];snprintf(path,sizeof(path),"HC7LOG/%08X.HC7",k);
        FILE *f=fopen(path,"wb");assert(f);
        int64_t ms=date+100000*k;
        auto e=encode_entry({k,ms,sample});
        Seal bound{k,0,0,0,0};
        for(unsigned n=0;n<samples_per_seal;n++) {
            bound.include(ms);
            assert(fwrite(&e,sizeof(e),1,f)==1);
        }
        auto last=bound.encode();
        assert(fwrite(&last,sizeof(last),1,f)==1 && !fclose(f));
    }
}
static TimeIndex cache{};
static void measure(const char *label,Span range,unsigned records,unsigned blocks,unsigned skips,unsigned repeat) {
    LARGE_INTEGER a,b,freq;ULONG64 c,d;
    auto accept=[](const Stored &s,void*){return s.snap.window.last[0]==6.5f;};
    assert(QueryPerformanceFrequency(&freq));
    assert(QueryPerformanceCounter(&a) && QueryThreadCycleTime(GetCurrentThread(),&c));
    for(unsigned i=0;i<repeat;++i) {
        Report r{};
        assert(visit(".",range,accept,nullptr,r,nullptr,&cache));
        assert(r.records==records && !r.corrupt && !r.undated && r.payload_reads==blocks && r.sealed_skips==skips);
    }
    assert(QueryThreadCycleTime(GetCurrentThread(),&d) && QueryPerformanceCounter(&b));
    printf("%s,%.2f,%.2f\n",label,double(d-c)/repeat,1e6*(b.QuadPart-a.QuadPart)/freq.QuadPart/repeat);
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"init")){prepare();return 0;}
    assert(argc==1);
    Span last{date+segments*100000,date+segments*100000+1};
    Span earlier{date+100000,date+100001};
    measure("cold",last,samples_per_seal,1792,0,1);
    measure("outside",{date-1000,date},0,0,6,128);
    measure("filtered",earlier,samples_per_seal,256,5,2);
    measure("tail",last,samples_per_seal,512,5,2);
}