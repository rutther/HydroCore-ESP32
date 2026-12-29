// Private LCD reader. Exercise page reservation failure, replacement, and
// media failure independently of the host filesystem and ESP heap.
#include "trend.hpp"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef NDEBUG
#error This fixture requires assertions.
#endif
using namespace hc;
static int live,cap,stop_at,seen,opens;
static bool stopped,media_failure;
static int stop_row;
static StatisticPage pages[StatisticPages::limit];
static Accumulator scratch;
static PanelTrend result;
namespace hc {
const Map *lookup(Protocol p){
    static const Map ec{"EC",0,5,{}};
    return p==Protocol::ec?&ec:nullptr;
}
bool visit(const char*,Span s,Visit send,void *ctx,Report &report,bool (*cancel)(),TimeIndex*){
    ++opens;
    report.epoch=Journal::epoch();
    for(int i=0;i<3;i++){
        if(cancel && cancel())return false;
        Stored r{};
        r.snap.sensor={Protocol::ec,uint8_t(10+i),31,0,3,10};
        r.epoch_ms=s.until_ms-1;
        auto &w=r.snap.window;
        w.good=2;
        for(int m=0;m<5;m++){
            float v=10*i+m;
            w.low[m]=v-2;w.high[m]=v+3;w.last[m]=v+1;w.sum[m]=v*2;
        }
        if(!send(r,ctx))return false;
        ++seen;
        if(seen==stop_row)stopped=true;
    }
    return !media_failure;
}
}
static StatisticPage *reserve(int i){
    assert(i==live && i<StatisticPages::limit);
    if(i==cap)return nullptr;
    stopped=++live==stop_at;
    return &pages[i];
}
static bool cancel(){return stopped;}
#ifndef PREVIOUS
static void discard(StatisticPage *p){
    assert(live>0 && p==&pages[live-1]);
    --live;
    memset(p,0xa5,sizeof(*p));
}
#endif
static bool run(int steps,Statistic mode=Statistic::mean,int n=15){
    Query q{};q.ticket=1;q.step=10000;q.n=n;q.mode=mode;
    q.range={1766361600000LL,1766361600000LL+steps*q.step};
    for(int i=0;i<15;i++)q.keys[i]={uint8_t(10+i/5),Protocol::ec,uint8_t(i%5)};
    seen=opens=0;
#ifdef PREVIOUS
    return read_trend("",q,result,scratch,cancel,result.cache(q,reserve));
#else
    return result.load("",q,scratch,cancel,reserve,discard);
#endif
}
static void verify(int steps,bool cached){
    assert(seen==3 && result.ok && result.size==steps && !!result.alternatives==cached);
    const int offsets[]={0,-2,3,1};
    for(int i=0;i<15;i++)assert(result.values[i][steps-1]==10*(i/5)+i%5+offsets[int(result.query.mode)]);
    if(cached)for(int m=0;m<4;m++){
        assert(result.select(Statistic(m)));
        for(int i=0;i<15;i++)assert(result.values[i][steps-1]==10*(i/5)+i%5+offsets[m]);
    }
}
int main(){
#ifndef PREVIOUS
    // 14 rows of 3601 used to need 9 pages. With just 8 free, the old
    // cache rolled back and left the next capture and HTTP reader room.
    cap=8;
    assert(run(3601,Statistic::last,14));
    assert(result.ok && result.values[13][3600]==24);
    const size_t available=(cap-live)*sizeof(StatisticPage);
    assert(available>=sizeof(ChartCapture)+10*3601*sizeof(float)+sizeof(WebHistory));
    assert(!live && !result.alternatives);
    static float cells[10*3601];
    static WebHistory phone;
    ChartCapture csv{};
    csv.values=cells;csv.capacity=10*3601;
    ChartRequest request{&result,1,Contents::summary,10,{0,1,2,3,4,5,6,7,8,9}};
    assert(csv.freeze(request) && csv.valid(result.query.range));
    auto mobile=result.query;
    mobile.n=1;mobile.keys[0]=result.query.keys[13];
    assert(read_trend("",mobile,phone.result,phone.work));
    assert(phone.result.values[0][3600]==24);
    for(int i=0;i<10;i++)assert(cells[i*3601+3600]==10*(i/5)+i%5+1);
    stop_at=9;cap=9;
    assert(!run(3601,Statistic::last,14) && stopped && !live && !opens);
    stopped=false;stop_at=0;
    puts("PASS: 14x3601 rollback, CSV + HTTP space and cancellation before scan");
#endif
    cap=8;assert(run(4320));verify(4320,false);
    printf("denied page nine: retained=%zu\n",size_t(live)*sizeof(StatisticPage));
#ifdef PREVIOUS
    assert(live==8);
#else
    assert(!live);
    for(int warm=0;warm<=1;warm++){
        cap=9;assert(run(warm?1095:1080));verify(warm?1095:1080,true);
        assert(live==warm);
        for(cap=warm;cap<9;cap++)for(int m=0;m<4;m++){
            assert(run(4320,Statistic(m)));verify(4320,false);assert(live==warm);
            assert(!result.select(Statistic((m+1)%4)));
        }
        for(stop_at=warm+1;stop_at<=9;stop_at++){
            assert(!run(4320) && stopped && live==warm && !opens && !result.ok);
            stopped=false;
        }
        stop_at=0;media_failure=true;
        assert(!run(4320) && seen==3 && !result.ok && !result.alternatives && live==warm);
        media_failure=false;
        for(stop_row=1;stop_row<=3;stop_row++){
            assert(!run(4320) && stopped && seen==stop_row && !result.ok && !result.alternatives && live==warm);
            stopped=false;
        }
        stop_row=0;
    }
    cap=9;
    assert(run(3601,Statistic::last,14) && live==8 && result.alternatives);
    assert(result.select(Statistic::minimum) && result.values[13][3600]==21);
    assert(run(4320) && live==9);verify(4320,true);
    cap=0;assert(run(4320) && live==9);verify(4320,true);
    puts("PASS: 68 refused allocations, 17 superseded reservations, six superseded scans, two failed reads, full reuse and retry");
#endif
}
