// Offline trend scan: deliberately reuse dirty storage across normal and dense grids.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "trend.hpp"
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
using namespace hc;
#ifdef NDEBUG
#error Assertions must be enabled
#endif
namespace hc {
static int pitch,nsteps,meters,stride,repeats;
static bool blank=false,edge=false;
const Map *lookup(Protocol p) {
    static const Map ec{"EC",0,5,{}};
    return p==Protocol::ec?&ec:nullptr;
}
bool visit(const char *,Span span,Visit send,void *ctx,Report &r,bool (*)(),TimeIndex *) {
    r.epoch=Journal::epoch();
    if(blank)return true;
    for(int j=0;j<nsteps;j+=stride)for(int a=0;a<meters;a++){
        Stored s{};s.snap.sensor={Protocol::ec,uint8_t(10+a),31,0,3,10};
        auto &w=s.snap.window;
        for(int h=0;h<repeats;++h) {
            // A later delivered, older sample must not replace the last.
            s.epoch_ms=span.from_ms+j*int64_t(pitch)+(h%2?7:pitch-1);
            s.record_check=++r.records;
            w.errors=j%29==7;w.good=w.errors?0:unsigned(h+1);
            for(int m=0;m<5;++m){
                float x=j==0?-0.0f:((j*5+13*a+17*m+41*h)%991-490)*.125f;
                if(edge && j>0) {
                    const float extremes[]={-FLT_MAX,FLT_MAX,FLT_TRUE_MIN,-FLT_TRUE_MIN,-0.f};
                    x=extremes[m];
                }
                w.low[m]=x-1;w.high[m]=x+2;w.last[m]=x;w.sum[m]=double(x)*w.good;
            }
            if(!send(s,ctx))return false;
        }
    }
    return true;
}
}
static Alternatives alt;
static Trend panel;
static Accumulator scratch;
static WebHistory web;
static Query q;
static bool phone,cached;
static bool scan(){
    if(phone)return read_trend("",q,web.result,web.work);
    return read_trend("",q,panel,scratch,nullptr,cached?&alt:nullptr);
}
static FILE *dump;
template<class T>static void emit(T &t){
    assert(t.ok && t.size==nsteps);
    for(int i=0;i<q.n;++i){
        assert(fwrite(t.values[i],sizeof(float),nsteps,dump)==size_t(nsteps));
        assert(fwrite(&t.low[i],sizeof(float),1,dump)==1);
        assert(fwrite(&t.high[i],sizeof(float),1,dump)==1);
        assert(fwrite(&t.stats[i].sum,sizeof(double),1,dump)==1);
        for(int j=0;j<nsteps;j++){
            if(blank || j%stride || j%29==7)assert(isnan(t.values[i][j]));
            else assert(isfinite(t.values[i][j]));
        }
    }
}
static void config(int n,int m,int every,int rep,int step,int type){
    phone=type==2;cached=type==0;
    nsteps=n;meters=m;stride=every;repeats=rep;pitch=step;
    q={};q.range.from_ms=1766361600000LL;q.range.until_ms=q.range.from_ms+n*int64_t(step);
    q.step=step;q.ticket=1;q.n=phone?1:5*m;
    for(int i=0;i<q.n;i++)q.keys[i]={uint8_t(10+i/5),Protocol::ec,uint8_t(i%5)};
}
static void check(int n,int step,int type,int every,int rep) {
    config(n,type==2?1:3,every,rep,step,type);
    for(int mode=0;mode<4;++mode) {
        memset(static_cast<void*>(scratch.data),0xff,sizeof scratch.data);
        memset(static_cast<void*>(web.work.data),0xff,sizeof web.work.data);
        q.mode=Statistic(mode);
        assert(scan());
        if(phone)emit(web.result);
        else {
            emit(panel);
            if(cached)for(int j=0;j<4;j++){assert(panel.select(Statistic(j)));emit(panel);}
        }
    }
}
static unsigned long long cycles(){
    unsigned long long value=0;
    assert(QueryThreadCycleTime(GetCurrentThread(),&value));
    return value;
}
static void run(int id,int n,int m,int every,int rep,int step,int type,int times){
    config(n,m,every,rep,step,type);
    assert(scan());
    auto begin=cycles();
    for(int j=0;j<times;j++){q.mode=Statistic(j%4);assert(scan());}
    auto end=cycles();
    printf("%d,%llu\n",id,end-begin);
}
int main(int argc,char **argv) {
    if(argc>1) {
        dump=fopen(argv[1],"wb");assert(dump);
        edge=true;
        for(int type=0;type<3;type++){
            check(3240,10000,type,7,3);check(3241,10000,type,7,3);
            check(4296,3600000,type,1,2);check(4320,10000,type,345,2);
            check(1095,86400000,type,3,2);
            blank=true;check(372,10000,type,1,1);blank=false;
        }
        assert(fclose(dump)==0);
        return 0;
    }
    run(0,4296,3,97,2,3600000,0,32);
    run(1,4296,3,1,2,3600000,0,4);
    run(2,360,2,1,1,10000,0,64);
    run(3,1095,3,19,3,86400000,0,32);
    run(4,3240,3,6,3,10000,1,16);
    run(5,3241,3,6,3,10000,1,16);
    run(6,360,1,1,2,10000,2,256);
    run(7,4296,1,109,2,3600000,2,512);
}
