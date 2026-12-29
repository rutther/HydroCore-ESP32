// Windows host stress. Rendezvous after both readers have committed samples.
// The LCD still owns its visible result, and CSV owns a third, frozen image.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "trend_api.hpp"
#include <assert.h>
#include <math.h>
#ifdef NDEBUG
#error This fixture requires assertions to run and synchronize the readers.
#endif
#include <string.h>
using namespace hc;
static constexpr int rounds=512;
static PanelTrend display[2];
static StatisticPage backing[2][StatisticPages::limit];
static Accumulator scan,reference;
static Trend expected;
static WebHistory phone;
static int claims[2];
static HANDLE reached[2],resume[2],go[2],done[2];
static Query panel,remote;
static int writing;
static bool interrupt;
static void wait_event(HANDLE e){assert(WaitForSingleObject(e,30000)==WAIT_OBJECT_0);}
static void signal_event(HANDLE e){assert(SetEvent(e));}
namespace hc {
const Map *lookup(Protocol p) {
    static const Map ec{"EC",0,5,{{"EC","EC","mS/cm"},{"t","t","C"},{"a","a","u"},{"b","b","u"},{"c","c","u"}}};
    return p==Protocol::ec?&ec:nullptr;
}
bool visit(const char *path,Span s,Visit send,void *ctx,Report &r,bool (*)(),TimeIndex *) {
    const int worker=path[0]-'0';
    r.epoch=Journal::epoch();
    int size=int((s.until_ms-s.from_ms)/10000);
    for(int k=0;k<size;k++){
        if(k%19==6)continue;
        for(int j=0;j<3;j++) for(int pass=0;pass<2;pass++){
            Stored v{};
            v.snap.sensor={Protocol::ec,uint8_t(10+j),31,0,3,10};
            v.epoch_ms=s.from_ms+k*10000+(pass?100:9999);
            v.record_check=++r.records;
            auto &w=v.snap.window;
            w.good=pass+1;
            for(int f=0;f<5;f++){
                float x=float((s.from_ms/10000+23*j+7*f+k+pass)%137);
                w.sum[f]=x*w.good;w.last[f]=x;w.low[f]=x-2;w.high[f]=x+7;
            }
            if(!send(v,ctx))return false;
            if(worker<2 && r.records==6) {
                signal_event(reached[worker]);wait_event(resume[worker]);
                if(!worker && interrupt)return false;
            }
        }
    }
    return true;
}
}
static DWORD WINAPI run(void *context) {
    int id=*static_cast<int *>(context);
    for(int i=0;i<rounds;i++){
        wait_event(go[id]);
        if(id)assert(read_trend("1",remote,phone.result,phone.work));
        else{
            auto &t=display[writing];
            const int before=claims[writing];
            auto reserve=[](int n){assert(n==claims[writing]);++claims[writing];return &backing[writing][n];};
            auto release=[](StatisticPage *p){
                assert(claims[writing]>0 && p==&backing[writing][--claims[writing]]);
                memset(p,0xa5,sizeof(*p));
            };
            assert(t.load("0",panel,scan,nullptr,reserve,release)==!interrupt);
            if(interrupt)assert(claims[writing]==before && !t.alternatives);
            else assert(t.alternatives);
            assert(t.ok==!interrupt);
        }
        signal_event(done[id]);
    }
    return 0;
}
static Query make(int i,int n,int count) {
    Query q{};
    q.ticket=i+1;q.n=n;q.step=10000;
    q.range.from_ms=1766361600000LL+i*10000LL;
    q.range.until_ms=q.range.from_ms+count*q.step;
    for(int a=0;a<n;a++){
        int z=(a+i)%15;
        q.keys[a]={uint8_t(10+z/5),Protocol::ec,uint8_t(z%5)};
    }
    q.mode=Statistic(i%4);return q;
}
static float copy[max_lines*bins],frozen[max_lines*bins];
static float reduced[max_lines*bins];
static char json[65536],mirror[65536];
static bool collect(const char *s,size_t n,void *ctx){
    auto &i=*static_cast<size_t *>(ctx);
    assert(i+n<sizeof(json));memcpy(json+i,s,n);i+=n;return true;
}
int main(){
    int idx[]={0,1};
    HANDLE *events[]={go,done,reached,resume};
    HANDLE task[2];
    for(int id:idx){
        for(auto set:events){
            set[id]=CreateEventW(nullptr,FALSE,FALSE,nullptr);assert(set[id]);
        }
        task[id]=CreateThread(nullptr,0,run,&idx[id],0,nullptr);assert(task[id]);
    }
    Query shown=make(0,15,1080);
    assert(read_trend("2",shown,display[0],scan,nullptr,display[0].cache(shown,[](int){assert(false);return &backing[0][0];})));
    int viewing=0,aborted=0,reused=0,owner=-1;
    size_t bytes=0;
    Span original{};
    const int lengths[]={1095,1440,1080,360,1081,4320,1079,4319,1080,1,1081,1441,719};
    ChartCapture cropped{};

    ChartCapture snapshot{};snapshot.values=copy;snapshot.capacity=max_lines*bins;
    for(int i=0;i<rounds;i++) {
        auto &v=display[viewing];
        if(owner<0){
            ChartRequest req{&v,unsigned(i+1),Contents::summary,10,{}};
            for(int k=0;k<10;k++)req.series[k]=(k+3*i)%shown.n;
            assert(snapshot.freeze(req));
            assert(ChartCapture::snapshot(req,[&](size_t n){
                cropped.values=reduced;cropped.capacity=n;return &cropped;
            }));
            bytes=ChartCapture::samples(req)*sizeof(float);
            for(int k=0;k<10;k++)memcpy(frozen+k*v.size,v.values[req.series[k]],v.size*sizeof(float));
            assert(!memcmp(frozen,copy,bytes));
            owner=viewing;original=shown.range;
        }
        writing=1-viewing;
        panel=make(i+1,10+i%6,lengths[i%13]);remote=make(i+901,1,lengths[(i+3)%13]);
        interrupt=i%17==8;
        for(int id:idx)signal_event(go[id]);
        for(int id:idx)wait_event(reached[id]);
        assert(phone.result.stats[0].count==3);
        for(int k=0;k<panel.n;k++)assert(display[writing].stats[k].count==3);
        for(int m=0;m<4;m++){
            if(m==2)for(int id:idx)signal_event(resume[id]);
            shown.mode=Statistic((i+m)%4);
            if(m==1)assert(v.query.mode!=shown.mode);
            assert(v.select(shown.mode));
            assert(read_trend("2",shown,expected,reference));
            for(int line=0;line<shown.n;line++){
                assert(!memcmp(v.values[line],expected.values[line],sizeof(float)*expected.size));
                assert(v.low[line]==expected.low[line] && v.high[line]==expected.high[line]);
            }
        }
        for(int id:idx)wait_event(done[id]);
        assert(snapshot.valid(original) && !memcmp(frozen,snapshot.values,bytes));
        assert(cropped.valid(original) && cropped.capacity<=bytes/sizeof(float));
        for(int z=0;z<cropped.n;z++)for(int k=0;k<cropped.size;k++){
            float a=cropped.reading(z,k),b=frozen[z*cropped.size+k];
            assert((isnan(a) && isnan(b)) || memcmp(&a,&b,sizeof a)==0);
        }
        if(owner==writing && !interrupt){++reused;owner=-1;}
        assert(read_trend("2",remote,expected,reference));
        assert(!memcmp(phone.result.values[0],expected.values[0],sizeof(float)*expected.size));
        size_t count=0;assert(single_json(phone.result,collect,&count));assert(count>100);
        memcpy(mirror,json,count);
        size_t second=0;assert(single_json(expected,collect,&second));
        assert(count==second && !memcmp(mirror,json,count));
        if(i<4)assert(!claims[0] && !claims[1]);
        if(interrupt)++aborted;else{viewing=writing;shown=panel;}
    }
    for(int id:idx){
        wait_event(task[id]);CloseHandle(task[id]);
        for(auto set:events)CloseHandle(set[id]);
        assert(claims[id]==StatisticPages::limit);
    }
    assert(reused==(rounds-aborted)/2);
    printf("PASS %d overlaps, %d cancellations, %d LCD modes, %d page reservations, %d owner reuses\n",rounds,aborted,4*rounds,claims[0]+claims[1],reused);
}
