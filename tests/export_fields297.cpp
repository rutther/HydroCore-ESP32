// Independent export checks. The archive writer may outlive its source view.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "trend.hpp"
#include "catalog.hpp"
#ifdef NDEBUG
#error "This test requires active assertions"
#endif
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
using namespace hc;
static Trend t;
static ChartCapture cap;
static float mem[43202];
static CopyControl ctl;
static HANDLE start,done;
static size_t allocated;
static int visits,stop;
static Catalog book;
static uint8_t raw[658];
static void build(int count) {
    memset(raw,0,sizeof(raw));memcpy(raw,"HC7M\1",5);raw[5]=count;
    for(int i=0;i<count;++i) {
        InstrumentImage v{};
        v.code=63-i;v.fc=3;v.order=1;v.count=1;
        strcpy(v.model,i?"M2":"M1");strcpy(v.name,"温度");strcpy(v.vendor,"V");
        auto &f=v.fields[0];float scale=1;memcpy(f.scale,&scale,4);
        strcpy(f.key,"ABCDEFGHIJKLMNOP");strcpy(f.title,"温度温度温");strcpy(f.unit,"℃℃℃℃");
        memcpy(raw+8+i*sizeof(v),&v,sizeof(v));
    }
    int len=8+323*count;
    uint32_t tail=checksum(raw,len);memcpy(raw+len,&tail,4);
}
static DWORD WINAPI overwrite(void *) {
    assert(WaitForSingleObject(start,30000)==WAIT_OBJECT_0);
    memset(&t,0,sizeof t);build(2);
    assert(book.append(raw,658)==CatalogResult::additions);
    assert(SetEvent(done));
    return 0;
}
static bool during(){
    if(++visits==23 && start) {
        assert(SetEvent(start));assert(WaitForSingleObject(done,30000)==WAIT_OBJECT_0);
    }
    if(visits==stop) return ctl.claim(CopyControl::stop);
    return false;
}
static ChartCapture *allocate(size_t n) {
    allocated=n;assert(n<=43200);
    mem[0]=12;mem[n+1]=13;
    cap.values=n?mem+1:nullptr;cap.capacity=n;
    return &cap;
}
static bool freeze(ChartRequest r){
#ifdef REFERENCE
    return allocate(ChartCapture::samples(r))->freeze(r);
#else
    return ChartCapture::snapshot(r,allocate);
#endif
}
static constexpr int64_t utc=1699999999123;
static ChartRequest prepare(Contents mode,Statistic op,int n,int pitch) {
    memset(&t,0,sizeof t);
    t.ok=true;t.size=n;t.query.n=15;t.report.epoch=Journal::epoch();t.query.mode=op;t.values.stride=pitch;
    t.query.step=(n==1095?day_ms:n==4320?hour_ms:10000);t.query.range={utc,utc+t.query.step*n-1};
    ChartRequest req{&t,99,mode,10,{14,13,10,9,7,5,3,2,1,0}};
    Key keys[]={{247,Protocol(63),0},{247,Protocol::ec,1},{247,Protocol::ph,1},{247,Protocol::ec,2},{246,Protocol::ph,1},{245,Protocol::ph,1},{245,Protocol::ec,0},{244,Protocol::corrosion,0},{244,Protocol::corrosion,1},{243,Protocol::ph,1}};
    for(int i=0;i<10;i++) {
        int z=req.series[i];auto &s=t.stats[z];t.query.keys[z]=keys[i];
        s.count=i==9?0:3;s.sum=i==0?-DBL_MAX:i==1?DBL_MIN:i==2?-0.0:i;
        s.minimum=-FLT_MAX;s.maximum=FLT_MAX;s.last=-0.0f;
        for(int j=0;j<n;j++)t.values[z][j]=NAN;
        if(i<9) {
            const float x[]={-FLT_MAX,FLT_MAX,-0.f,0.f,FLT_TRUE_MIN,-FLT_TRUE_MIN,FLT_MIN,1.0f,0.0001f};
            t.values[z][(i*43)%n]=x[i];if(i==1)t.values[z][n-1]=x[i];
        }
    }
    return req;
}
static unsigned queries,fail_on;
static CopySpace fault;
static CopySpace space() {
    return ++queries==fail_on ? fault : CopySpace::ready;
}
static CopyStatus send(unsigned id,uint32_t limit=1000000,int cease=0) {
    ctl.reset();visits=0;stop=cease;queries=0;
    auto s=copy_csv(".",cap.range,id,fail_on?space:nullptr,limit,&ctl,during,&cap);
    assert(mem[0]==12 && mem[allocated+1]==13);
    printf("%08X %d %d %u %llu %zu %d\n",id,int(s.state),int(s.content),s.parts,(unsigned long long)s.rows,allocated,visits);
    return s;
}
static void pressure() {
    // Summary/last, 1570 rows. Exercise one file and a partial set of volumes.
    for(int reason=0;reason<2;++reason){
        fault=reason?CopySpace::low:CopySpace::unknown;
        const unsigned probes[]={1,2,3,16};
        for(unsigned attempt : probes) {
            fail_on=attempt;
            auto s=send(20,attempt==2?2000:100);
            assert(queries==attempt && s.state==(reason?FileState::low_space:FileState::space_unknown));
            assert(!s.name[0] && !s.parts && !s.rows && !s.residue && !ctl.claim(CopyControl::stop));
            assert(GetFileAttributesA("00000014.TMP")==INVALID_FILE_ATTRIBUTES);
            assert(GetFileAttributesA("00000014.CSV")==INVALID_FILE_ATTRIBUTES);
            assert(GetFileAttributesA("00000014")==INVALID_FILE_ATTRIBUTES);
            if(attempt==2) assert(visits>200 && visits<1570);
            if(attempt==16) assert(visits>=1500);
        }
    }
    fail_on=0;
    puts("PASS capacity unavailable / low, initial / 64 KiB / volumes 3 and 16");
}
static void selected() {
    static Journal log;
    static Accumulator work;
    for(int i=0;i<3;i++){
        Snapshot x{};x.sensor={i==1?Protocol::ec:Protocol::ph,77,1,0,3,10};
        x.end_ms=20000+i*10000;x.window.start_ms=x.end_ms-10000;
        x.window.good=1;x.window.low[0]=x.window.high[0]=x.window.last[0]=x.window.sum[0]=i+1;
        assert(log.append(".",42,x,utc+i*10000,TimeBasis::network));
    }
    Query q{};q.n=2;q.range={utc,utc+30000};q.step=10000;
    q.keys[0]={77,Protocol::ec,0};q.keys[1]={77,Protocol::ph,0};
    assert(read_trend(".",q,t,work));assert(t.stats[0].count==1 && t.stats[1].count==2);
    for(int i=0;i<3;i++) {
        auto what=i==0?Contents::summary:i==1?Contents::period:Contents::selected;
        ChartRequest r{&t,123,what,2,{1,0}};
        assert(freeze(r));assert(send(100+i).state==FileState::done);
    }
    ++cap.source[0].sequence;
    auto mismatch=send(103);assert(mismatch.empty && mismatch.state==FileState::failed && !mismatch.residue);
    --cap.source[0].sequence;
    Journal::discontinuity();assert(send(104).state==FileState::read_failed);
}
int main(){
    setbuf(stdout,nullptr);printf("size %zu\n",sizeof(ChartCapture));
    build(1);assert(book.load(raw,335));catalog=&book;
    start=CreateEventW(nullptr,FALSE,FALSE,nullptr);done=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE th=CreateThread(nullptr,0,overwrite,nullptr,0,nullptr);assert(th);
    assert(freeze(prepare(Contents::summary,Statistic::mean,4320,4320)));assert(send(1,4001).rows==43200);
    assert(WaitForSingleObject(th,30000)==WAIT_OBJECT_0);
    CloseHandle(th);CloseHandle(start);CloseHandle(done);start=done=nullptr;
    for(int op=0;op<4;op++){
        assert(freeze(prepare(Contents::period,Statistic(op),1095,1095)));assert(allocated==0);
        memset(&t,0,sizeof t);assert(send(op+2).rows==10);
        assert(freeze(prepare(Contents::summary,Statistic(op),157,0)));
        memset(&t,0,sizeof t);assert(send(op+10).rows==1570);
    }
    pressure();
    int cancels[]={1,10,11,103,1570};for(int n:cancels){
        auto s=send(20,100,n);assert(s.state==FileState::cancelled && !s.parts && !s.rows && !s.residue);
    }
    assert(send(20,100).rows==1570 && !ctl.claim(CopyControl::stop));
    assert(freeze(prepare(Contents::period,Statistic::mean,1095,1095)));
    auto status=send(21,10,10);assert(status.state==FileState::cancelled && !status.residue);
    assert(send(21,10).rows==10);
    selected();puts("PASS");
}
