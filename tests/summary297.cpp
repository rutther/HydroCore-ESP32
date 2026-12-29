// Compare allocation, CSV contents and independent snapshot lifetime.
#include "trend.hpp"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <float.h>
using namespace hc;
#ifdef NDEBUG
#error Assertions must be enabled for export verification
#endif
static Trend t;
static float data[max_lines*bins+2];
static ChartCapture c;
static size_t reserved;
static ChartCapture *allocate(size_t count) {
    assert(count<=max_lines*bins);
    reserved=count;
    data[0]=712;data[count+1]=713;
    c.values=data+1;c.capacity=count;
    return &c;
}
static bool capture(const ChartRequest &r) {
#ifdef REFERENCE
    return allocate(ChartCapture::samples(r))->freeze(r);
#else
    return ChartCapture::snapshot(r,allocate);
#endif
}
static ChartRequest prepare(int size,int64_t step,int n,Statistic mode,int shape) {
    auto &q=t.query;
    q.range.from_ms=1660017557123;
    q.range.until_ms=q.range.from_ms+size*step-11;
    q.n=max_series;q.mode=mode;q.step=step;
    assert(interval(q.range.until_ms-q.range.from_ms,q.step)==q.step);
    t.size=size;t.ok=true;t.values.stride=size;t.report.epoch=Journal::epoch();
    for(int i=0;i<q.n;i++)q.keys[i]={uint8_t(10+i/5),Protocol::ec,uint8_t(i%5)};
    ChartRequest req{&t,19,Contents::summary,n,{}};
    for(int i=0;i<n;i++) {
        const int row=req.series[i]=(i*7+13)%max_series;
        for(int j=0;j<size;j++) {
            const bool gap=shape==1 ? (j<size-168) :
                shape==2 ? (j<i*37 || j>=size-i*5 || i==0 || j%9==1) :
                shape==3 ? (j!=(i*401)%size) :
                shape==4 ? (j>=1 && j<size-1) :
                shape==5 ? (j==0 || j==size-1) : false;
            t.values[row][j]=gap?NAN:j==size-1?-0.f:j==0?0.f:j==9?FLT_MIN:
                              j==31?FLT_MAX:(j%3?-1.f:1.f)*float(i*0.04321+j*.81234);
        }
    }
    return req;
}
#ifndef HC_TIMED_EXPORT
static void exercise(int test,int size,int64_t step,int n,int shape,uint32_t limit) {
    ChartRequest r=prepare(size,step,n,Statistic(test%4),shape);
    assert(capture(r) && c.valid(t.query.range));
    assert(reserved<=size_t(n*size));
    assert(data[0]==712 && data[reserved+1]==713);
    size_t kept=0;
    for(int i=0;i<n;i++) {
        auto *row=t.values[r.series[i]];
        int begin=0,end=size;
        while(begin<size && isnan(row[begin]))++begin;
        while(end>begin && isnan(row[end-1]))--end;
        kept+=end-begin;
        for(int j=0;j<size;j++) {
#ifdef REFERENCE
            float x=c.values[i*size+j];
#else
            float x=c.reading(i,j);
#endif
            assert((isnan(x) && isnan(row[j])) || memcmp(&x,row+j,sizeof x)==0);
        }
    }
#ifndef REFERENCE
    assert(kept==reserved);
    --c.capacity;assert(!c.valid(t.query.range));++c.capacity;
    ++c.rows[n-1].offset;assert(!c.valid(t.query.range));--c.rows[n-1].offset;
    auto end=c.rows[0].end;c.rows[0].end=size+1;assert(!c.valid(t.query.range));c.rows[0].end=end;
#endif
    memset(&t.values,0,sizeof(t.values));
    auto s=copy_csv(".",t.query.range,0x7200+test,nullptr,limit,nullptr,nullptr,&c);
    assert(s.state==FileState::done && s.rows==uint32_t(n*size) && s.ticket==19);
    printf("%d,%d,%d,%d,%zu,%zu,%u\n",test,n,size,shape,reserved*4,kept*4,unsigned(s.parts));
}
int main() {
    puts("case,lines,bins,shape,allocated,minimum,parts");
    exercise(0,4320,hour_ms,10,0,max_part_rows);
    exercise(1,4296,hour_ms,10,1,max_part_rows);
    exercise(2,1095,day_ms,10,2,4001);
    exercise(3,4320,hour_ms,10,3,max_part_rows);
    exercise(4,360,10000,4,4,95);
    exercise(5,360,10000,1,5,max_part_rows);
    exercise(6,1,10000,1,0,max_part_rows);
    exercise(7,365,day_ms,10,2,max_part_rows);
    auto r=prepare(360,10000,10,Statistic::mean,0);
    assert(capture(r));
    t.values[r.series[1]][0]=-INFINITY;assert(!capture(r));
    t.values[r.series[1]][0]=NAN;
    t.values[r.series[2]][359]=INFINITY;assert(!capture(r));
    for(int i=0;i<r.n;i++)for(int j=0;j<t.size;j++)t.values[r.series[i]][j]=NAN;
    assert(!capture(r));
    const int invalid[]={-1,max_series,INT32_MAX};
    for(int v:invalid) {
        r.series[0]=v;assert(!capture(r));
    }
    r=prepare(360,10000,10,Statistic::mean,0);
    t.values.stride=359;assert(!capture(r));
    t.values.stride=360;
#ifndef REFERENCE
    assert(!ChartCapture::snapshot(r,[](size_t)->ChartCapture*{return nullptr;}));
    assert(!ChartCapture::snapshot(r,[](size_t n){return allocate(n-1);}));
    assert(!ChartCapture::snapshot(r,[](size_t n){return allocate(n+1);}));
#endif
}
#endif
#ifdef HC_TIMED_EXPORT
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
static unsigned long long clock_cpu() {
    ULONG64 cycles=0;
    assert(QueryThreadCycleTime(GetCurrentThread(),&cycles));
    return cycles;
}
static void speed(int id,int length,int64_t step,int n,int shape) {
    ChartRequest req=prepare(length,step,n,Statistic::mean,shape);
    assert(capture(req));
    constexpr int iterations=128;
    auto begin=clock_cpu();
    for(int i=0;i<iterations;i++)assert(capture(req));
    auto stop=clock_cpu();
    auto status=copy_csv(".",t.query.range,0x9900+id,nullptr,max_part_rows,nullptr,nullptr,&c);
    auto finish=clock_cpu();
    assert(status.state==FileState::done && status.rows==uint32_t(n*length));
    printf("%d,%d,%d,%zu,%llu,%llu\n",id,n,length,reserved*4,(stop-begin)/iterations,finish-stop);
}
int main() {
    puts("id,n,length,bytes,freeze,csv");
    speed(0,4320,hour_ms,10,0);
    speed(1,4296,hour_ms,10,1);
    speed(2,1095,day_ms,10,2);
    speed(3,4320,hour_ms,10,3);
    speed(4,360,10000,4,4);
}
#endif
