// Host only. Run via tools/test_chart_server.py in a new empty temporary directory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#if __has_include(<new>)
#include <new>
#else
inline void *operator new(size_t,void *p) noexcept {return p;}
#endif
#include "inspection.hpp"
#include "trend_api.hpp"
#include "radio_session.hpp"
#include "download.hpp"
#include "segment_lock.hpp"
using namespace hc;
static bool sd_fault;
extern "C" uint32_t hc_sd_failure(){return sd_fault;}
extern "C" void hc_sd_abort(){sd_fault=true;}
static bool held, disk;
static int reads, cost=1;
static int64_t now;
static void (*hook)(const char*,int);
static void eventAt(const char *k,int n=0){if(hook)hook(k,n);}
struct Monitor {
    int prior=reads;
    Monitor(){assert(!disk);disk=true;}
    ~Monitor(){disk=false;if(reads!=prior)eventAt("read",reads);}
};
static size_t tracked(void *p,size_t n,size_t count,FILE *f){
    if(n*count>sizeof(Entry)){++reads;now+=cost;if(!disk)eventAt("sealed",reads);}
    return fread(p,n,count,f);
}
#define SegmentLock Monitor
#define fread tracked
#include "archive.cpp"
#undef fread
#undef SegmentLock

using esp_err_t=int;using QueueHandle_t=int;
constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_NOT_FOUND=404,HTTPD_403_FORBIDDEN=403,
  HTTPD_400_BAD_REQUEST=400,HTTPD_500_INTERNAL_SERVER_ERROR=500;
constexpr int guard=1,portMAX_DELAY=-1,pdTRUE=1,MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
#define ESP_LOGW(...) ((void)0)
#define BSP_SD_MOUNT_POINT "."
static Display display{};
static struct {Display &screen(){return display;}} backend,*app=&backend;
static Health metrics{};
static Network net{};
static Downloads downloads;
struct Meter {void measure(){}};
static struct {Meter live,download;} stacks;
struct SampleOnExit{Meter &m;~SampleOnExit(){m.measure();}};
static int64_t millis(){return now;}
static void vTaskDelay(int n){now+=n;}
static void vTaskDelete(void*){}
static void* heap_caps_malloc(size_t n,int){return malloc(n);}
[[maybe_unused]] static void heap_caps_free(void *p){free(p);}
#include "psram.hpp"
static void xSemaphoreTake(int,int){assert(!held&&!disk);held=true;}
static void releaseGuard(const char *fn){assert(held);held=false;eventAt(fn);}
#define xSemaphoreGive(g) releaseGuard(__func__)
struct httpd_req_t {
    const char *auth="Bearer ok",*cookie=nullptr,*flag="1",*query="address=9&protocol=2&metric=temperature&hours=2";
    int handle=1,status=200,chunks=0,spaces=0,end=0,closed=0,completed=0,fail=0;
    bool noStore=false;
    const char *err="";
};
static httpd_req_t *active;
static char body[120000];
static size_t bytes;
static int put(char *out,size_t n,const char *s){
    if(!s)return ESP_ERR_NOT_FOUND;
    return snprintf(out,n,"%s",s)<int(n)?ESP_OK:ESP_FAIL;
}
static int httpd_req_get_hdr_value_str(httpd_req_t*r,const char*k,char*b,size_t n){
    return put(b,n,!strcmp(k,"Authorization")?r->auth:!strcmp(k,"Cookie")?r->cookie:r->flag);
}
static int httpd_req_get_url_query_str(httpd_req_t*r,char*b,size_t n){return put(b,n,r->query);}
static size_t httpd_req_get_url_query_len(httpd_req_t*r){return strlen(r->query);}
static int httpd_query_key_value(const char*q,const char*k,char*b,size_t n){
    for(size_t len=strlen(k);*q;){
        size_t l=strcspn(q,"&");
        if(l>len && q[len]=='=' && !memcmp(q,k,len)){
            size_t z=l-len-1;if(z>=n)return ESP_FAIL;
            memcpy(b,q+len+1,z);b[z]=0;return ESP_OK;
        }
        q+=l;if(*q)++q;
    }
    return ESP_ERR_NOT_FOUND;
}
static void outside(){assert(!held&&!disk);}
static void httpd_resp_set_type(httpd_req_t*,const char*){outside();}
static void httpd_resp_set_hdr(httpd_req_t*r,const char*k,const char*v){
    outside();if(!strcmp(k,"Cache-Control"))r->noStore=!strcmp(v,"no-store");
}
static void httpd_resp_set_status(httpd_req_t*r,const char*s){outside();r->status=atoi(s);}
static int httpd_resp_send_err(httpd_req_t*r,int st,const char*s){outside();r->status=st;r->err=s;return ESP_OK;}
static int httpd_resp_sendstr(httpd_req_t*r,const char*s){
    outside();eventAt("sendstr");if(r->fail)return ESP_FAIL;
    if(r==active){bytes=strlen(s);assert(bytes<sizeof body);memcpy(body,s,bytes+1);}return ESP_OK;
}
static int httpd_resp_send_chunk(httpd_req_t*r,const char*p,size_t n){
    outside();assert(r==active);
    if(!n){eventAt("end");if(r->fail==-1)return ESP_FAIL;++r->end;return ESP_OK;}
    if(n==1&&*p==' '){eventAt("space",++r->spaces);if(r->fail==-2)return ESP_FAIL;}
    else {eventAt("data",r->chunks+1);if(r->fail==r->chunks+1)return ESP_FAIL;++r->chunks;}
    assert(bytes+n<sizeof body);memcpy(body+bytes,p,n);bytes+=n;body[bytes]=0;return ESP_OK;
}
static int httpd_req_to_sockfd(httpd_req_t*){return 9;}
static int httpd_req_async_handler_begin(httpd_req_t*r,httpd_req_t**out){*out=r;return ESP_OK;}
static int httpd_req_async_handler_complete(httpd_req_t*r){outside();++r->completed;return ESP_OK;}
static bool peerGone;
static int peek(int,char*,int,int){outside();errno=EAGAIN;return peerGone?0:-1;}
static int closeMock(int,int){outside();assert(!active->completed);++active->closed;return 0;}
static void httpd_sess_trigger_close(int,int){assert(false);}
#define MSG_PEEK 1
#define MSG_DONTWAIT 2
#define SHUT_RDWR 2
#define recv peek
#define shutdown closeMock
struct RemoteJob;
static bool xQueueSend(int,RemoteJob*,int);
static bool xQueueReceive(int,RemoteJob*,int);
static ReadHealth fault=ReadHealth::ready;
#define read_health() fault
#include "handlers.inc"
#undef read_health
static RemoteJob queued;
static bool pending;
static bool xQueueSend(int,RemoteJob*j,int){assert(!pending);queued=*j;pending=true;return true;}
static bool xQueueReceive(int,RemoteJob*j,int){if(!pending)return false;*j=queued;pending=false;return true;}

static constexpr int64_t base=1766400000000LL;
static void resume_request(httpd_req_t &r){
    outside();assert(!pending&&!streaming);
    active=&r;hook=nullptr;now=reads=bytes=0;body[0]=0;cost=1;peerGone=false;
}
static void reset(httpd_req_t &r){
    resume_request(r);
    net={};net.sharing=net.synced=true;strcpy(net.token,"ok");net.utc_ms=base+7200000;
    share_tag=0x0123456789abcdefULL;
    display.storage=true;display.config_fault=false;display.chart_revision=0;
    display.config=defaults();display.config.sensors[0]={Protocol::ph,9,3,0,10,10};
    downloads={};
}
static void fixture(){
    FILE*f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
    for(int i=0;i<720;++i){
        Stored w{};auto &s=w.snap;w.session=7;w.epoch_ms=base+(i+1)*10000LL;w.basis=TimeBasis::network;
        s.sensor={Protocol::ph,9,2,0,10,10};s.end_ms=w.epoch_ms-base;s.window.start_ms=s.end_ms-10000;
        Sample v{};v.status=Status::valid;v.values[1]=18.234567f+.01f*float(i%7);s.window.add(v,2);
        auto e=encode_entry(w);Stored check{};assert(decode_entry(e,check)&&fwrite(&e,sizeof e,1,f)==1);
    }
    assert(!fclose(f));
}
static void runJob(httpd_req_t&r,bool file=false){
    assert(async_http(&r,file)==ESP_OK && pending && streaming);
    eventAt("queued");serve_files(nullptr);
    outside();assert(!pending&&!streaming&&!waiting_chart&&r.completed==1);
}
static void minimal(){
    ReadHealth errors[]={ReadHealth::recovering,ReadHealth::unresolved};
    for(auto problem:errors){
        fault=problem;
        httpd_req_t s{};reset(s);
        assert(live_http(&s)==ESP_OK && strstr(body,"\"ready\":false") &&
               strstr(body,problem==ReadHealth::recovering?"\"reader\":1":"\"reader\":2"));
        httpd_req_t file{};reset(file);file.query="watch=1&job=0000000000000001";
        runJob(file,true);
        assert(file.status==503&&!reads&&!file.end&&downloads.find(1).state==
               (problem==ReadHealth::recovering?Delivery::recovering:Delivery::service));
        httpd_req_t chart{};reset(chart);runJob(chart);assert(chart.status==503&&!reads);
        fault=ReadHealth::ready;
    }
    httpd_req_t s{};reset(s);display.chart_revision=net.generation=UINT32_MAX;
    assert(chart_state_http(&s)==ESP_OK && s.noStore);
    assert(!strcmp(body,"{\"epoch\":0,\"revision\":4294967295,\"session\":4294967295,\"ready\":true}"));
    assert(live_http(&s)==ESP_OK && strstr(body,"\"revision\":4294967295,\"session\":4294967295,\"ready\":true"));
    httpd_req_t bad{};reset(bad);bad.auth=nullptr;bad.cookie="hc7b=ok";
    assert(chart_state_http(&bad)==ESP_OK&&bad.status==403);
    httpd_req_t before{};reset(before);runJob(before);
    assert(before.end==1&&before.chunks>=3&&strstr(body,"\"samples\":720"));
    int total=reads;assert(total>2);
    httpd_req_t a{};reset(a);
    hook=[](const char*k,int n){if(!strcmp(k,"read")&&n==2)++display.chart_revision;};
    runJob(a);assert(reads<total&&!a.end&&!bytes&&a.status>=400);
    httpd_req_t b{};reset(b);cost=10000;
    hook=[](const char*k,int n){if(!strcmp(k,"read")&&n==2)display.config_fault=true;};
    runJob(b);assert(reads<total&&b.spaces==1&&!b.end&&!b.chunks&&b.closed);
    httpd_req_t c{};reset(c);
    hook=[](const char*k,int n){if(!strcmp(k,"data")&&n==2)++display.chart_revision;};
    runJob(c);assert(!c.end&&c.chunks==2&&c.closed);
    httpd_req_t ok{};reset(ok);runJob(ok);assert(ok.end==1&&!ok.closed&&ok.chunks==before.chunks);
    httpd_req_t csvReq{};reset(csvReq);csvReq.query="watch=1&job=0000000000000001";runJob(csvReq,true);
    assert(csvReq.end==1);httpd_req_t receipt{};active=&receipt;receipt.query="job=0000000000000001";
    assert(download_http(&receipt)==ESP_OK && strstr(body,"\"state\":\"sent\",\"windows\":720"));
    printf("PASS minimal full_reads=%d chunks=%d early=%d slow_spaces=%d retry=%d\n",total,ok.chunks,a.status,b.spaces,ok.end);
}
static void csv_sources(){
    FILE*f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
    Entry prev{};
    for(int i=0;i<2;i++){
        Stored w{};auto &s=w.snap;w.session=7;w.epoch_ms=base+10000;w.basis=TimeBasis::network;
        s.sensor={i?Protocol::ph:Protocol::ec,9,uint8_t(i?2:4),0,10,10};s.end_ms=10000;
        Sample v{};v.status=Status::valid;v.values[1]=v.values[2]=25.f;s.window.add(v,s.sensor.selected);
        auto e=encode_entry(w);Stored check{};assert(decode_entry(e,check)&&fwrite(&e,sizeof e,1,f)==1);
        if(i) assert(memcmp(&prev,&e,sizeof e));
        prev=e;
    }
    assert(!fclose(f));
    httpd_req_t old{};reset(old);old.query="from=&to=";runJob(old,true);
    assert(old.end==1 && strstr(body,",temperature,") && !strstr(body,"protocol_id"));
    const char *first=strstr(body,"\r\n")+2,*next=strstr(first,"\r\n")+2;
    assert(next>first && strlen(next)==size_t(next-first) && !memcmp(first,next,next-first));
    printf("REPRO distinct EC/pH records collapse to the same %u-byte legacy row\n",unsigned(next-first));
    char classic[512];assert(bytes<sizeof classic);strcpy(classic,body);
    httpd_req_t explicitOld{};reset(explicitOld);explicitOld.query="format=1";runJob(explicitOld,true);
    assert(explicitOld.end==1 && !strcmp(body,classic));
    httpd_req_t current{};reset(current);
    current.query="format=2&from=&to=&source=00000000000000000123456789abcdef&watch=1&job=0000000000000002";runJob(current,true);
    assert(current.end==1 && strstr(body,",protocol_id,model_stamp,row_kind\r\n"));
    assert(strstr(body,",network,1,,measurement\r\n") && strstr(body,",network,2,,measurement\r\n"));
    auto copy=copy_csv(".",{},8842);
    assert(copy.state==FileState::done && copy.rows==2);
    f=fopen(copy.name,"rb");char local[512]{};
    assert(f && fread(local,1,sizeof local,f)==bytes && !fclose(f) && !strcmp(local,body));
    puts("PASS EC/pH source columns, byte parity with local copy and legacy HTTP compatibility");
}
static void csv_models(){
    const Catalog *saved=catalog;
    static Catalog variants[2];
    constexpr auto protocol=Protocol(63);
    uint32_t stamps[2]{};
    char prior[512]{};
    for(int i=0;i<2;i++){
        uint8_t data[335]{};memcpy(data,"HC7M\1",5);data[5]=1;
        auto b=data+8;b[0]=63;b[1]=3;b[3]=2;
        memcpy(b+6,"Acme",4);memcpy(b+43,"Meter",5);b[48]=uint8_t('A'+i);memcpy(b+80,"Probe",5);
        for(int k=0;k<2;k++){
            auto p=b+99+56*k;p[0]=uint8_t(k);float scale=1;
            memcpy(p+2,&scale,4);strcpy((char*)p+10,k?"warning_nonzero":"warning");
            strcpy((char*)p+27,k?"Event":"Alarm");
        }
        auto sum=checksum(data,331);memcpy(data+331,&sum,4);
        assert(variants[i].load(data,sizeof data));catalog=&variants[i];
        stamps[i]=model_stamp(protocol);assert(stamps[i]);
        Stored w{};auto &s=w.snap;w.session=1;w.basis=TimeBasis::network;w.epoch_ms=base+10000;
        s.sensor={protocol,9,3,0,10,10};s.end_ms=10000;
        Sample v{};v.status=Status::valid;v.values[0]=v.values[1]=1;s.window.add(v,3);
        FILE*f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
        auto e=encode_entry(w);Stored decoded{};assert(decode_entry(e,decoded)&&fwrite(&e,sizeof e,1,f)==1&&!fclose(f));
        httpd_req_t old{};reset(old);old.query="format=1";runJob(old,true);
        assert(old.end==1 && bytes<sizeof prior && strstr(body,",warning,") && strstr(body,",warning_nonzero,"));
        if(i) assert(!strcmp(prior,body));else strcpy(prior,body);
        httpd_req_t current{};reset(current);current.query="format=2";runJob(current,true);
        char suffix[64];snprintf(suffix,sizeof suffix,",63,M%08lX,measurement\r\n",(unsigned long)stamps[i]);
        auto hit=strstr(body,suffix);assert(current.end==1 && hit && strstr(hit+1,suffix) && !strstr(body,",alarm\r\n"));
        auto copy=copy_csv(".",{},8843+i,nullptr,2);
        assert(copy.state==FileState::done && copy.rows==2);
        f=fopen(copy.name,"rb");char local[512]{};
        assert(f && fread(local,1,sizeof local,f)==bytes && !fclose(f) && !strcmp(local,body));
    }
    catalog=saved;
    assert(stamps[0]!=stamps[1]);
    printf("PASS model 63 same legacy rows, stamps M%08X and M%08X, warning keys classified by row origin\n",stamps[0],stamps[1]);
}
static void live_recovery(){
    Journal log;Recorder r;
    auto check=[](Media state,const char *value,bool backlog=true) {
        httpd_req_t req{};reset(req);
        display.medium=state;display.storage=readable(state);
        display.backlogged=backlog;display.queued=backlog?1:0;
        char match[80];snprintf(match,sizeof match,"\"recording\":\"%s\"",value);
        assert(live_http(&req)==ESP_OK && strstr(body,match));
        assert(strstr(body,backlog?"\"queued\":1":"\"queued\":0"));
        assert(strstr(body,backlog?"\"backlogged\":true":"\"backlogged\":false"));
        assert(display.local_copy_ready()==!backlog);
    };
    assert(log.capacity(r,0,true,export_floor));
    r.attempted(1,AppendResult::not_started);check(r.state(),"failed");
    assert(log.capacity(r,60001,true,0));check(r.state(),"full");
    assert(log.capacity(r,120001,false,0));check(r.state(),"offline");
    assert(log.capacity(r,180001,true,export_floor));check(r.state(),"failed");
    r.attempted(180002,AppendResult::confirmed);check(r.state(),"ok");
    check(r.state(),"ok",false);
    display.queued=1;assert(display.local_copy_ready());display.queued=0;
    httpd_req_t file{};reset(file);
    file.query="from=2040-01-01&watch=1&job=000000000000000b";
    display.backlogged=true;
    assert(async_http(&file,true)==ESP_OK && pending);
    display.backlogged=false;
    serve_files(nullptr);
    auto receipt=downloads.find(11);
    assert(file.end && receipt.state==Delivery::sent && receipt.pending && !receipt.lines);
    httpd_req_t status{};active=&status;status.query="job=000000000000000b";
    assert(download_http(&status)==ESP_OK && strstr(body,"\"pending\":true"));
    puts("PASS live recording failed/full/offline/failed/ok pending/ok drained");
}
static void csv_click(){
    fixture();
    httpd_req_t before{};reset(before);
    assert(live_http(&before)==ESP_OK);
    auto epoch=Journal::epoch();
    Journal::discontinuity();
    assert(epoch!=Journal::epoch());
    httpd_req_t stale{};reset(stale);
    stale.query="format=2&from=&to=&source=00000000000000000123456789abcdef&watch=1&job=0000000000000003";
    runJob(stale,true);
    printf("old click: epoch %u -> %u, reads=%d, completed CSV=%d\n",epoch,Journal::epoch(),reads,stale.end);
    assert(stale.status==409 && !stale.end && !reads && !stale.chunks && downloads.find(3).state==Delivery::changed);
    httpd_req_t receipt{};active=&receipt;receipt.query="job=0000000000000003";
    assert(download_http(&receipt)==ESP_OK && strstr(body,"\"state\":\"changed\""));
    httpd_req_t session{};reset(session);net.generation=1;
    session.query="format=2&source=00000000000000010123456789abcdef&watch=1&job=0000000000000004";
    runJob(session,true);assert(!reads && session.status==409 && downloads.find(4).state==Delivery::reshared);
    httpd_req_t next{};reset(next);
    next.query="format=2&source=00000000000000010123456789abcdef&watch=1&job=0000000000000005";
    hook=[](const char*k,int){if(!strcmp(k,"queued"))Journal::discontinuity();};
    runJob(next,true);assert(!reads && !next.end && downloads.find(5).state==Delivery::changed);
    httpd_req_t late{};reset(late);
    late.query="format=2&source=00000000000000020123456789abcdef&watch=1&job=0000000000000006";
    hook=[](const char*k,int n){if(!strcmp(k,"read") && n==2)Journal::discontinuity();};
    runJob(late,true);assert(reads==2 && !late.end && downloads.find(6).state==Delivery::changed);
    httpd_req_t ok{};reset(ok);
    ok.query="format=2&source=00000000000000030123456789abcdef&watch=1&job=0000000000000007";
    runJob(ok,true);assert(ok.end && downloads.find(7).state==Delivery::sent && downloads.find(7).lines==720);
    puts("PASS stale click, changed session, queue, block two, retry 720 rows");
    httpd_req_t edge{};resume_request(edge);
    edge.query="format=2&source=00000000000000030123456789abcdef&watch=1&job=0000000000000008";
    hook=[](const char*k,int){if(!strcmp(k,"end"))Journal::discontinuity();};
    runJob(edge,true);
    printf("terminal change: end=%d sent=%d\n",edge.end,int(downloads.find(8).state==Delivery::sent));
    assert(edge.end && downloads.find(8).state==Delivery::sent && downloads.find(8).lines==720);
    httpd_req_t fail{};resume_request(fail);
    fail.query="format=2&source=00000000000000040123456789abcdef&watch=1&job=0000000000000009";fail.fail=-1;
    runJob(fail,true);assert(fail.closed && !fail.end && downloads.find(9).state==Delivery::failed);
    httpd_req_t retry{};resume_request(retry);
    retry.query="format=2&source=00000000000000040123456789abcdef&watch=1&job=000000000000000a";
    runJob(retry,true);assert(retry.end && downloads.find(10).state==Delivery::sent);
    assert(downloads.find(7).state==Delivery::sent && downloads.find(9).state==Delivery::failed);
    httpd_req_t reboot{};resume_request(reboot);share_tag=0x0123456789abcdeeULL;
    reboot.query="format=2&source=00000000000000040123456789abcdef&watch=1&job=000000000000000b";
    runJob(reboot,true);assert(reboot.status==409 && !reads && downloads.find(11).state==Delivery::reshared);
    assert(live_http(&reboot)==ESP_OK && strstr(body,"\"share\":\"0123456789abcdee\""));
    puts("PASS different share after simulated reboot with identical numeric counters");
}
static void browser_file(){
    FILE*f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
    for(int i=0;i<24;i++){
        Stored w{};auto &s=w.snap;w.session=7;w.epoch_ms=base+(i+1)*10000LL;w.basis=TimeBasis::network;
        s.sensor={Protocol::ph,9,7,0,10,10};s.end_ms=w.epoch_ms-base;s.window.start_ms=s.end_ms-10000;
        Sample v{};v.status=Status::valid;v.values[0]=7.35f;v.values[1]=18.f+.25f*float(i);v.values[2]=12.f;
        s.window.add(v,7);
        auto e=encode_entry(w);Stored check{};assert(decode_entry(e,check)&&fwrite(&e,sizeof e,1,f)==1);
    }
    assert(!fclose(f));
    for(unsigned version=1;version<=2;version++){
        httpd_req_t d{};reset(d);d.query=version==2?"format=2":"format=1";runJob(d,true);
        assert(d.end);
        f=fopen(version==2?"browser2.csv":"browser1.csv","wb");
        assert(f && fwrite(body,1,bytes,f)==bytes && !fclose(f));
    }
    // UTC+8 March 1: include precisely midnight and the last millisecond,
    // exclude both neighbors. Run the actual URL and HTTP job as well.
    int64_t midnight=0;assert(date_utc("2028-03-01",midnight));midnight-=8*3600000LL;
    f=fopen("HC7LOG/00000001.HC7","wb");assert(f);
    for(int i=0;i<26;i++){
        Stored w{};auto &s=w.snap;w.session=8;w.basis=TimeBasis::network;
        w.epoch_ms=midnight+(i==0?-1:i==25?86400000:i==24?86399999:(i-1)*10000);
        s.sensor={Protocol::ph,9,7,0,10,10};s.end_ms=(i+1)*10000LL;s.window.start_ms=s.end_ms-10000;
        Sample v{};v.status=Status::valid;v.values[0]=7.35f;v.values[1]=float(i);v.values[2]=12.f;
        s.window.add(v,7);
        auto e=encode_entry(w);assert(fwrite(&e,sizeof e,1,f)==1);
    }
    assert(!fclose(f));
    httpd_req_t day{};reset(day);
    char query[128];
    int len=snprintf(query,sizeof query,"format=2&from=2028-03-01&to=2028-03-01&offset=480&source=00000000%08x0123456789abcdef&watch=1&job=000000000000000c",Journal::epoch());
    assert(len>0 && len<int(sizeof query));day.query=query;
    runJob(day,true);assert(day.end && downloads.find(12).windows==24 && downloads.find(12).lines==72);
    f=fopen("offset.csv","wb");assert(f && fwrite(body,1,bytes,f)==bytes && !fclose(f));
    puts("PASS UTC+8 boundary and neighbors, 24 windows 72 rows");
}
// A high cutoff exercises directory re-enumeration even with the bitmap present.
static void segment_batches(){
    FILE *in=fopen("HC7LOG/00000001.HC7","rb");Entry entry{};
    assert(in && fread(&entry,sizeof entry,1,in)==1 && !fclose(in));
    auto part=[&](unsigned id){
        char path[48];snprintf(path,sizeof path,"HC7LOG/%08X.HC7",id);
        auto f=fopen(path,"wb");assert(f && fwrite(&entry,sizeof entry,1,f)==1 && !fclose(f));
    };
    for(unsigned i=2;i<=65;i++)part(i);
    part(68);part(69);part(70);part(65536);
    static int mode;
    static bool moved;
    auto disturb=[](const char*k,int n){
        if(moved || !mode || strcmp(k,"sealed") || !n)return;
        moved=true;
        assert(!rename("HC7LOG/00000041.HC7",mode==1?"held.bin":"HC7LOG/00000042.HC7"));
        if(mode==3)assert(!rename("HC7LOG/00000044.HC7","HC7LOG/00000043.HC7"));
        if(mode==4){
            assert(!rename("HC7LOG/00000045.HC7","HC7LOG/00000043.HC7"));
            assert(!rename("HC7LOG/00000046.HC7","HC7LOG/00000047.HC7"));
        }
    };
    auto restore=[](){
        assert(moved);
        assert(!rename(mode==1?"held.bin":"HC7LOG/00000042.HC7","HC7LOG/00000041.HC7"));
        if(mode==3)assert(!rename("HC7LOG/00000043.HC7","HC7LOG/00000044.HC7"));
        if(mode==4){
            assert(!rename("HC7LOG/00000043.HC7","HC7LOG/00000045.HC7"));
            assert(!rename("HC7LOG/00000047.HC7","HC7LOG/00000046.HC7"));
        }
    };
    int failures=0;
    for(mode=0;mode<=4;mode++){
        httpd_req_t q{};reset(q);q.query="watch=1&job=0000000000000001";
        moved=false;hook=disturb;runJob(q,true);hook=nullptr;
        const auto receipt=downloads.find(1);
        if(!mode){printf("base windows=%u\n",receipt.windows);assert(q.end && receipt.windows==94 && receipt.state==Delivery::sent);continue;}
        restore();
        moved=false;hook=disturb;
        auto local=copy_csv(".",{},9100+mode);hook=nullptr;
        restore();
        printf("batch change=%d sent=%d windows=%u local_published=%d\n",mode,q.end,receipt.windows,local.state==FileState::done);
        if(q.end || !q.closed || receipt.state!=Delivery::failed || local.state!=FileState::read_failed || local.residue)++failures;
    }
    auto again=copy_csv(".",{},9199);
    assert(again.state==FileState::done && again.report.records==94);
    assert(failures==0);
}
static void quarantine(){
    const char *query="watch=1&job=0000000000000001";
    for(int i=0;i<3;i++){
        httpd_req_t r{};reset(r);r.query=query;
        if(!i) hook=[](const char*k,int){if(!strcmp(k,"queued"))sd_fault=true;};
        if(i==1) hook=[](const char*k,int n){if(!strcmp(k,"data")&&n==1)sd_fault=true;};
        if(i==2) hook=[](const char*k,int){if(!strcmp(k,"end"))sd_fault=true;};
        runJob(r,true);hook=nullptr;
        assert(sd_fault && (i==2?downloads.find(1).state==Delivery::sent:downloads.find(1).state==Delivery::service));
        if(!i) assert(r.status==503 && !reads && !r.end);
        else if(i==1) assert(r.chunks==1 && !r.end && r.closed);
        else assert(r.end && r.chunks>1);
        // Repeat with the new epoch and the same stale controller state.
        httpd_req_t fresh{};reset(fresh);fresh.query=query;
        runJob(fresh,true);assert(fresh.status==503 && !fresh.end && !reads);
        httpd_req_t live{};reset(live);display.medium=Media::writable;
        assert(!display.local_copy_ready() && !chart_ready());
        assert(live_http(&live)==ESP_OK && strstr(body,"\"ready\":false") &&
            strstr(body,"\"storage\":false") && strstr(body,"\"recording\":\"isolated\""));
        printf("isolated mode=%d chunks=%d end=%d stale=%d new=%d\n",i,r.chunks,r.end,r.status,fresh.status);
        sd_fault=false; // independent fixture, never reset a product drive
    }
}
int main(){
    setbuf(stdout,nullptr);fixture();minimal();quarantine();csv_sources();csv_models();csv_click();browser_file();live_recovery();
    segment_batches();
}
