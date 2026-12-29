// Two independent history results, alternating like the panel task.
// Feed time-stamped records through the real aggregation and export code.
#include "trend.hpp"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef NDEBUG
#error This test requires active assertions
#endif
using namespace hc;
namespace hc {
const Map *lookup(Protocol p) {
    static const Map ec{"EC",0,5,{}};
    return p==Protocol::ec ? &ec : nullptr;
}
bool visit(const char *,Span range,Visit accept,void *ctx,Report &r,bool (*)(),TimeIndex *) {
    r.epoch=Journal::epoch();
    for(int i=0;i<3;i++)for(int last=0;last<2;last++){
        Stored s{};
        s.snap.sensor={Protocol::ec,uint8_t(10+i),31,0,3,10};
        s.epoch_ms=last?range.until_ms-1:range.from_ms;
        s.record_check=++r.records;
        auto &w=s.snap.window;
        w.good=2;
        for(int m=0;m<5;m++){
            float x=500*i+m+last*10;
            w.low[m]=x-2;w.high[m]=x+3;w.last[m]=x+1;w.sum[m]=x*2;
        }
        if(!accept(s,ctx))return false;
    }
    return true;
}
}
struct Owner {
    PanelTrend t;
    StatisticPage *p[StatisticPages::limit]{};
    int pages=0,obtained=0;
    void drop(StatisticPage *ptr){
        assert(pages>0 && p[pages-1]==ptr);
        p[--pages]=nullptr;
        memset(ptr,0xee,sizeof *ptr);
        free(ptr);
    }
    void query(unsigned id,int n,int steps,int64_t step,int allowance=9,bool expect=true){
        static Accumulator scratch;
        Query q{};q.ticket=id;q.n=n;q.step=step;
        q.range={1766361600000LL-step*steps,1766361600000LL};
        for(int i=0;i<n;i++)q.keys[i]={uint8_t(10+i/5),Protocol::ec,uint8_t(i%5)};
        assert(t.load("",q,scratch,nullptr,[&](int k)->StatisticPage*{
            assert(k==pages);
            if(k>=allowance)return nullptr;
            auto *mem=static_cast<StatisticPage*>(malloc(sizeof(StatisticPage)));
            assert(mem);++obtained;return p[pages++]=mem;
        },[&](StatisticPage *a){drop(a);}));
        assert(t.ok && t.size==steps && (t.alternatives!=nullptr)==expect);
        for(int m=0;m<(expect?4:1);++m){
            assert(t.select(Statistic(m)));
            const int adj[]={0,-2,3,1};
            for(int i=0;i<n;i++){
                int x=500*(i/5)+i%5+adj[m];
                assert(t.values[i][0]==x && t.values[i][steps-1]==x+10);
                for(int j=1;j<steps-1;j++)assert(isnan(t.values[i][j]));
            }
        }
        assert(t.select(Statistic::mean));
    }
};
static Owner pair[2];
static float frozen[43200];
static ChartCapture cap;
static void capture(){
    ChartRequest req{&pair[1].t,1001,Contents::summary,10,{9,1,8,2,7,3,6,4,5,0}};
    assert(ChartCapture::snapshot(req,[](size_t n){
        assert(n==42960);
        cap.values=frozen;cap.capacity=n;return &cap;
    }));
}
static void check(){
    assert(cap.valid(cap.range));
    int ids[]={9,1,8,2,7,3,6,4,5,0};
    for(int i=0;i<10;++i){
        int x=500*(ids[i]/5)+ids[i]%5;
        assert(cap.reading(i,0)==x && cap.reading(i,4295)==x+10);
        for(int j=1;j<4295;j++)assert(isnan(cap.reading(i,j)));
    }
}
static size_t kept(){return (pair[0].pages+pair[1].pages)*sizeof(StatisticPage);}
int main(){
    unsigned ticket=0;
    for(auto &v:pair)v.query(++ticket,15,4296,hour_ms);
    capture();
    printf("179d 15 channels two buffers bytes=%zu\n",kept());
    assert(kept()==1555200);
    for(int j=0;j<36;++j){
        pair[j%2].query(++ticket,10,360,10000);
        check();
    }
    printf("after 36 alternating hour views bytes=%zu\n",kept());
    assert(kept()==1555200);
#ifdef HC_RETIRE
    for(auto &v:pair)v.t.retire_for_probe([&](StatisticPage *p){v.drop(p);});
    check();
    assert(!kept());
    for(auto &v:pair){
        v.query(++ticket,15,4296,hour_ms,0,false);
        assert(!v.t.select(Statistic::minimum));
    }
    puts("REJECT idle trimming disabled cached mode switches on warm revisit");
    check();
#else
    // A live 6 minute plot issues no new history calls.
    printf("live, no request bytes=%zu\n",kept());
    for(auto &v:pair){
        v.query(++ticket,15,4296,hour_ms,0);
        assert(v.obtained==9);
    }
    puts("PASS warm revisit with all further allocations denied");
    check();
    // Cleanup after the last use. No release in the baseline's live phase.
    for(auto &v:pair)while(v.pages)v.drop(v.p[v.pages-1]);
#endif
    assert(!kept());
    puts("PASS detached capture and complete series");
}
