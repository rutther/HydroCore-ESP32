// LAN worker and read-only HTTP service. Never invoked in the desktop renderer.
#include "esp_http_server.h"
#include "esp_netif_sntp.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include <errno.h>
#include "esp_wifi.h"
#include "esp_random.h"
#include "archive.hpp"
#include "download.hpp"
#include "site.hpp"
#include "trend_api.hpp"
#include "wifi_profile.hpp"
#include "radio_session.hpp"
#include <new>
#include <math.h>
#include <time.h>
namespace {
static QueueHandle_t network_requests;
static httpd_handle_t server;
static Network net{};
static Downloads downloads;
static bool station,connecting;
static RadioSession radio;
static int64_t last_connect;
static Clock device_clock;
static bool manual_time(int64_t utc) {
    xSemaphoreTake(guard,portMAX_DELAY);
    bool ok=device_clock.adjust(millis(),utc,true);
    xSemaphoreGive(guard);
    return ok;
}
static bool request_net(const WifiRequest &q) {
    return network_requests && xQueueSend(network_requests,&q,0)==pdTRUE;
}
static void event(void*,esp_event_base_t type,int32_t id,void *data) {
    xSemaphoreTake(guard,portMAX_DELAY);
    if(connecting) {
        if(type==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED) {
            radio.lose(net,downloads,Link::lost);
        } else if(type==WIFI_EVENT && id==WIFI_EVENT_STA_CONNECTED) {
            auto info=static_cast<wifi_event_sta_connected_t*>(data);
            radio.associate(net,downloads,info?info->ssid:nullptr,info?info->ssid_len:0);
        } else if(type==IP_EVENT && id==IP_EVENT_STA_LOST_IP) {
            radio.lose(net,downloads,Link::lost,true);
        } else if(type==IP_EVENT && id==IP_EVENT_STA_GOT_IP) {
            auto info=static_cast<ip_event_got_ip_t*>(data);
            char ip[sizeof(net.ip)]{};
            if(info) snprintf(ip,sizeof(ip),IPSTR,IP2STR(&info->ip_info.ip));
            radio.address(net,downloads,ip,millis());
        }
    }
    xSemaphoreGive(guard);
}
static void sync_clock(struct timeval *tv) {
    if(tv && tv->tv_sec>=1704067200 && tv->tv_sec<4102444800LL) {
        xSemaphoreTake(guard,portMAX_DELAY);
        if(net.time.accepts && net.link==Link::online)
            device_clock.adjust(millis(),int64_t(tv->tv_sec)*1000+tv->tv_usec/1000,false);
        xSemaphoreGive(guard);
    }
}
#include "time_sync.inc"
static void response_headers(httpd_req_t *req,const char *type) {
    httpd_resp_set_type(req,type);
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    httpd_resp_set_hdr(req,"X-Content-Type-Options","nosniff");
    httpd_resp_set_hdr(req,"Referrer-Policy","no-referrer");
    httpd_resp_set_hdr(req,"Content-Security-Policy","default-src 'self';script-src 'unsafe-inline';style-src 'unsafe-inline';base-uri 'none';object-src 'none'");
}
static esp_err_t dashboard_http(httpd_req_t *req) {
    response_headers(req,"text/html; charset=utf-8");
    return httpd_resp_send(req,page,sizeof(page)-1);
}
static bool authorized(httpd_req_t *req,uint32_t &version,bool cookie=false) {
    char token[80]{};
    auto prefix=cookie?"hc7b=":"Bearer ";
    auto name=cookie?"Cookie":"Authorization";
    if(httpd_req_get_hdr_value_str(req,name,token,sizeof(token))!=ESP_OK ||
        strncmp(token,prefix,strlen(prefix))) return false;
    xSemaphoreTake(guard,portMAX_DELAY);
    bool ok=net.sharing && !strcmp(token+strlen(prefix),net.token);
    version=net.generation;
    xSemaphoreGive(guard);
    return ok;
}
static esp_err_t deny(httpd_req_t *req) {
    return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Access disabled or code expired");
}
struct Stream {
    httpd_req_t *req;
    uint32_t version;
    char data[2048];
    size_t n;
    bool (*cancel)()=nullptr;
};
static bool transmit(Stream &s) {
    xSemaphoreTake(guard,portMAX_DELAY);
    bool valid=net.sharing && s.version==net.generation;
    xSemaphoreGive(guard);
    if(!valid || (s.cancel && s.cancel()) || (s.n && httpd_resp_send_chunk(s.req,s.data,s.n)!=ESP_OK)) return false;
    s.n=0;vTaskDelay(1);
    return true;
}
static bool collect(const char *buf,size_t n,void *v) {
    auto &s=*static_cast<Stream*>(v);
    if(n>sizeof(s.data) || (s.n+n>sizeof(s.data) && !transmit(s))) return false;
    memcpy(s.data+s.n,buf,n);s.n+=n;return true;
}
// Guarded snapshot only. Network, JSON and SD work must stay outside.
static bool chart_ready(ReadHealth health=read_health()) {
    const auto &d=app->screen();
    return !isolated() && health==ReadHealth::ready && d.storage && net.synced && !d.config_fault;
}
static esp_err_t chart_state_http(httpd_req_t *req) {
    SampleOnExit sample_stack{stacks.live};
    uint32_t version;
    if(!authorized(req,version)) return deny(req);
    xSemaphoreTake(guard,portMAX_DELAY);
    const bool allowed=net.sharing && version==net.generation;
    const bool ready=chart_ready();
    const uint32_t epoch=Journal::epoch(),revision=app->screen().chart_revision;
    xSemaphoreGive(guard);
    if(!allowed) return deny(req);
    char out[96];
    const int len=snprintf(out,sizeof out,
        "{\"epoch\":%lu,\"revision\":%lu,\"session\":%lu,\"ready\":%s}",
        (unsigned long)epoch,(unsigned long)revision,(unsigned long)version,ready?"true":"false");
    if(len<0 || size_t(len)>=sizeof out) return ESP_FAIL;
    response_headers(req,"application/json; charset=utf-8");
    return httpd_resp_sendstr(req,out);
}
// Public identifier, separate from the bearer credential. The same IP
// and the same counters can be reused after a restart or a device swap.
static uint64_t share_tag;
HC7_COMPACT static esp_err_t live_http(httpd_req_t *req) {
    SampleOnExit sample_stack{stacks.live};
    uint32_t ver;
    if(!authorized(req,ver)) return deny(req);
    Config cfg{};Sample samples[slots];
    char cookie[94]{};
    xSemaphoreTake(guard,portMAX_DELAY);
    auto &d=app->screen();cfg=d.config;memcpy(samples,d.samples,sizeof(samples));
    const bool stopped=isolated();
    bool card=d.storage && !stopped,clock=net.synced && !net.expired,estimated=net.expired;
    const auto epoch=Journal::epoch();
    const uint32_t revision=d.chart_revision;
    const auto share=share_tag;
    const auto health=read_health();
    const bool ready=chart_ready(health);
    uint32_t lost=d.lost,unconfirmed=d.unconfirmed,queued=d.queued,records=d.records,missed=d.missed;
    bool backlog=d.backlogged;
    int offset=d.zone.minutes;
    const bool log_pending=stopped && d.waiting_log();
    const char *recording=stopped?"isolated":d.medium==Media::full?"full":d.medium==Media::write_error?"failed":card?"ok":"offline";
    Identity id=d.identity;
    auto inspection=Inspection::capture(d,metrics,millis());
    bool valid=net.sharing && ver==net.generation;
    snprintf(cookie,sizeof(cookie),"hc7b=%s; Path=/api/v1/data.csv; HttpOnly; SameSite=Strict",net.token);
    xSemaphoreGive(guard);
    if(!valid) return deny(req);
    response_headers(req,"application/json; charset=utf-8");
    httpd_resp_set_hdr(req,"Set-Cookie",cookie);
    Stream stream{req,ver,{},0};
    auto emit=[&](const char *s){return collect(s,strlen(s),&stream);};
    char buf[430];auto now=millis();
    int len=snprintf(buf,sizeof(buf),"{\"name\":\"%s\",\"location\":\"%s\",\"code\":\"%s\",\"storage\":%s,\"clock\":%s,\"estimated\":%s,\"lost\":%lu,\"recording\":\"%s\",\"offset\":%d,\"written\":%lu,\"unconfirmed\":%lu,\"queued\":%lu,\"missed\":%lu,\"backlogged\":%s,\"points\":[",id.title,id.location,id.code,card?"true":"false",clock?"true":"false",estimated?"true":"false",(unsigned long)lost,recording,offset,(unsigned long)records,(unsigned long)unconfirmed,(unsigned long)queued,(unsigned long)missed,backlog?"true":"false");
    if(len<=0 || size_t(len)>=sizeof(buf) || !emit(buf)) return ESP_FAIL;
    if(!live_points_json(cfg,samples,now,buf,emit)) return ESP_FAIL;
    if(!emit("],\"inspection\":")) return ESP_FAIL;
    if(!inspection_json(cfg,inspection,emit,buf)) return ESP_FAIL;
    len=snprintf(buf,sizeof buf,",\"epoch\":%lu,\"revision\":%lu,\"session\":%lu,\"ready\":%s,\"share\":\"%016llx\",\"reader\":%u,\"log_pending\":%s}",
             (unsigned long)epoch,(unsigned long)revision,(unsigned long)ver,ready?"true":"false",(unsigned long long)share,unsigned(health),log_pending?"true":"false");
    if(len<=0 || size_t(len)>=sizeof(buf) || !emit(buf) || !transmit(stream)) return ESP_FAIL;
    return httpd_resp_send_chunk(req,nullptr,0);
}
HC7_COMPACT static esp_err_t decisions_http(httpd_req_t *req) {
    SampleOnExit sample_stack{stacks.live};
    uint32_t ver;
    if(!authorized(req,ver)) return deny(req);
    char query[24]{};
    bool prior=false;
    if((httpd_req_get_url_query_len(req) && httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK)
       || !Recent::scope(query,prior)) return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid scope");
    // Synchronous callbacks on the same httpd task serialize this scratch space.
    static Recent *scratch=nullptr;
    if(!scratch) {
        auto mem=psram_storage<Recent>();
        if(!mem) return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough PSRAM");
        scratch=new(mem) Recent{};
    }
    auto &snapshot=*scratch;
    xSemaphoreTake(guard,portMAX_DELAY);
    snapshot.capture(app->screen(),prior);
    xSemaphoreGive(guard);
    response_headers(req,"application/json; charset=utf-8");
    Stream stream{req,ver,{},0};
    if(!snapshot.json([&](const char *s){return collect(s,strlen(s),&stream);}) || !transmit(stream)) return ESP_FAIL;
    return httpd_resp_send_chunk(req,nullptr,0);
}
static esp_err_t download_http(httpd_req_t *req) {
    uint32_t version;
    if(!authorized(req,version)) return deny(req);
    char query[24]{},out[160];
    uint64_t id;
    if(httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK || !(id=Download::token(query)))
        return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid job");
    xSemaphoreTake(guard,portMAX_DELAY);
    bool valid=net.sharing && version==net.generation;
    auto result=downloads.find(id);
    xSemaphoreGive(guard);
    if(!valid) return deny(req);
    if(!result.json(out)) return ESP_FAIL;
    response_headers(req,"application/json; charset=utf-8");
    return httpd_resp_sendstr(req,out);
}
struct RemoteJob {httpd_req_t *req;bool csv_file;Download request;RemoteRead reader;bool backlog=false;};
static QueueHandle_t remote_files;
static bool streaming;
static uint32_t stream_version;
static uint64_t stream_share;
static RemoteRead stream_read;
static bool peer_closed(int fd) {
    char pending;
    int n=recv(fd,&pending,1,MSG_PEEK|MSG_DONTWAIT);
    return n==0 || (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR);
}
static bool revoked() {
    xSemaphoreTake(guard,portMAX_DELAY);
    bool done=!net.sharing || stream_version!=net.generation;
    xSemaphoreGive(guard);
    return done || isolated() || stream_read.stopped(millis(),peer_closed);
}
static esp_err_t interrupted_http(httpd_req_t *req) {
    if(stream_read.gone) return ESP_FAIL;
    if(isolated() || stream_read.epoch!=Journal::epoch())
        return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Storage interrupted");
    return deny(req);
}
static esp_err_t deliver_csv(httpd_req_t *req,const Download &request,Report &report,bool &sent,uint64_t &lines) {
    Stream s{};s.req=req;
    if(revoked()) return interrupted_http(req);
    s.cancel=revoked;
    s.version=stream_version;
    xSemaphoreTake(guard,portMAX_DELAY);
    bool ok=app->screen().storage;
    xSemaphoreGive(guard);
    if(!ok) return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Storage unavailable");
    response_headers(req,"text/csv; charset=utf-8");
    httpd_resp_set_hdr(req,"Content-Disposition","attachment; filename=HydroCore.csv");
    if(!csv(BSP_SD_MOUNT_POINT,request.span,collect,&s,report,revoked,&lines,request.format) || !transmit(s)) return ESP_FAIL;
    if(report.corrupt) ESP_LOGW(tag,"Skipped damaged records: %lu",(unsigned long)report.corrupt);
    if(revoked()) return ESP_FAIL;
    auto status=httpd_resp_send_chunk(req,nullptr,0);
    // The browser may close as soon as the terminator arrives. A later
    // FIN cannot retroactively turn a successful send into a failed one.
    // No data can be appended after the last revocation check. A media
    // change during the terminator cannot make a completed transfer partial.
    sent=status==ESP_OK;
    return status;
}
// Only the serial worker touches this state. A leading JSON space reports
// that the scan has advanced. Never write after the actual JSON starts.
static httpd_req_t *waiting_chart;
static int64_t next_progress;
static bool chart_started;
static Key sending_key;
static uint32_t sending_revision;
static bool chart_unavailable() {
    xSemaphoreTake(guard,portMAX_DELAY);
    bool selected=net.sharing && stream_version==net.generation &&
                  chart_ready() && app->screen().chart_revision==sending_revision &&
                  point_selected(app->screen().config,sending_key);
    xSemaphoreGive(guard);
    return !selected || stream_read.stopped(millis(),peer_closed);
}
static bool stop_chart() {
    if(chart_unavailable()) return true;
    if(!waiting_chart) return false;
    auto now=millis();
    if(now<next_progress) return false;
    next_progress=now+10000;
    chart_started=true;
    return httpd_resp_send_chunk(waiting_chart," ",1)!=ESP_OK;
}
static esp_err_t deliver_trend(httpd_req_t *req) {
    if(revoked()) return interrupted_http(req);
    char query[128],a[5],name[35],hours[7],model[4]{};
    if(httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK ||
       httpd_query_key_value(query,"address",a,sizeof(a))!=ESP_OK ||
       httpd_query_key_value(query,"metric",name,sizeof(name))!=ESP_OK ||
       httpd_query_key_value(query,"hours",hours,sizeof(hours))!=ESP_OK)
        return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Bad query");
    auto found=httpd_query_key_value(query,"protocol",model,sizeof model);
    if(found!=ESP_OK && found!=ESP_ERR_NOT_FOUND)
        return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Bad protocol");
    Query q{};
    xSemaphoreTake(guard,portMAX_DELAY);
    bool available=chart_ready();
    sending_revision=app->screen().chart_revision;
    bool valid=available && single_query(app->screen().config,net.utc_ms,a,name,hours,q,found==ESP_OK?model:nullptr);
    xSemaphoreGive(guard);
    if(!available) return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Check storage and clock");
    if(!valid) return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Bad point or range");
    static WebHistory *web=nullptr;
    if(!web) {
        auto mem=psram_storage<WebHistory>();
        if(!mem) return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough PSRAM");
        web=new(mem) WebHistory{};
    }
    response_headers(req,"application/json; charset=utf-8");
    waiting_chart=stream_read.fd>=0?req:nullptr;
    next_progress=millis()+10000;
    chart_started=false;
    sending_key=q.keys[0];
    bool read=read_trend(BSP_SD_MOUNT_POINT,q,web->result,web->work,stop_chart);
    waiting_chart=nullptr;
    if(!read || revoked()) {
        if(chart_started) return ESP_FAIL;
        return revoked()?interrupted_http(req):httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"History unavailable");
    }
    // A scan can outlast a configuration change. Recheck before the first
    // byte of JSON, on each chunk, and before declaring a complete response.
    if(chart_unavailable()) return chart_started?ESP_FAIL:httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Point changed");
    Stream s{};s.req=req;s.version=stream_version;s.cancel=chart_unavailable;
    if(!single_json(web->result,collect,&s) || !transmit(s) || chart_unavailable()) return ESP_FAIL;
    return httpd_resp_send_chunk(req,nullptr,0);
}
static void release_stream(uint64_t job,bool sent,const Report &report,uint64_t lines=0,Delivery failure=Delivery::failed,bool pending=false) {
    xSemaphoreTake(guard,portMAX_DELAY);
    if(stream_version==net.generation) downloads.finish(job,sent,report,lines,failure,pending || app->screen().backlogged);
    streaming=false;
    xSemaphoreGive(guard);
}
static void serve_files(void*) {
    RemoteJob job{};
    while(xQueueReceive(remote_files,&job,portMAX_DELAY)==pdTRUE) {
        auto req=job.req;
        stream_read=job.reader;
        Report report{};bool sent=false;uint64_t lines=0;
        const bool reshared=job.request.session!=stream_version || job.request.share!=stream_share;
        const bool changed=job.request.bound() && (reshared || job.request.epoch!=stream_read.epoch);
        esp_err_t status;
        auto health=read_health();
        if(changed) {
            httpd_resp_set_status(req,"409 Conflict");
            status=httpd_resp_sendstr(req,"Source changed");
        } else if(isolated() || health!=ReadHealth::ready) {
            httpd_resp_set_status(req,"503 Service Unavailable");
            status=httpd_resp_sendstr(req,"History unavailable");
        } else status=job.csv_file?deliver_csv(req,job.request,report,sent,lines):deliver_trend(req);
        if(status!=ESP_OK) {
            // Signal EOF while this async request still owns its descriptor.
            // Leave final close/recycling to HTTPD even on a full control queue.
            int socket=httpd_req_to_sockfd(req);
            if(socket>=0 && shutdown(socket,SHUT_RDWR)!=0)
                httpd_sess_trigger_close(req->handle,socket);
        }
        httpd_req_async_handler_complete(req);
        stacks.download.measure();
        if(health==ReadHealth::ready && !sent) health=read_health();
        auto failure=isolated() || health==ReadHealth::unresolved?Delivery::service:
                     health==ReadHealth::recovering?Delivery::recovering:Delivery::failed;
        if(job.request.bound() && !sent) {
            if(reshared) failure=Delivery::reshared;
            else if(changed || stream_read.epoch!=Journal::epoch()) failure=Delivery::changed;
        }
        release_stream(job.request.id,sent,report,lines,failure,job.backlog);
    }
    vTaskDelete(nullptr);
}
static esp_err_t async_http(httpd_req_t *req,bool csv_file) {
    const auto source=Journal::epoch();
    uint32_t version;
    if(!authorized(req,version) && (!csv_file || !authorized(req,version,true))) return deny(req);
    Download request{};
    if(csv_file) {
        char query[128]{};
        if((httpd_req_get_url_query_len(req) && httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK) ||
           !request.parse(query)) return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid range");
    }
    xSemaphoreTake(guard,portMAX_DELAY);
    bool accept=net.sharing && version==net.generation && downloads.begin(request.id,!streaming);
    const bool backlog=app->screen().backlogged;
    if(accept) {streaming=true;stream_version=version;stream_share=share_tag;}
    xSemaphoreGive(guard);
    if(!accept) {
        httpd_resp_set_status(req,"503 Service Unavailable");
        return httpd_resp_sendstr(req,"Export busy");
    }
    // Opt in for browser requests. Plain API clients can legitimately
    // half-close the write side while waiting for the response.
    char flag[3]{};
    bool interactive=csv_file?request.interactive:
        httpd_req_get_hdr_value_str(req,"X-HC-Interactive",flag,sizeof flag)==ESP_OK && !strcmp(flag,"1");
    int fd=interactive?httpd_req_to_sockfd(req):-1;
    httpd_req_t *async=nullptr;
    if(httpd_req_async_handler_begin(req,&async)==ESP_OK) {
        RemoteJob job{async,csv_file,request,{source,fd},backlog};
        if(xQueueSend(remote_files,&job,0)==pdTRUE) return ESP_OK;
        httpd_req_async_handler_complete(async);
    }
    release_stream(request.id,false,{});
    return ESP_FAIL;
}
static bool http_start() {
    if(!remote_files) {
        remote_files=xQueueCreate(1,sizeof(RemoteJob));
        if(!remote_files) return false;
        if(xTaskCreate(serve_files,"download",12288,nullptr,2,nullptr)!=pdPASS) {
            vQueueDelete(remote_files);remote_files=nullptr;return false;
        }
    }
    if(server) return true;
    httpd_config_t cfg=HTTPD_DEFAULT_CONFIG();
    cfg.stack_size=12288;cfg.lru_purge_enable=true;cfg.max_open_sockets=4;
    cfg.recv_wait_timeout=4;cfg.send_wait_timeout=5;
    if(httpd_start(&server,&cfg)!=ESP_OK) {server=nullptr;return false;}
    const char *urls[]={"/","/api/v1/live","/api/v1/data.csv","/api/v1/trend","/api/v1/decisions","/api/v1/download","/api/v1/chart-state"};
    esp_err_t (*handlers[])(httpd_req_t*)={dashboard_http,live_http,
        [](httpd_req_t *r){return async_http(r,true);},[](httpd_req_t *r){return async_http(r,false);},decisions_http,download_http,chart_state_http};
    static_assert(sizeof(urls)/sizeof(*urls)==sizeof(handlers)/sizeof(*handlers));
    for(size_t i=0;i<sizeof(urls)/sizeof(*urls);i++) {
        httpd_uri_t u{};u.uri=urls[i];u.method=HTTP_GET;u.handler=handlers[i];
        if(httpd_register_uri_handler(server,&u)!=ESP_OK) {
            httpd_stop(server);server=nullptr;return false;
        }
    }
    return true;
}
// Hosted can reset the host on transport faults. Don't replay that failure on reboot.
RTC_NOINIT_ATTR static volatile uint32_t radio_attempt;
static constexpr uint32_t radio_marker=0x37424336;
static bool start_station() {
    radio_attempt=radio_marker;
    if(station) return true;
    static int phase=0;
    if(!phase && (esp_netif_init()!=ESP_OK || esp_event_loop_create_default()!=ESP_OK ||
       !esp_netif_create_default_wifi_sta())) return false;
    if(!phase) phase=1;
    if(phase==1 && esp_hosted_init()!=ESP_OK) return false;
    if(phase==1) phase=2;
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable=0;
    if(phase==2 && esp_wifi_init(&cfg)!=ESP_OK) return false;
    if(phase==2) phase=3;
    if(phase==3 && esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK) return false;
    if(phase==3) phase=4;
    if(phase==4 && esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,event,nullptr)!=ESP_OK) return false;
    if(phase==4) phase=5;
    if(phase==5 && esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,event,nullptr)!=ESP_OK) return false;
    if(phase==5) phase=6;
    if(phase==6 && esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_CONNECTED,event,nullptr)!=ESP_OK) return false;
    if(phase==6) phase=7;
    if(phase==7 && esp_event_handler_register(IP_EVENT,IP_EVENT_STA_LOST_IP,event,nullptr)!=ESP_OK) return false;
    if(phase==7) phase=8;
    if(esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK || esp_wifi_start()!=ESP_OK) return false;
    station=true;return true;
}
static WifiState load_wifi(WifiRequest &q) {
    if(!prefs) return WifiState::failed;
    WifiImage image{};size_t n=sizeof(image);
    auto err=nvs_get_blob(prefs,"network",&image,&n);
    bool ok=err==ESP_OK && n==sizeof(image) && wifi_unpack(image,q);
    wipe(&image,sizeof(image));
    return ok?WifiState::remembered:err==ESP_ERR_NVS_NOT_FOUND?WifiState::empty:WifiState::damaged;
}
static void save_wifi(bool erase,const WifiRequest &active,const char *expected) {
    xSemaphoreTake(guard,portMAX_DELAY);
    bool allowed=net.link==Link::online && !strcmp(expected,net.ssid) && !strcmp(active.ssid,net.ssid);
    xSemaphoreGive(guard);
    bool ok=false;
    if(prefs && erase) {
        auto error=nvs_erase_key(prefs,"network");
        ok=(error==ESP_OK || error==ESP_ERR_NVS_NOT_FOUND) && nvs_commit(prefs)==ESP_OK;
    } else if(prefs && allowed && !erase) {
        WifiImage image{};
        ok=wifi_pack(active,image) && nvs_set_blob(prefs,"network",&image,sizeof(image))==ESP_OK && nvs_commit(prefs)==ESP_OK;
        wipe(&image,sizeof(image));
    }
    WifiRequest check{};
    auto state=load_wifi(check);
    ok=ok && (erase?state==WifiState::empty:state==WifiState::remembered &&
        !strcmp(active.ssid,check.ssid) && !strcmp(active.pass,check.pass));
    xSemaphoreTake(guard,portMAX_DELAY);
    if(state==WifiState::remembered) memcpy(net.saved_ssid,check.ssid,33);
    if(state==WifiState::empty) net.saved_ssid[0]=0;
    net.profile=ok?(erase?WifiState::removed:WifiState::remembered):WifiState::failed;
    xSemaphoreGive(guard);
    wipe(&check,sizeof(check));
}
HC7_COMPACT static void network_task(void*) {
    xSemaphoreTake(sd_initialized,portMAX_DELAY);
    WifiRequest q{},active{};
    auto state=load_wifi(q);
    auto initial_time=restore_time();
    bool boot=state==WifiState::remembered;
    xSemaphoreTake(guard,portMAX_DELAY);
    net.profile=state;net.time=initial_time;
    if(boot) memcpy(net.saved_ssid,q.ssid,33);
    if(boot && esp_reset_reason()!=ESP_RST_POWERON && radio_attempt==radio_marker) {
        boot=false;
        net.link=Link::suspended;
        wipe(&q,sizeof(q));
    }
    xSemaphoreGive(guard);
    for(;;) {
        stacks.network.periodic();
        persist_identity();
        if(boot || xQueueReceive(network_requests,&q,pdMS_TO_TICKS(1000))==pdTRUE) {
            boot=false;
            if(q.op==Operation::retry_saved && load_wifi(q)!=WifiState::remembered) {
                wipe(&q,sizeof(q));
                xSemaphoreTake(guard,portMAX_DELAY);
                connecting=false;
                radio.lose(net,downloads,Link::failure);
                xSemaphoreGive(guard);continue;
            }
            if(q.op==Operation::join || q.op==Operation::disconnect) {
                xSemaphoreTake(guard,portMAX_DELAY);
                connecting=false;
                radio.lose(net,downloads,q.op==Operation::join?Link::starting:Link::idle);
                net.ssid[0]=0;
                if(q.op==Operation::join) memcpy(net.ssid,q.ssid,33);
                xSemaphoreGive(guard);
                wipe(&active,sizeof(active));
                if(station) esp_wifi_disconnect();
                if(q.op==Operation::join) {
                    wifi_config_t wifi{};
                    memcpy(wifi.sta.ssid,q.ssid,strlen(q.ssid));
                    memcpy(wifi.sta.password,q.pass,strlen(q.pass));
                    wifi.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
                    wifi.sta.pmf_cfg.capable=true;
                    bool ok=start_station() && esp_wifi_set_config(WIFI_IF_STA,&wifi)==ESP_OK;
                    if(ok) active=q;
                    wipe(&wifi,sizeof(wifi));wipe(&q,sizeof(q));
                    xSemaphoreTake(guard,portMAX_DELAY);
                    connecting=ok;net.link=ok?Link::starting:Link::failure;
                    xSemaphoreGive(guard);
                    last_connect=millis();
                    if(ok) esp_wifi_connect();
                }
            } else if(q.op==Operation::time_source) {
                store_time(q.source);
            } else if(q.op==Operation::remember || q.op==Operation::erase) {
                save_wifi(q.op==Operation::erase,active,q.ssid);
            } else {
                bool open=q.op==Operation::share && http_start();
                uint8_t rnd[24];esp_fill_random(rnd,sizeof(rnd));
                xSemaphoreTake(guard,portMAX_DELAY);
                bool issue=open && radio.may_share(net,q);
                if(issue || q.op==Operation::revoke) radio.revoke(net,downloads);
                if(issue) {
                    for(int i=0;i<16;i++) snprintf(net.token+i*2,3,"%02x",rnd[i]);
                    memcpy(&share_tag,rnd+16,sizeof share_tag);
                    net.sharing=true;
                }
                xSemaphoreGive(guard);
            }
            wipe(&q,sizeof(q));
        }
        xSemaphoreTake(guard,portMAX_DELAY);
        bool online=net.link==Link::online,retry=connecting && !online;
        if(radio_attempt==radio_marker && radio.stable(net,millis())) radio_attempt=0;
        bool close=server && !net.sharing && !streaming;
        xSemaphoreGive(guard);
        if(close) {httpd_stop(server);server=nullptr;}
        if(retry && millis()-last_connect>15000) {last_connect=millis();esp_wifi_connect();}

    }
}
}
