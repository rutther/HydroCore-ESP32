// Private scratch directories only. Never use an installed card.
#include "archive.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
using namespace hc;
#ifndef OLD_INDEX
static uint64_t runs;
static uint32_t seed=27;
static uint32_t random32(){seed=seed*1664525u+1013904223u;return seed;}
static void compare(const SegmentRange &r) {
    static SealedIndex cache{};
    cache.remember(r);
    auto entry=cache.get(SealedIndex::slot(r.id));
    assert(entry.id==r.id && entry.bad==r.bad && entry.undated==r.undated);
    assert(entry.first==r.first && entry.last==r.last);
    ++runs;
}
#endif
struct Result {
    uint64_t sequence=0;
    uint32_t count=0;
    static bool accept(const Stored &s,void *ctx) {
        auto &r=*static_cast<Result*>(ctx);
        r.sequence=r.sequence*131+uint64_t(s.epoch_ms)+s.session;
        ++r.count;
        return true;
    }
};
int main(int argc,char **argv){
    const int64_t cap=(INT64_C(1)<<48)-1;
#ifndef OLD_INDEX
    const int64_t cases[]={0,1,2,4294967295LL,4294967296LL,1766361600000LL,
        253402300799999LL,cap-1,cap,cap+1,cap+2,INT64_MAX-1,INT64_MAX};
    const uint32_t ids[]={1,4095,4096,4097,8192,16384,32768,65535,65536,UINT32_MAX};
    static SealedIndex probe{};
    for(unsigned i=0;i<SealedIndex::slots;i++) {
        assert(!probe.get(i).id);
        probe.remember({1,INT64_MAX,4096+i,uint16_t(i%2),0});
        assert(probe.get(i).id==4096+i);
        probe.remember({2,INT64_MAX-1,8192+i,uint16_t(i%2),0});
        assert(probe.get(i).id==8192+i);
    }
    probe.invalidate_bad();
    for(unsigned i=0;i<SealedIndex::slots;i++)assert(probe.get(i).id==(i%2?0:8192+i));
    for(auto id:ids) {
        for(auto a:cases)for(auto b:cases)if(a<=b && (a || !b)) {
            compare({a,b,id,0,0});
            compare({a,b,id,1,2});
        }
        for(unsigned n=0;n<=32768;n++){
            compare({0,0,id,uint16_t(n),uint16_t(32768-n)});
            if(n<32768) {
                compare({1,INT64_MAX,id,uint16_t(n),0});
                compare({1,INT64_MAX,id,0,uint16_t(n)});
            }
        }
    }
    // Exercise all 20 tag bits, including every possible combination
    // of the four high bits borrowed from the time and count fields.
    for(uint32_t tag=0;tag<(1u<<20);tag++) {
        uint32_t id=(tag<<12)|(1+random32()%4095);
        auto a=int64_t((uint64_t(random32())<<31)|random32());
        auto b=int64_t((uint64_t(random32())<<31)|random32());
        uint16_t bad=random32()%32768;
        uint16_t missing=random32()%(32768-bad);
        compare({a<b?a:b,a<b?b:a,id,bad,missing});
    }
    printf("range checks %llu, entry=%zu reader=%zu\n",(unsigned long long)runs,sizeof(SealedIndex)/SealedIndex::slots,sizeof(TimeIndex));
#endif
    Snapshot sample{};sample.sensor={Protocol::ph,12,3,0,3,10};sample.end_ms=10000;
    Sample s{};s.status=Status::valid;s.values[0]=6.5f;s.values[1]=26;
    sample.window.add(s,3);
    const int64_t ms[]={1766361600000LL,cap-1,cap,cap+1,INT64_MAX,1766361600001LL};
    const bool ordinary=argc>1 && !strcmp(argv[1],"ordinary");
    const bool mixed=argc>1 && !strcmp(argv[1],"mixed");
    if(argc<3)for(unsigned i=0;i<sizeof(ms)/sizeof(*ms);++i) {
        char name[128];
        snprintf(name,sizeof(name),"HC7LOG/%08X.HC7",i+1);
        auto file=fopen(name,"wb");assert(file);
        const int64_t t=ordinary?ms[0]+i:ms[i];
        const auto entry=encode_entry({i+1,t,sample});
        Stored v{};
        assert(decode_entry(entry,v) && v.epoch_ms==t);
        const Entry blank=encode_entry({i+1,0,sample});
        Entry damaged=entry;
        damaged.bytes[20]^=1;
        assert(decode_entry(blank,v) && !v.epoch_ms);
        assert(!decode_entry(damaged,v));
        for(unsigned j=0;j<segment_size/sizeof(Entry);++j) {
            auto &row=!mixed || j>=2?entry:j?damaged:blank;
            assert(fwrite(&row,sizeof row,1,file)==1);
        }
        assert(!fclose(file));
    }
    static TimeIndex index{};
    unsigned queries=0;
    const Span spans[]={{0,0},{0,1},{0,cap},{cap,cap+1},{cap+1,0},{cap+2,INT64_MAX},
                         {INT64_MAX,0},{ms[0],ms[0]+1},{ms[0]+1,ms[0]+2},{ms[0]+2,cap-1},{cap-1,cap}};
    for(auto range:spans){
        Result uncached{},cached{};
        Report a{},b{};
        assert(visit(".",range,Result::accept,&uncached,a));
        assert(visit(".",range,Result::accept,&cached,b,nullptr,&index));
        assert(a.records==b.records && a.corrupt==b.corrupt && a.undated==b.undated);
        if(mixed)assert(a.corrupt==6 && a.undated==6);
        assert(uncached.sequence==cached.sequence && uncached.count==cached.count);
        printf("query %u raw=%u reads=%u skipped=%u records=%u\n",queries,a.payload_reads,b.payload_reads,b.sealed_skips,b.records);
        fflush(stdout);
        if(range.from_ms==ms[0] && range.until_ms==ms[0]+1)
            assert(b.sealed_skips==5 && b.payload_reads==256);
        if(range.from_ms==INT64_MAX)assert(cached.count==(ordinary?0:segment_size/sizeof(Entry)-(mixed?2:0)));
        ++queries;
    }
    printf("PASS: %u whole archive comparisons, full-width timestamps, chronological boundaries and cache misses\n",queries);
}
