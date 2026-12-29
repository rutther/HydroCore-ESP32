// Optional large-file fixture. Run via tools/history_speed.py --months.
#include "trend.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
static int64_t now_ms() {
    LARGE_INTEGER freq,tick;
    QueryPerformanceFrequency(&freq);QueryPerformanceCounter(&tick);
    return tick.QuadPart*1000/freq.QuadPart;
}
#else
#include <time.h>
static int64_t now_ms() {
    timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);
    return int64_t(t.tv_sec)*1000+t.tv_nsec/1000000;
}
#endif
using namespace hc;
static Trend t;
static Accumulator acc;
static constexpr int days=180,per_day=8640;
static constexpr int64_t start=1766361600000LL;
static constexpr unsigned records=days*per_day*3;
static constexpr unsigned complete=records/samples_per_seal;
static constexpr unsigned tail_reads=(records%samples_per_seal+127)/128;
static constexpr unsigned delivery=complete*256+tail_reads;
static_assert(delivery<=36500 && tail_reads==100);
static bool stop_in_preflight() {return t.report.payload_reads>=complete*256+1;}
static void recent(Query q) {
    q.range.from_ms=q.range.until_ms-3600000;
    q.step=10000;
    q.mode=Statistic::mean;
    acc.index={};
    for(int pass=0;pass<2;pass++) {
        auto begin=now_ms();
        assert(read_trend("months",q,t,acc));
        printf("recent pass %d: %u reads, %u windows, %lld ms\n",pass,t.report.payload_reads,t.report.records,(long long)(now_ms()-begin));
        assert(t.ok && t.size==360 && t.report.records==1080 && !t.report.corrupt);
        for(int i=0;i<3;i++) assert(t.stats[i].count==720);
        assert(t.report.payload_reads==(pass?20:delivery+tail_reads));
        assert(t.report.sealed_skips==(pass?complete:0));
    }
    acc.index={};
    assert(!read_trend("months",q,t,acc,stop_in_preflight));
    assert(!t.ok && !t.report.records && t.report.payload_reads==complete*256+1);
    assert(read_trend("months",q,t,acc) && t.report.records==1080 && t.report.payload_reads==2*tail_reads);
    puts("PASS recent retry after cancelling the first tail verification read");
}
static void seed() {
    FILE *f=nullptr;
    Seal bound{};
    for(unsigned i=0;i<records;i++) {
        if(!f) {
            bound={bound.segment+1,0,0,0,0};
            char name[128];snprintf(name,sizeof(name),"months/HC7LOG/%08X.HC7",bound.segment);
            f=fopen(name,"wb");assert(f);
        }
        int sensor=i%3;
        int64_t offset=i/3*10000LL+10000;
        int64_t ms=start+offset;
        bound.include(ms);
        Snapshot snap{};
        snap.index=sensor;snap.end_ms=offset;
        snap.sensor={Protocol(sensor+1),uint8_t(10-sensor),1,0,3,10};
        auto &w=snap.window;
        w.start_ms=offset-10000;
        w.good=2;w.errors=i%3==0;
        double v=10*sensor+(i/3)%4;
        w.sum[0]=2*v;w.low[0]=float(v-1);w.high[0]=w.last[0]=float(v+1);
        auto e=encode_entry({17,ms,snap,i%3==2?TimeBasis::estimated:TimeBasis::network});
        assert(fwrite(&e,sizeof(e),1,f)==1);
        if(bound.count==samples_per_seal) {
            e=bound.encode();assert(fwrite(&e,sizeof(e),1,f)==1);
            assert(!fclose(f));f=nullptr;
        }
    }
    if(f) assert(!fclose(f));
    printf("seed %u windows %u segments\n",records,bound.segment);
}
static void full_export() {
    auto begin=now_ms();
    auto out=copy_csv("months",{},0x1234);
    assert(out.report.payload_reads==delivery+tail_reads);
    assert(out.state==FileState::done && out.parts==5 && out.report.records==records && !out.report.corrupt);
    char path[96],line[400];
    unsigned seen=0;
    for(unsigned i=1;i<=out.parts;i++) {
        snprintf(path,sizeof(path),"months/%s/%08u.CSV",out.name,i);
        FILE *f=fopen(path,"rb");assert(f);
        assert(fgets(line,sizeof(line),f) && strstr(line,"window_end_utc,") && strstr(line,",protocol_id,model_stamp,row_kind\r\n"));
        unsigned count=0;
        while(fgets(line,sizeof(line),f)) {
            long long end=0;
            unsigned addr=0;
            assert(sscanf(line,"%*[^,],00000011,%lld,10000,%u,",&end,&addr)==2);
            assert(end==10000LL*(seen/3+1) && addr==10-seen%3);
            assert(strstr(line,",,measurement\r\n"));
            ++seen;++count;
        }
        assert(!ferror(f) && !fclose(f));
        assert(count==(i==5?records-4000000:max_part_rows));
    }
    assert(seen==records);
    printf("all CSV reads including active-tail verification: %u blocks\n",out.report.payload_reads);
    printf("PASS: %u rows in order across %u CSV files, %lld ms\n",seen,out.parts,(long long)(now_ms()-begin));
}
int main(int argc,char **) {
    seed();
    if(argc>1) {full_export();return 0;}
    Query q{};q.n=3;
    for(int i=0;i<3;i++) q.keys[i]={uint8_t(10-i),Protocol(i+1),0};
    q.range={start+1,start+1+days*day_ms};q.step=day_ms;
    constexpr float expected[]={1.5f,-1.f,4.f,4.f};
    static Alternatives alt;
    for(int shared=0;shared<2;shared++) for(int mode=0;mode<4;mode++) {
        q.mode=Statistic(mode);
        auto begin=now_ms();
        if(shared && mode) assert(t.select(q.mode));
        else assert(read_trend("months",q,t,acc,nullptr,shared?&alt:nullptr));
        auto elapsed=now_ms()-begin;
        assert(t.any && t.size==days && t.report.records==records && !t.report.corrupt);
        assert(t.estimated==records/3);
        for(int i=0;i<3;i++) {
            auto &s=t.stats[i];
            assert(s.count==records/3*2 && s.errors==(i?0:records/3));
            assert(s.minimum==i*10-1 && s.maximum==i*10+4 && s.sum==(10*i+1.5)*s.count);
            for(int j=0;j<days;j++) assert(t.values[i][j]==10*i+expected[mode]);
        }
        assert(t.report.payload_reads==delivery+tail_reads);
        printf("%s mode %d  %lld ms  %u records  %u data reads\n",shared?"shared":"separate",mode,(long long)elapsed,t.report.records,shared && mode?0:t.report.payload_reads);
    }
    recent(q);
}
