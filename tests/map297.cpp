#include "time_axis.hpp"
using hc::axis::LiveAxis;
static inline int offset32(int64_t elapsed,int width,int64_t span) {
    if(uint64_t(elapsed)<=UINT32_MAX/1024 && unsigned(width)<=1024 && uint64_t(span)<=UINT32_MAX)
        return int(uint32_t(elapsed)*uint32_t(width)/uint32_t(span));
    return int(elapsed*width/span);
}

#include <stdio.h>
#include <stdlib.h>

#ifdef HC_BENCH
#include <windows.h>
#endif
#ifdef HC_BENCH
#include <algorithm>
#endif
extern "C" [[gnu::noinline]] int legacy(int64_t a,int w,int64_t s) {return int(a*w/s);}
extern "C" [[gnu::noinline]] int wide(int64_t a,const LiveAxis &axis) {return axis.offset(a);}
static unsigned long long tests;
static void check(int64_t a,const LiveAxis &axis) {
    int x=legacy(a,axis.width,axis.span), y=wide(a,axis), z=offset32(a,axis.width,axis.span);
    if(x!=y || x!=z){printf("mismatch %lld w%d s%lld %d %d %d\n",a,axis.width,axis.span,x,y,z);exit(1);}
    ++tests;
}
static uint32_t rand32=7;
static uint32_t next32() {return rand32=rand32*1664525U+1013904223;}
static void checkspan(int64_t s) {
    const int widths[]={1,707,708,1024,1025};
    for(int w:widths) {
        LiveAxis axis(w,s);
        for(int i=0;i<=w;i++) {
            int64_t transition=(s*i+w-1)/w;
            for(int a=-1;a<=1;a++)check(transition+a,axis);
        }
        check(-s,axis);check(s+123,axis);check(4194303,axis);check(4194304,axis);
        for(int i=0;i<16;i++)check(next32()%s,axis);
    }
}
#ifdef HC_BENCH
static int64_t age[1200];
template<unsigned Mode>
[[gnu::noinline]] static uint32_t run(int w,int64_t s) {
    const LiveAxis axis(w,s);
    uint32_t total=0;
    for(auto a:age) {
        if constexpr(Mode==0)total+=int(a*w/s);
        if constexpr(Mode==1)total+=offset32(a,w,s);
        if constexpr(Mode==2)total+=axis.offset(a);
    }
    return total;
}
#endif
int main(){
    if(LiveAxis(708,0).offset(1)!=0) return 3;
    for(int64_t s=60000;s<=432000000;s+=30000) checkspan(s);
    const int64_t spans[]={INT64_C(2147483647),INT64_C(2147483648),INT64_C(4294967295),INT64_C(4294967296),INT64_C(86400000000)};
    for(auto s:spans) checkspan(s);
    for(int i=0;i<100000;i++){
        int64_t span=1+next32()%432000000;
        LiveAxis axis(int(next32()%4096),span);
        check(next32()%span,axis);check(-int64_t(next32()%span),axis);
    }
    printf("points %llu\n",tests);
    #ifdef HC_BENCH
    auto variants={&run<0>,&run<1>,&run<2>};
    for(int64_t s:{360000,3600000,432000000}) {
        uint64_t times[3][31]={};
        for(int i=0;i<31;i++) {
            for(auto &a:age) a=next32()%s;
            uint32_t sums[3]={};
            for(int j=0;j<3;j++) {
                int k=(i+j)%3;
                auto fn=variants.begin()[k];
                ULONG64 start,stop;
                QueryThreadCycleTime(GetCurrentThread(),&start);
                for(int r=0;r<200;r++){age[0]=r;sums[k]+=fn(708,s);}
                QueryThreadCycleTime(GetCurrentThread(),&stop);
                times[k][i]=stop-start;
            }
            if(sums[0]!=sums[1] || sums[0]!=sums[2]) return 2;
        }
        printf("%lld ms",s);
        for(auto &set:times){std::sort(set,set+31);printf(" %.2f",set[15]/240000.);}
        puts(" cycles/pt old narrow reciprocal");
    }
    #endif
}
