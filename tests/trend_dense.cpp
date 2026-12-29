// One reader enters a second reader while its first and last cells are live.
// Count bits include float NaN representations; never interpret them as floats.
#include "trend_api.hpp"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
using namespace hc;
static Accumulator lcd;
static Trend screen;
static WebHistory phone;
static Alternatives cache;
static bool over,interrupt;
static int nested;
static int countdown;
static bool disconnect(){return --countdown==0;}
static bool fail_send(const char*,size_t,void*){assert(false);return false;}
static Query make_query(int size,int64_t step) {
    Query q{};
    q.range={INT64_MAX-size*step+3,INT64_MAX};
    q.step=step;q.mode=Statistic::last;q.n=1;
    q.keys[0]={247,Protocol::ec,4};
    return q;
}
namespace hc {
const Map *lookup(Protocol p) {
    static const Map m{"fixture",0,5,{}};
    static const Map ph{"pH",0,3,{}};
    return p==Protocol::ec?&m:p==Protocol::ph?&ph:nullptr;
}
bool visit(const char *root,Span span,Visit send,void *ctx,Report &r,bool (*)(),TimeIndex *idx) {
    r.epoch=Journal::epoch();
    bool solo=!strcmp(root,"daily") || !strcmp(root,"overflow") || !strcmp(root,"tail");
    bool inner=solo || !strcmp(root,"phone");
    assert(idx==(inner?&phone.work.index:&lcd.index));
    auto rec=[&](int64_t ms,unsigned count,float v,uint8_t mask=16,Protocol protocol=Protocol::ec){
        Stored s{};
        s.record_check=++r.records;
        s.snap.sensor={protocol,247,mask,0,3,10};
        s.epoch_ms=ms;
        auto &w=s.snap.window;
        w.good=count;
        int metric=protocol==Protocol::ph?2:4;
        w.low[metric]=w.high[metric]=w.last[metric]=v;w.sum[metric]=double(v)*count;
        return send(s,ctx);
    };
    auto a=span.from_ms,b=span.until_ms;
    if(!strcmp(root,"tail"))
        return rec(b-1,0x7f800001u,7) && rec(b-2,1,5) &&
               rec(b-1,UINT32_MAX-0x7f800001u,9) && rec(b-3,1,2);
    if(solo){
        // A one-day offset exceeds both three-byte packing and
        // the exact integer range of binary32. Last append wins ties.
        if(!rec(a,1,7) || !rec(b-1,0x7f800001u,-7.5f) ||
           !rec(b-2,1,9) || !rec(b-1,UINT32_MAX-0x7f800002u,-0.0f))return false;
        return strcmp(root,"overflow") || rec(b-1,1,1);
    }
    if(!strcmp(root,"normal-limit"))
        return rec(b-1,0x7f800001u,7) && rec(b-1,UINT32_MAX-0x7f800001u,9);
    if(!strcmp(root,"one-ms")) {
        return rec(b-1,0x7f800001u,7) && rec(b-2,1,5) &&
               rec(b-1,UINT32_MAX-0x7f800001u,9) && rec(b-3,1,2);
    }
    if(!rec(b-2,UINT32_MAX-2,inner?4:2) || !rec(a,1,7))return false;
    if(!inner) {
        Query other=make_query(nested++%2?3240:4320,10000);
        assert(read_trend("phone",other,phone.result,phone.work));
        assert(phone.result.values[0][0]==7);
        assert(phone.result.values[0][phone.result.size-1]==12);
        if(interrupt)return false;
    }
    if(!rec(b-3,1,10) || !rec(b-2,1,inner?12:11))return false;
    if(!inner && over)return rec(b-1,1,0);
    // Other masks/protocols must not affect this chain.
    return rec(b-1,1,13,2) && rec(b-1,1,14,4,Protocol::ph);
}
}
int main() {
    static_assert(sizeof(BucketRow)<=11*bins);
    static_assert(sizeof(WebHistory)<=154*1024);
    auto day=make_query(1098,day_ms);
    day.range.from_ms=INT64_MAX-1098*day_ms;
    auto &out=phone.result;
    for(int m=0;m<4;m++){
        day.mode=Statistic(m);
        countdown=3;
        assert(!read_trend("daily",day,out,phone.work,disconnect) && !out.ok);
        assert(!single_json(out,fail_send,nullptr));
        assert(!read_trend("overflow",day,out,phone.work) && !out.ok);
        assert(!single_json(out,fail_send,nullptr));
        assert(read_trend("daily",day,out,phone.work));
        assert(out.ok && out.size==1098 && !out.alternatives);
        assert(out.stats[0].count==uint64_t(UINT32_MAX)+1 && out.stats[0].last_ms==INT64_MAX-1);
        assert(out.values[0][0]==7 && isnan(out.values[0][1]));
        float expected[]={float((-7.5*0x7f800001u+9)/UINT32_MAX),-7.5f,9,-0.0f};
        assert(!memcmp(&expected[m],&out.values[0][1097],sizeof(float)));
    }
    int sizes[]={3240,3241,4320,1098,3241,3240};
    for(int n:sizes) {
        Query q=make_query(n,n==1098?day_ms:n==3241?4740000:10000);
        q.keys[1]={247,Protocol::ph,2};
        q.keys[2]={247,Protocol::ec,1};
        q.keys[3]={1,Protocol::ec,4};
        q.n=4;
        for(int mode=0;mode<4;++mode) {
            q.mode=Statistic(mode);
            for(int cached=0;cached<=1;++cached){
                StatisticBuffer *p=cached?&cache:nullptr;
                over=true;
                assert(!read_trend("lcd",q,screen,lcd,nullptr,p) && !screen.ok);
                over=false;interrupt=true;
                assert(!read_trend("lcd",q,screen,lcd,nullptr,p) && !screen.ok);
                interrupt=false;
                assert(read_trend("lcd",q,screen,lcd,nullptr,p));
                assert(screen.ok && screen.size==n && screen.stats[0].count==uint64_t(UINT32_MAX)+1);
                assert(screen.stats[0].last==11 && screen.stats[0].last_ms==INT64_MAX-2);
                assert(screen.stats[1].count==1 && screen.stats[2].count==1 && !screen.stats[3].count);
                float expected[]={2,2,11,11};
                for(int pass=0;pass<(cached?4:1);++pass){
                    int current=(mode+pass)%4;
                    assert(screen.select(Statistic(current)));
                    assert(screen.values[0][0]==7 && screen.values[0][n-1]==expected[current]);
                    assert(screen.values[1][n-1]==14 && screen.values[2][n-1]==0);
                    for(int k=1;k<n-1;++k)assert(isnan(screen.values[0][k]));
                    assert(isnan(screen.values[3][n-1]));
                }
            }
        }
    }
    auto last=make_query(3241,4799999);
    last.range.from_ms=INT64_MAX-3240*last.step-1;
    assert(read_trend("tail",last,out,phone.work));
    assert(out.size==3241 && out.stats[0].count==uint64_t(UINT32_MAX)+2);
    assert(out.values[0][3240]==9 && out.values[0][3239]==5);
    assert(read_trend("one-ms",last,screen,lcd,nullptr,&cache));
    assert(screen.size==3241 && screen.stats[0].count==uint64_t(UINT32_MAX)+2);
    assert(screen.values[0][3240]==9 && screen.values[0][3239]==5);
    assert(screen.select(Statistic::minimum) && screen.values[0][3240]==7);
    last.step=4800000;
    last.range.from_ms=INT64_MAX-180*day_ms+1;
    assert(!read_trend("tail",last,out,phone.work) && !out.ok);
    assert(!single_json(out,fail_send,nullptr));
    assert(read_trend("daily",day,out,phone.work) && out.ok);
    // All four windows now fall in one bucket. Their combined count is
    // two over the limit. Refuse, then retry at the exact boundary.
    assert(!read_trend("one-ms",last,screen,lcd,nullptr,&cache) && !screen.ok);
    assert(read_trend("normal-limit",last,screen,lcd,nullptr,&cache));
    assert(screen.size==3240 && screen.values[0][3239]==9);
    printf("PASS dense boundary, overflow/retry, exact ties, address chains, %d nested phone reads\n",nested);
}
