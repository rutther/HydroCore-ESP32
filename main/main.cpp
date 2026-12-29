#include "app.hpp"
#include "rtu_io.hpp"
#include "restart_drain.hpp"
#include "hold_journal.hpp"
#include "catalog.hpp"
#include "catalog_refresh.hpp"
#include "meter_evidence.hpp"
#include "stack_probe.hpp"
#include "emblem.hpp"
#include "installation.hpp"
#include "inspection.hpp"
#include "segment_lock.hpp"
#include "allocation_lock.hpp"
#include "card_directory.hpp"
#include "board.hpp"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "esp_lv_adapter_input.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "psram.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_ota_ops.h"
#include "esp_app_format.h"
#include "esp_flash.h"
#include <sys/stat.h>
#include <errno.h>
#ifdef CONFIG_BSP_SD_FORMAT_ON_MOUNT_FAIL
#error "HydroCore must not format a field card"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "driver/sdmmc_host.h"
#include "esp_hosted.h"
static_assert(H_SDMMC_HOST_SLOT==1,"7B: SD card uses slot 0");
extern "C" esp_err_t hc7b_release_hosted_slot(void) {
    return sdmmc_host_deinit_slot(H_SDMMC_HOST_SLOT);
}
#include "esp_vfs_fat.h"
#include "ff.h"
#include "diskio_sdmmc.h"
#include "sd_status.h"
#include "card_input.hpp"
#include "freertos/idf_additions.h"
#include <new>
#include <string.h>

#if CONFIG_BSP_SD_FORMAT_ON_MOUNT_FAIL
#error "A failed SD card mount must not format user data"
#endif
#if !CONFIG_SLAVE_IDF_TARGET_ESP32C6 || !CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE
#error "Wrong radio transport: SPI defaults overlap B22 inputs and UART"
#endif
static_assert(CONFIG_ESP_HOSTED_SDIO_PIN_CMD==19 && CONFIG_ESP_HOSTED_SDIO_PIN_CLK==18 &&
              CONFIG_ESP_HOSTED_SDIO_PIN_D0==14 && CONFIG_ESP_HOSTED_SDIO_PIN_D1==15 &&
              CONFIG_ESP_HOSTED_SDIO_PIN_D2==16 && CONFIG_ESP_HOSTED_SDIO_PIN_D3==17 &&
              CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE==54,"Unexpected 7B SDIO pins");
namespace {
using namespace hc;
constexpr uart_port_t serial=UART_NUM_1;
constexpr auto tag="hc7b";
static App *app;
static Display *frame;
static nvs_handle_t prefs;
static SemaphoreHandle_t guard,sd_initialized,archive_gate;
static nvs_handle_t identity_store;
static Identity pending_identity;
static Lighting pending_light;
static bool pending_timing=false;
static bool request_timing(bool wall) {
    if(!prefs || xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    auto &timing=app->timing();
    bool ok=timing.state!=TimingState::saving && !app->screen().config_fault;
    if(ok) {
        pending_timing=wall;
        timing.state=TimingState::saving;
    }
    xSemaphoreGive(guard);return ok;
}
static Zone pending_zone;
static bool request_zone(Zone z) {
    if(!prefs || !z.valid() || xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    bool ok=app->screen().zone_state!=ZoneState::saving;
    if(ok) {
        pending_zone=z;
        app->set_zone(app->screen().zone,ZoneState::saving);
    }
    xSemaphoreGive(guard);
    return ok;
}
static LightStore::Word read_lcd_word(const char *key) {
    using R=LightStore::Read;
    uint32_t word=0;
    auto err=prefs?nvs_get_u32(prefs,key,&word):ESP_FAIL;
    return {err==ESP_OK?R::valid:err==ESP_ERR_NVS_NOT_FOUND?R::missing:R::error,word};
}
static bool request_light(Lighting value) {
    if(!prefs || !value.valid() || xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    bool ok=app->screen().light_state!=LightSave::saving;
    if(ok) {
        pending_light=value;
        app->light(app->screen().lighting,LightSave::saving);
    }
    xSemaphoreGive(guard);
    return ok;
}
HC7_COMPACT static bool update_identity(const Identity &v) {
    if(!identity_store || !valid_identity(v) || xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    bool accept=app->screen().identity_state!=IdentityState::saving;
    if(accept) {
        pending_identity=v;
        app->identify(app->screen().identity,IdentityState::saving);
    }
    xSemaphoreGive(guard);
    return accept;
}
static bool store_mark(const Emblem *value,Emblem &readback) {
    if(!identity_store) return false;
    auto result=value?nvs_set_blob(identity_store,"logo",value,sizeof(*value)):nvs_erase_key(identity_store,"logo");
    if(result!=ESP_OK && (value || result!=ESP_ERR_NVS_NOT_FOUND)) return false;
    if(nvs_commit(identity_store)!=ESP_OK) return false;
    size_t size=sizeof(readback);
    result=nvs_get_blob(identity_store,"logo",&readback,&size);
    return value?(result==ESP_OK && size==sizeof(readback)):result==ESP_ERR_NVS_NOT_FOUND;
}
HC7_COMPACT static void persist_identity() {
    emblems->process(BSP_SD_MOUNT_POINT,store_mark);
    xSemaphoreTake(guard,portMAX_DELAY);
    auto state=app->screen().identity_state;
    auto v=pending_identity;
    xSemaphoreGive(guard);
    if(state!=IdentityState::saving) return;
    auto record=identity_record(v);
    IdentityImage actual{};
    size_t len=sizeof(actual);
    bool ok=nvs_set_blob(identity_store,"identity",&record,sizeof(record))==ESP_OK &&
            nvs_commit(identity_store)==ESP_OK &&
            nvs_get_blob(identity_store,"identity",&actual,&len)==ESP_OK &&
            len==sizeof(actual) && !memcmp(&record,&actual,len);
    xSemaphoreTake(guard,portMAX_DELAY);
    app->identify(ok?v:app->screen().identity,ok?IdentityState::ok:IdentityState::failed);
    xSemaphoreGive(guard);
}
static const char *keys[]={"config_a","config_b","pending"};
static uint32_t speed;
static int64_t millis(){return esp_timer_get_time()/1000;}
}
static Health metrics{};
static uint32_t disk_revision=0; // guarded with metrics
static hc::StackProbes stacks;
#include "lan.inc"
namespace {
#include "bench.inc"
static uint8_t check_outputs();
#include "boot.inc"
static esp_err_t touch_read(esp_lcd_touch_handle_t tp,esp_lcd_touch_point_data_t *points,
                             uint8_t *n,uint8_t capacity,void*) {
    esp_lcd_touch_point_data_t buffer[CONFIG_ESP_LCD_TOUCH_MAX_POINTS]{};
    static_assert(CONFIG_ESP_LCD_TOUCH_MAX_POINTS>=2);
    *n=0;
    esp_err_t result=esp_lcd_touch_read_data(tp);
    uint8_t count=0;
    if(result==ESP_OK) result=esp_lcd_touch_get_data(tp,buffer,&count,CONFIG_ESP_LCD_TOUCH_MAX_POINTS);
    static uint8_t previous=0;
    if(xSemaphoreTake(guard,0)==pdTRUE) {
        if(result!=ESP_OK) ++bench.touch_errors;
        else {
            if(!previous && count==1) ++bench.one;
            if(previous<2 && count>=2) ++bench.two;
            if(previous && !count) ++bench.release;
            previous=count;
        }
        xSemaphoreGive(guard);
    }
    if(result!=ESP_OK) return result;
    if(wake_display(count>0)) return ESP_OK;
    if(view_touch(count,buffer[0].x,buffer[0].y,buffer[1].x,buffer[1].y)) return ESP_OK;
    *n=count<capacity?count:capacity;
    memcpy(points,buffer,sizeof(*points)*(*n));
    return ESP_OK;
}
static uint8_t check_outputs() {
    return board::deviations([](int pin){return gpio_get_level(gpio_num_t(pin));});
}
static void disable_outputs(){
    // Set the latch first. gpio_config also selects the GPIO mux and input path.
    gpio_config_t pins{};
    pins.mode=GPIO_MODE_INPUT_OUTPUT;
    for(auto item:board::inactive) {
        ESP_ERROR_CHECK(gpio_set_level(gpio_num_t(item.pin),item.level));
        pins.pin_bit_mask=1ULL<<item.pin;
        ESP_ERROR_CHECK(gpio_config(&pins));
    }
    pins.mode=GPIO_MODE_INPUT;
    pins.pin_bit_mask=(1ULL<<board::level[0])|(1ULL<<board::level[1]);
    ESP_ERROR_CHECK(gpio_config(&pins));
}
static bool write_bank(int i,const Record &rec,void *){
    if(!prefs || nvs_set_blob(prefs,keys[i],rec.bytes,rec.size())!=ESP_OK) return false;
    return nvs_commit(prefs)==ESP_OK;
}
static esp_err_t read_slot(int i,Record &rec){
    rec={};size_t len=sizeof(rec.bytes);
    auto err=nvs_get_blob(prefs,keys[i],rec.bytes,&len);
    if(err==ESP_OK && len!=rec.size()) return ESP_ERR_INVALID_SIZE;
    return err;
}
static bool read_bank(int i,Record &rec,void *){return prefs && read_slot(i,rec)==ESP_OK;}
static constexpr const char *calendar_keys[2]={"due_a","due_b"};
static bool remember_minute(int64_t minute) {
    if(!prefs || !CalendarGuard::valid(minute)) return false;
    uint64_t word=CalendarGuard::encode(minute);
    for(auto key:calendar_keys) {
        uint64_t actual=0;
        if(nvs_set_u64(prefs,key,word)!=ESP_OK || nvs_commit(prefs)!=ESP_OK ||
           nvs_get_u64(prefs,key,&actual)!=ESP_OK || actual!=word) return false;
    }
    return true;
}
// A one-way marker per affected output, plus a generic review bit.
// The ordinary path allocates no NVS entries. Do not erase other pins
// when even the previous emergency could not be read.
static constexpr const char *reserve_keys[]={"stop_en","stop_k1","stop_k2","stop_k3","stop_k4","stop_pwm1","stop_pwm2","stop_cfg"};
static bool store_marker(HoldJournal::Key which,uint64_t value) {
    using Key=HoldJournal::Key;
    const char *key=which==Key::hold?"hold":which==Key::permission?"hold_ok":which==Key::lock?"hold_lock":"cfg_ack";
    uint32_t actual=0;
    if(!prefs) return false;
    if(which==Key::reserve) {
        bool ok=true;
        for(int i=0;i<8;i++) if(!value || (value&(1u<<i))) {
            auto rc=value?nvs_set_u8(prefs,reserve_keys[i],1):nvs_erase_key(prefs,reserve_keys[i]);
            if(rc!=ESP_OK && (value || rc!=ESP_ERR_NVS_NOT_FOUND)) ok=false;
        }
        if(nvs_commit(prefs)!=ESP_OK || !ok) return false;
        for(int i=0;i<8;i++) if(!value || (value&(1u<<i))) {
            uint8_t flag=0;
            auto rc=nvs_get_u8(prefs,reserve_keys[i],&flag);
            if(value?(rc!=ESP_OK || flag!=1):rc!=ESP_ERR_NVS_NOT_FOUND) return false;
        }
        return true;
    }
    if(which==Key::witness) {
        uint64_t seal=0;
        auto err=nvs_get_u64(prefs,key,&seal);
        if(err==ESP_OK && seal==value) return true;
        if(err!=ESP_OK && err!=ESP_ERR_NVS_NOT_FOUND) return false;
        return nvs_set_u64(prefs,key,value)==ESP_OK && nvs_commit(prefs)==ESP_OK &&
               nvs_get_u64(prefs,key,&seal)==ESP_OK && seal==value;
    }
    if(value>UINT32_MAX) return false;
    if(which==Key::lock && !value) {
        auto err=nvs_get_u32(prefs,key,&actual);
        if(err==ESP_OK && !actual) return true;
        if(err!=ESP_OK && err!=ESP_ERR_NVS_NOT_FOUND) return false;
    }
    return nvs_set_u32(prefs,key,uint32_t(value))==ESP_OK && nvs_commit(prefs)==ESP_OK &&
        nvs_get_u32(prefs,key,&actual)==ESP_OK && actual==value;
}
static HoldJournal::Field gate_read(HoldJournal::Key k) {
    using J=HoldJournal;
    const char *key=k==J::Key::hold?"hold":k==J::Key::permission?"hold_ok":k==J::Key::lock?"hold_lock":"cfg_ack";
    uint32_t word=0;
    if(k==J::Key::reserve) {
        bool failed=false;
        for(int i=0;i<8;i++) {
            uint8_t flag=0;
            auto rc=prefs?nvs_get_u8(prefs,reserve_keys[i],&flag):ESP_FAIL;
            if(rc==ESP_OK && flag==1) word|=1u<<i;
            else if(rc!=ESP_ERR_NVS_NOT_FOUND) failed=true;
        }
        return {failed?J::Read::error:word?J::Read::valid:J::Read::missing,word};
    }
    if(k==J::Key::witness) {
        uint64_t seal=0;
        auto err=prefs?nvs_get_u64(prefs,key,&seal):ESP_FAIL;
        return {err==ESP_OK?J::Read::valid:err==ESP_ERR_NVS_NOT_FOUND?J::Read::missing:J::Read::error,
                uint32_t(seal),uint32_t(seal>>32)};
    }
    auto err=prefs?nvs_get_u32(prefs,key,&word):ESP_FAIL;
    return {err==ESP_OK?J::Read::valid:err==ESP_ERR_NVS_NOT_FOUND?J::Read::missing:J::Read::error,word};
}
HC7_COMPACT static void restore(){
    Record banks[2]{},stage{};
    BootEvidence evidence{};
    bool existing=false;
    // A corrupt or newer flash image is evidence. Do not erase on init failure.
    auto err=nvs_flash_init();
    if(err==ESP_OK) err=nvs_open("hc7b",NVS_READWRITE,&prefs);
    if(err==ESP_OK) {
        for(int i=0;i<2;i++){
            auto e=read_slot(i,banks[i]);
            if(e!=ESP_ERR_NVS_NOT_FOUND) {existing=true;evidence.present|=1u<<i;}
            if(e!=ESP_OK) {
                if(e!=ESP_ERR_NVS_NOT_FOUND) evidence.io_fault=true;
                banks[i]={};
            }
        }
        auto status=read_slot(staging_slot,stage);
        if(status==ESP_OK) evidence.pending=&stage;
        else if(status!=ESP_ERR_NVS_NOT_FOUND) evidence.io_fault=true;
    } else {
        ESP_LOGE(tag,"NVS unavailable: %s",esp_err_to_name(err));
        existing=true;
    }
    app->start(banks,existing,false,millis(),evidence);
    uint64_t watermark[2]{};
    bool readable=bool(prefs);
    if(readable) for(int i=0;i<2;i++) {
        auto status=nvs_get_u64(prefs,calendar_keys[i],&watermark[i]);
        if(status==ESP_ERR_NVS_NOT_FOUND) watermark[i]=0;
        else if(status!=ESP_OK || !watermark[i]) readable=false;
    }
    app->restore_calendar(watermark[0],watermark[1],readable);
    bool uncertain=false;
    const auto lock=gate_read(HoldJournal::Key::lock);
    HoldJournal::Field old_watch{};
    if(!app->stamp().subject && prefs) {
        const auto rc=nvs_get_u32(prefs,"cfg_watch",&old_watch.value);
        old_watch.status=rc==ESP_OK?HoldJournal::Read::valid:rc==ESP_ERR_NVS_NOT_FOUND?
                         HoldJournal::Read::missing:HoldJournal::Read::error;
    }
    const auto primary=gate_read(HoldJournal::Key::hold),grant=gate_read(HoldJournal::Key::permission);
    const auto spare=gate_read(HoldJournal::Key::reserve);
    const auto restored=HoldJournal::boot(primary,grant,lock,store_marker,uncertain,
        gate_read(HoldJournal::Key::witness),app->stamp().subject,app->stamp().seal(),old_watch,spare);
    app->restore_marker(restored,HoldJournal::incomplete(primary,grant,lock) || spare.status==HoldJournal::Read::error);
    if(uncertain) {++bench.hold_errors;app->unconfirmed_stop();}
    bench.boot_hold=unsigned(app->screen().hold.reason);
    bench.boot_pins=app->screen().hold.previous_pins;
    Lighting value{};
    uint32_t word=0;
    auto clock_status=prefs?nvs_get_u32(prefs,"win_clock",&word):ESP_FAIL;
    if(clock_status!=ESP_ERR_NVS_NOT_FOUND &&
       (clock_status!=ESP_OK || !ArchiveTiming::read(word,app->timing().wall)))
        app->timing().state=TimingState::damaged;
    Zone zone{};
    auto offset=prefs?nvs_get_u32(prefs,"zone",&word):ESP_FAIL;
    if(offset==ESP_OK && Zone::unpack(word,zone)) app->set_zone(zone,ZoneState::idle);
    else if(offset!=ESP_ERR_NVS_NOT_FOUND) app->set_zone({},ZoneState::damaged);
    auto state=LightStore::restore(read_lcd_word("lcd"),read_lcd_word("lcd_theme"),value);
    app->light(value,state);
    IdentityImage id{};
    Identity info{};
    size_t n=sizeof(id);
    if(err==ESP_OK) err=nvs_open("hc7b_id",NVS_READWRITE,&identity_store);
    if(err==ESP_OK) err=nvs_get_blob(identity_store,"identity",&id,&n);
    if(err==ESP_OK && n==sizeof(id) && read_identity(id,info)) app->identify(info,IdentityState::idle);
    else if(err!=ESP_ERR_NVS_NOT_FOUND) app->identify(app->screen().identity,IdentityState::damaged);
}
static esp_err_t init_bus(){
    uart_config_t u{};
    u.baud_rate=9600;
    u.data_bits=UART_DATA_8_BITS;
    u.parity=UART_PARITY_DISABLE;
    u.stop_bits=UART_STOP_BITS_1;
    u.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;
    u.source_clk=UART_SCLK_DEFAULT;
    auto e=uart_driver_install(serial,512,0,0,nullptr,0);
    if(e==ESP_OK) e=uart_param_config(serial,&u);
    if(e==ESP_OK) e=uart_set_rx_timeout(serial,1);
    if(e==ESP_OK) e=uart_set_pin(serial,board::tx,board::rx,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE);
    return e;
}
struct SerialLink {
    static constexpr unsigned hz=configTICK_RATE_HZ;
    int64_t clock_us() const {return esp_timer_get_time();}
    void delay(unsigned ticks) {vTaskDelay(ticks);}
    bool rate(uint32_t baud) {
        if(speed!=baud && uart_set_baudrate(serial,baud)!=ESP_OK) return false;
        speed=baud;return true;
    }
    bool clear() {return uart_flush_input(serial)==ESP_OK;}
    bool send(const uint8_t (&q)[8]) {return uart_write_bytes(serial,q,8)==8;}
    bool tx_idle() {return uart_wait_tx_done(serial,pdMS_TO_TICKS(150))==ESP_OK;}
    int read(uint8_t *dst,int bytes,unsigned ticks) {return uart_read_bytes(serial,dst,bytes,ticks);}
};
static int uart_exchange(const uint8_t (&req)[8],uint8_t (&buf)[64],uint32_t baud,const AddressWindow *window){
    static RtuPort port;
    SerialLink link;
    return port.transfer(link,req,buf,baud,window);
}
static int exchange(const uint8_t (&req)[8],uint8_t (&buf)[64],uint32_t baud,void*){
    return uart_exchange(req,buf,baud,nullptr);
}
static int assign_exchange(const uint8_t (&req)[8],uint8_t (&buf)[64],uint32_t baud,void*,const AddressWindow &window){
    return uart_exchange(req,buf,baud,&window);
}
static Sample query(const Sensor &s,uint32_t baud,bool ready,Telegram &packet){
    auto start=millis();
    int n=request(s,packet.tx) && ready?exchange(packet.tx,packet.rx,baud,nullptr):-1;
    auto end=millis();
    packet.finish(n,end-start);
    if(packet.transport_error) {Sample r{};r.ms=end;r.status=Status::io;return r;}
    return decode(s,packet.rx,packet.size,end);
}
static Discovery discovery;
static bool probe(const Probe &p) {
    if(xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    bool ok=app->begin_probe(discovery,p,millis());
    xSemaphoreGive(guard);return ok;
}
static bool submit(const Config &cfg,Submission kind){
    if(xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    bool ok=app->submit_config(discovery,cfg,kind,millis());
    xSemaphoreGive(guard);
    return ok;
}
static CopyStatus file_status{};
static CopyControl export_control;

static int usage(uint32_t caps) {
    uint64_t total=heap_caps_get_total_size(caps),free=heap_caps_get_free_size(caps);
    return total && free<=total?int(((total-free)*100+total/2)/total):-1;
}
static uint64_t idle_time() {
    uint64_t t=0;
    for(int i=0;i<portNUM_PROCESSORS;i++) {
        TaskStatus_t details{};
        vTaskGetInfo(xTaskGetIdleTaskHandleForCore(i),&details,pdFALSE,eInvalid);
        t+=details.ulRunTimeCounter;
    }
    return t;
}
static void health_task(void*) {
    uint64_t then=esp_timer_get_time(),idle=idle_time();
    vTaskDelay(pdMS_TO_TICKS(3000));
    for(;;) {
        Health h{};
        auto reason=esp_reset_reason();
        h.reset=reason==ESP_RST_BROWNOUT?PowerReset::brownout:reason==ESP_RST_PWR_GLITCH?PowerReset::glitch:PowerReset::none;
        uint64_t now=esp_timer_get_time(),curr=idle_time(),total=(now-then)*portNUM_PROCESSORS;
        h.cpu=curr>=idle && curr-idle<=total && total?int(100-((curr-idle)*100+total/2)/total):-1;
        then=now;idle=curr;
        h.heap=usage(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        h.psram=usage(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        xSemaphoreTake(guard,portMAX_DELAY);
        bool mounted=app->screen().storage && !isolated();
        const auto revision=disk_revision;
        const auto observed=Journal::epoch();
        xSemaphoreGive(guard);
        uint64_t capacity=0,avail=0;
        if(mounted && esp_vfs_fat_info(BSP_SD_MOUNT_POINT,&capacity,&avail)==ESP_OK && capacity && avail<=capacity) {
            h.disk_total=capacity;h.disk_used=capacity-avail;
            Journal::observe_free(avail);
        } else if(mounted) Journal::discontinuity();
        xSemaphoreTake(guard,portMAX_DELAY);
        // Do not overwrite a newer store-task measurement with a probe
        // that straddled a media fault or a recovery.
        if(revision!=disk_revision) {
            h.disk_total=metrics.disk_total;h.disk_used=metrics.disk_used;
        } else if(observed!=Journal::epoch()) h.disk_total=h.disk_used=0;
        h.stamp=metrics.stamp+1;metrics=h;
        xSemaphoreGive(guard);
        for(int i=0;i<10;i++) {
            snapshot_record();
            vTaskDelay(pdMS_TO_TICKS(30000));
        }
    }
}
static TaskHandle_t reader;
static QueueHandle_t trend_requests;
static PanelTrend *building,*visible,*ready;
static Accumulator *scratch;
static uint32_t requested;
static bool query_history(const Query &q) {
    __atomic_store_n(&requested,q.ticket,__ATOMIC_RELEASE);
    return !q.n || xQueueOverwrite(trend_requests,&q)==pdTRUE;
}
static bool replaced() {
    return __atomic_load_n(&requested,__ATOMIC_ACQUIRE)!=building->query.ticket;
}
static void trend_task(void*) {
    Query q{};
    while(xQueueReceive(trend_requests,&q,portMAX_DELAY)==pdTRUE) {
        if(__atomic_load_n(&requested,__ATOMIC_ACQUIRE)!=q.ticket) continue;
        // Only this task owns 'building'. Optional workspace stays with its buffer.
        building->load(BSP_SD_MOUNT_POINT,q,*scratch,replaced,[](int)->StatisticPage * {
            auto mem=heap_caps_malloc(sizeof(StatisticPage),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            // Each touched cell is initialized before first use by read_trend.
            return mem?new(mem) StatisticPage:nullptr;
        },[](StatisticPage *p){heap_caps_free(p);},[](){
            // Only queried on growth. At most two extra pages would be
            // needed for admission. Leave a full page for allocator slack.
            return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
                   >=3*sizeof(StatisticPage);
        });
        stacks.trend.measure();
        if(replaced()) continue;
        xSemaphoreTake(guard,portMAX_DELAY);
        ready=building;
        xSemaphoreGive(guard);
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    }
    vTaskDelete(nullptr);
}
static void refresh(lv_timer_t *){
    if(xSemaphoreTake(guard,0)!=pdTRUE) return;
    *frame=app->panel_screen(net);frame->network=net;frame->download=export_control.snapshot(file_status);frame->probe=discovery;frame->health=metrics;frame->firmware=boot_trial.info;
    frame->reader=read_health();
    if(isolated()) {
        frame->medium=Media::isolated;frame->storage=false;
        frame->health.disk_used=frame->health.disk_total=0;
        frame->backlogged=frame->backlogged || frame->queued;
        frame->past.state=AuditState::unavailable;
    }
    frame->as_of(millis());
    ++bench.ui;
    bool swap=ready!=nullptr;
    if(swap) {building=visible;visible=ready;ready=nullptr;}
    xSemaphoreGive(guard);
    if(swap) {view_trend(*visible);xTaskNotifyGive(reader);}
    view_refresh(*frame);
    stacks.ui.periodic();
}
static QueueHandle_t archive;
static_assert(sizeof(PendingWindow)*(Recorder::pending_capacity+slots)<=112*1024);
static esp_err_t sd_result=ESP_FAIL;

static QueueHandle_t copies;
struct FileJob {Span span;bool update,write;PsramBlock<ChartCapture> chart{};};
static_assert(__is_trivially_copyable(FileJob),"File jobs are copied by FreeRTOS");
#include "update.inc"
static bool save_csv(Span span,bool cancel,const ChartRequest *request,uint32_t source) {
    if(!copies || (!cancel && (isolated() || source!=Journal::epoch()))) return false;
    PsramBlock<ChartCapture> buffer{};
    // The UI owns the visible trend until this callback returns. Allocate
    // off the acquisition lock and transfer ownership only on queue success.
    if(!cancel && request) {
        auto reserve=[&](size_t count)->ChartCapture*{
            buffer=PsramBlock<ChartCapture>::allocate(sizeof(float)*count);
            auto mem=buffer.get();
            if(!mem)return nullptr;
            auto chart=new(mem) ChartCapture;
            chart->capacity=count;
            chart->values=count?reinterpret_cast<float*>(chart+1):nullptr;
            return chart;
        };
        if(!ChartCapture::snapshot(*request,reserve) || !buffer.get()->valid(span)) {
            buffer.release();return false;
        }
    }
    if(xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) {
        buffer.release();
        return false;
    }
    if(cancel) {
        bool ok=file_status.state==FileState::writing && export_control.claim(CopyControl::stop);
        xSemaphoreGive(guard);
        return ok;
    }
    FileJob job{span,false,false,buffer};
    bool ok=source==Journal::epoch() && read_health()==ReadHealth::ready && app->screen().local_copy_ready() && boot_trial.info.update.state==Install::idle &&
        (!request || request->revision==app->screen().chart_revision) && file_status.accepts_copy();
    if(ok) {
        export_control.reset(source);
        ok=xQueueSend(copies,&job,0)==pdTRUE;
        if(ok) {
            file_status.replace({});file_status.state=FileState::writing;file_status.range=span;
            if(request) {file_status.content=request->content;file_status.ticket=request->ticket;}
        }
    }
    xSemaphoreGive(guard);
    if(!ok) buffer.release();
    return ok;
}
// Single consumer. The visit cancellation points are outside SegmentLock,
// including the long-running local copy. Never poll from the UI or bus.
static TickType_t service_readers() {
    static int64_t next=0;
    if(millis()>=next) {recover_reader();next=millis()+5000;}
    const auto left=next-millis();
    return left>0?pdMS_TO_TICKS(left)+1:1;
}
static void copy_task(void *) {
    FileJob job{};
    export_control.service=[](){service_readers();vTaskDelay(1);};
    for(;;) {
        auto wait=service_readers();
        if(xQueueReceive(copies,&job,wait)!=pdTRUE) continue;
#if CONFIG_SECURE_SIGNED_ON_UPDATE
        if(job.update) {process_package(job.write);stacks.copy.measure();continue;}
#endif
        auto result=copy_csv(BSP_SD_MOUNT_POINT,job.span,esp_random(),[](){
            uint64_t total=0,free_bytes=0;
            if(esp_vfs_fat_info(BSP_SD_MOUNT_POINT,&total,&free_bytes)!=ESP_OK || !total || free_bytes>total) {
                Journal::discontinuity();return CopySpace::unknown;
            }
            Journal::observe_free(free_bytes);
            return free_bytes>=export_floor?CopySpace::ready:CopySpace::low;
        },max_part_rows,&export_control,[](){
            if(!export_control.stopped()) service_readers();
            return export_control.stopped();
        },job.chart.get());
        job.chart.release();
        stacks.copy.measure();
        xSemaphoreTake(guard,portMAX_DELAY);
        file_status.replace(result);
        xSemaphoreGive(guard);
    }
}
static void enqueue(const Snapshot &s,void *){
    app->offer_window(s,sd_result==ESP_OK,[](const PendingWindow &entry) {
        return xQueueSend(archive,&entry,0)==pdTRUE;
    });
}
static int64_t last_observation=-1; // guarded with app state
static void sample_task(void*){
    bool ready=init_bus()==ESP_OK;
    if(!ready) ESP_LOGE(tag,"RS485 unavailable");
    xSemaphoreTake(guard,portMAX_DELAY);bench.bus=ready;xSemaphoreGive(guard);
    for(;;){
        xSemaphoreTake(guard,portMAX_DELAY);
#if CONFIG_SECURE_SIGNED_ON_UPDATE
        if(restart_drain.pause_poll(boot_trial.info.update,*app,millis(),enqueue,nullptr)) {
            xSemaphoreGive(guard);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
#endif
        if(app->screen().hold.write==PauseWrite::pending) {
            const bool stopping=app->hold_target()!=HoldJournal::run;
            xSemaphoreGive(guard);
            const auto seen=HoldJournal::inspect(gate_read,stopping);
            xSemaphoreTake(guard,portMAX_DELAY);
            app->retain_stop(seen);
            const auto target=app->hold_target();
            const auto &h=app->screen().hold;
            const auto prior=HoldJournal::tagged(HoldJournal::stopped(h.reason,h.previous_pins),app->screen().review_object);
            uint32_t primary=0;
            if(target==HoldJournal::run) {
                if(!app->verify_resume(prior,seen)) {
                    xSemaphoreGive(guard);
                    continue;
                }
                primary=seen.primary;
            }
            // Enter and leave both callbacks with the application lock.
            // Never block supervision on a flash write or delay.
            auto write=[](HoldJournal::Key which,uint64_t value) {
                xSemaphoreGive(guard);
                const bool ok=store_marker(which,value);
                xSemaphoreTake(guard,portMAX_DELAY);
                if(!ok) ++bench.hold_errors;
                return ok;
            };
            auto verify=[target](bool fresh) {
                const auto begin=millis();
                for(;;) {
                    if(app->hold_target()!=target || app->screen().hold.write!=PauseWrite::pending ||
                       app->screen().config_fault || app->screen().pin_fault) return false;
                    const auto now=millis();
                    if(last_observation<0 || now<last_observation || now<begin ||
                       now-last_observation>Contacts::limit_ms || now-begin>Contacts::limit_ms) {
                        app->supervision_gap(now);
                        return false;
                    }
                    if(!fresh || last_observation>begin)
                        return app->screen().pin_sample.current(now)==0;
                    xSemaphoreGive(guard);
                    vTaskDelay(1);
                    xSemaphoreTake(guard,portMAX_DELAY);
                }
            };
            bool uncertain=false;
            const auto stamp=app->stamp();
            bool ok=HoldJournal::save(target,prior,write,verify,&uncertain,
                                      stamp.subject || app->screen().review_object,stamp.seal(),primary,&seen);
            if(uncertain) app->unconfirmed_stop();
            else app->confirm_marker(target,ok);
            if(app->screen().hold.write==PauseWrite::pending) {
                xSemaphoreGive(guard);
                continue;
            }
        }
        auto appointment=app->calendar_request();
        if(appointment>=0) {
            xSemaphoreGive(guard);
            bool stored=remember_minute(appointment);
            xSemaphoreTake(guard,portMAX_DELAY);
            app->confirm_calendar(appointment,stored);
        }
        if(app->timing().state==TimingState::saving) {
            auto wanted=pending_timing;
            xSemaphoreGive(guard);
            uint32_t actual=0;
            bool ok=ArchiveTiming::persist(wanted,[](uint32_t word) {
                return prefs && nvs_set_u32(prefs,"win_clock",word)==ESP_OK && nvs_commit(prefs)==ESP_OK;
            },[](uint32_t &value) {return nvs_get_u32(prefs,"win_clock",&value)==ESP_OK;},actual);
            xSemaphoreTake(guard,portMAX_DELAY);
            app->timing().finish(wanted,ok,actual);
            app->sync_archive(device_clock,millis(),enqueue,nullptr);
        }
        if(app->screen().zone_state==ZoneState::saving) {
            auto zone=pending_zone;
            xSemaphoreGive(guard);
            uint32_t actual=0;
            bool ok=prefs && zone.valid() && nvs_set_u32(prefs,"zone",zone.pack())==ESP_OK &&
                nvs_commit(prefs)==ESP_OK && nvs_get_u32(prefs,"zone",&actual)==ESP_OK && actual==zone.pack();
            xSemaphoreTake(guard,portMAX_DELAY);
            app->set_zone(ok?zone:app->screen().zone,ok?ZoneState::ok:ZoneState::failed);
        }
        if(app->screen().light_state==LightSave::saving) {
            auto light=pending_light;
            auto before=app->screen().lighting;
            xSemaphoreGive(guard);
            auto state=LightStore::edit(before,light,read_lcd_word,[](const char *key,uint32_t word) {
                return nvs_set_u32(prefs,key,word)==ESP_OK && nvs_commit(prefs)==ESP_OK;
            });
            xSemaphoreTake(guard,portMAX_DELAY);
            app->light(state==LightSave::failed?before:light,state);
        }
        // An edit may have reasserted the stop while the mutex was
        // released for a different settings transaction.
        if(app->screen().hold.write==PauseWrite::pending) {
            xSemaphoreGive(guard);
            continue;
        }
        if(app->pending()) {
            xSemaphoreGive(guard);
            ConfigGate fence{gate_read,store_marker,[]() {
                xSemaphoreTake(guard,portMAX_DELAY);
                const auto observed=millis();
                const bool ok=app->configuration_ready(observed,last_observation);
                xSemaphoreGive(guard);
                return ok;
            }};
            bool saved=app->commit_guarded(fence,write_bank,read_bank,nullptr);
            xSemaphoreTake(guard,portMAX_DELAY);
            auto apply_time=millis();
            app->apply(saved,apply_time,enqueue,nullptr,&device_clock,&fence);
            if(saved) ++bench.meters.epoch;
            // Do not queue a possibly slow RS485 exchange before a new
            // stop marker. Use the same writer and interlock checks above.
            if(app->screen().hold.write==PauseWrite::pending) {
                xSemaphoreGive(guard);
                continue;
            }
        }
        auto now=millis();
        app->sync_archive(device_clock,now,enqueue,nullptr);
        app->advance(now,enqueue,nullptr);
        auto &p=app->poller();
        int i=p.due(now);
        auto speed_now=p.config().baud;
        auto sensor=i>=0?p.config().sensors[i]:Sensor{};
        Telegram packet{};
        if(discovery.busy && discovery.request.mode==ProbeMode::parameter) {
            if(discovery.reserve(p,now)) {
                auto token=discovery.version;
                auto check=discovery.request;
                xSemaphoreGive(guard);
                auto r=read_parameter(check,ready?exchange:nullptr,nullptr);
                auto end=millis();
                r.frame.duration=uint32_t(end-now);
                xSemaphoreTake(guard,portMAX_DELAY);
                if(discovery.version==token) discovery.complete(r,end);
                xSemaphoreGive(guard);
                continue;
            }
        } else if(discovery.busy && discovery.reserve(p,now)) {
            auto v=discovery.version;
            auto check=discovery.request;
            const AddressWindow window{discovery.result.ms,now,check.addressing()?address_preflight():0};
            xSemaphoreGive(guard);
            if(check.addressing()) {
                auto result=ready?change_address(check,assign_exchange,nullptr,window):
                    check.mode==ProbeMode::recheck?Change::uncertain:Change::blocked;
                xSemaphoreTake(guard,portMAX_DELAY);
                discovery.finish(result);
                xSemaphoreGive(guard);
                continue;
            }
            auto response=query(check.sensor,check.baud,ready,packet);
            xSemaphoreTake(guard,portMAX_DELAY);
            if(discovery.version==v) discovery.record(response);
            xSemaphoreGive(guard);
            continue;
        }
        xSemaphoreGive(guard);
        if(i<0) {vTaskDelay(pdMS_TO_TICKS(20));continue;}
        auto sample=query(sensor,speed_now,ready,packet);
        xSemaphoreTake(guard,portMAX_DELAY);
        app->sync_archive(device_clock,sample.ms,enqueue,nullptr);
        if(app->accept(i,sample,enqueue,nullptr,&packet)) {
            bench.meters.completed(i,app->screen().samples[i]);
            if(sample.status==Status::valid) ++bench.good;
            else ++bench.bad;
        }
        xSemaphoreGive(guard);
    }
}
static void levels_task(void*){
    Contacts contacts{};
    for(;;) {
        xSemaphoreTake(guard,portMAX_DELAY);
        auto now=millis();
        app->observe_outputs(check_outputs(),now);
        bool missed=contacts.observe(now,gpio_get_level(gpio_num_t(board::level[0])),
                                    gpio_get_level(gpio_num_t(board::level[1])));
        for(int i=0;i<2;i++) app->level(i,contacts.state[i]);
        ++bench.observations;bench.gap=contacts.max_gap;
        last_observation=now;
        if(missed) app->supervision_gap(now);
        auto clock=device_clock.update(net,now);
        app->decide(now,device_clock.schedule_minute(clock),clock<0?0:unsigned(clock%60000));
        const auto reason=app->screen().hold.reason;
        if(reason!=Pause::active && reason!=Pause::manual)
            bench.abnormal_holds|=uint8_t(1u<<unsigned(reason));
        xSemaphoreGive(guard);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
void store_task(void *);
// One fatal check for controller-lifetime allocations. Keep alignment
// and object construction in the typed helpers.
[[gnu::noinline]] void *mandatory(void *p,const char *type) {
    if(!p) {
        ESP_LOGE(tag,"PSRAM allocation failed: %s",type);
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
        abort();
    }
    return p;
}
template<typename T> T *external(){
    return new(mandatory(psram_storage<T>(),__PRETTY_FUNCTION__)) T{};
}
}
extern "C" HC7_COMPACT void app_main(void) {
    hc::SampleOnExit boot{stacks.main};
    disable_outputs();
    const int64_t initial_time=millis();
    auto initial_pins=check_outputs();
    boot_record(initial_pins);
    identify_image();
    hc::boot_listener(choose_boot);
    app=external<hc::App>();
    frame=hc::allocate_view_frame();
    ESP_ERROR_CHECK(frame?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(SegmentLock::initialize()?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(AllocationLock::initialize()?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(CardMetadata::initialize()?ESP_OK:ESP_ERR_NO_MEM);
    guard=xSemaphoreCreateMutex();
    archive_gate=xSemaphoreCreateMutex();
    sd_initialized=xSemaphoreCreateBinary();
    constexpr auto ext=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    constexpr auto full=Recorder::pending_capacity+slots;
    archive=xQueueCreateWithCaps(full,sizeof(PendingWindow),ext);
    if(!archive) {
        archive=xQueueCreateWithCaps(Recorder::pending_capacity,sizeof(PendingWindow),ext);
        const bool internal=!archive;
        if(internal) {
            archive=xQueueCreate(32+slots,sizeof(PendingWindow));
            if(!archive) archive=xQueueCreate(32,sizeof(PendingWindow));
        }
        // A transient allocation failure need not discard all closing slots.
        // Retry once with startup headroom, before either queue has a user.
        QueueHandle_t replacement=nullptr;
        const size_t room=heap_caps_get_largest_free_block(ext);
        if(room>=12u*1024*1024)
            replacement=xQueueCreateWithCaps(full,sizeof(PendingWindow),ext);
        if(replacement) {
            if(archive) {
                if(internal) vQueueDelete(archive);
                else vQueueDeleteWithCaps(archive);
            }
            archive=replacement;
        } else if(archive) {
            const unsigned ordinary=internal?32:Recorder::pending_capacity;
            if(internal) app->ordinary_limit(ordinary);
            ESP_LOGW(tag,"Sample queue: %u ordinary, %u closing slots, largest PSRAM block before recovery %u bytes",
                     ordinary,unsigned(uxQueueSpacesAvailable(archive))-ordinary,unsigned(room));
        }
    }
    ESP_ERROR_CHECK(guard && archive_gate && sd_initialized && archive ? ESP_OK:ESP_ERR_NO_MEM);
    sd_result=bsp_sdcard_mount();
    if(sd_result==ESP_OK && (!hc_sd_select(bsp_sdcard?ff_diskio_get_pdrv_card(bsp_sdcard):UINT8_MAX) ||
                             !hc_watch_status(bsp_sdcard))) {
        hc_sd_abort();
        ESP_LOGE(tag,"Unprotected or faulted SD drive");
        sd_result=ESP_FAIL;
    }
    if(sd_result==ESP_OK) {
        auto library=external<hc::Catalog>();
        library->read(fopen(BSP_SD_MOUNT_POINT "/HC7MAP.BIN","rb"));
        hc::catalog=library;
        auto refresh=heap_caps_malloc(sizeof(hc::CatalogRefresh),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(refresh) {
            hc::catalog_refresh=new(refresh) hc::CatalogRefresh{};
            hc::catalog_refresh->active=library;
        }
    }
    restore();
    recover_transfer();
    // Inhibit in RAM before tasks start. Never create evidence of a saved manual pause.
    if(boot_trial.info.blocking() && !app->screen().decision.stopped) app->halt(true);
    hc::installations=external<hc::InstallationBox>();
    hc::emblems=external<hc::EmblemBox>();
    auto &logo=hc::emblems->original;
    size_t length=sizeof(logo);
    auto read_logo=identity_store?nvs_get_blob(identity_store,"logo",&logo,&length):ESP_FAIL;
    if(read_logo!=ESP_OK || length!=sizeof(logo) || !logo.valid()) {
        hc::emblems->damaged=read_logo!=ESP_ERR_NVS_NOT_FOUND;
        logo.tag=0;
    }
    app->timestamp([](int64_t ms)->int64_t{
        return device_clock.decision_date(ms);
    });
    app->observe_outputs(initial_pins,initial_time);
    app->observe_outputs(check_outputs(),millis());
    building=external<PanelTrend>();visible=external<PanelTrend>();scratch=external<Accumulator>();
    trend_requests=xQueueCreate(1,sizeof(Query));
    ESP_ERROR_CHECK(trend_requests && xTaskCreate(trend_task,"history",8192,nullptr,2,&reader)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    copies=xQueueCreate(1,sizeof(FileJob));
#if CONFIG_SECURE_SIGNED_ON_UPDATE
    boot_trial.info.signed_update=true;
    hc::update_listener(update_request);
#endif
    ESP_ERROR_CHECK(copies && xTaskCreate(copy_task,"export",8192,nullptr,2,nullptr)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    network_requests=xQueueCreate(1,sizeof(WifiRequest));
    *frame=app->panel_screen(net);frame->network=net;frame->download=export_control.snapshot(file_status);frame->probe=discovery;frame->health=metrics;frame->firmware=boot_trial.info;
    ESP_ERROR_CHECK(network_requests?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(sample_task,"rs485",12288,nullptr,6,&io_worker)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(levels_task,"levels",5120,nullptr,7,&di_worker)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(store_task,"archive",8192,nullptr,3,nullptr)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    bsp_display_cfg_t cfg{};
    cfg.lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    cfg.lv_adapter_cfg.task_stack_size=12288;
    ESP_ERROR_CHECK(xPortGetCoreID()==0 ? ESP_OK : ESP_ERR_INVALID_STATE);
    cfg.lv_adapter_cfg.task_core_id=0;
    cfg.rotation = ESP_LV_ADAPTER_ROTATE_0;
    cfg.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL;
    cfg.touch_flags.mirror_x = 1;
    cfg.touch_flags.mirror_y = 1;
#ifdef HC7_HEAP_STUDY
    heap_record(0,millis());
#endif
    auto *display = bsp_display_start_with_config(&cfg);
    ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(bsp_display_lock(-1) ? ESP_OK : ESP_ERR_TIMEOUT);
    hc::init_lighting([](unsigned level){return bsp_display_brightness_set(int(level))==ESP_OK;},request_light);
    hc::view_start(submit,[](HoldIntent intent){
        xSemaphoreTake(guard,portMAX_DELAY);
        app->request_hold(intent,millis());
        xSemaphoreGive(guard);
    },request_net,save_csv,query_history,probe,manual_time,update_identity,nullptr,[](TimeSource source){
        WifiRequest req{};req.op=Operation::time_source;req.source=source;
        return source.valid() && request_net(req);
    },request_zone,[](int di,uint32_t version){
        xSemaphoreTake(guard,portMAX_DELAY);
        auto now=millis();
        bool ok=last_observation>=0 && now>=last_observation &&
            now-last_observation<=Contacts::limit_ms && app->confirm_tank(di,version);
        xSemaphoreGive(guard);return ok;
    },[](bool start) {
        xSemaphoreTake(guard,portMAX_DELAY);
        bool ok=(!start || app->screen().pin_sample.current(millis())==0) && app->input_test(start);
        xSemaphoreGive(guard);return ok;
    },request_timing);
    frame->as_of(millis());
    hc::view_refresh(*frame);
    esp_lv_adapter_touch_callbacks_t touch{};
    touch.custom_touch_read=touch_read;
    ESP_ERROR_CHECK(esp_lv_adapter_set_touch_callbacks(bsp_display_get_input_dev(),&touch));
    ESP_ERROR_CHECK(lv_timer_create(refresh,100,nullptr)?ESP_OK:ESP_ERR_NO_MEM);
    int lcd_w=lv_display_get_horizontal_resolution(display),lcd_h=lv_display_get_vertical_resolution(display);
    bsp_display_unlock();
    ESP_LOGI(tag,"HC7_LCD width=%d height=%d END",
             lcd_w,lcd_h);
#ifdef HC7_HEAP_STUDY
    heap_record(1,millis());
#endif
    ESP_ERROR_CHECK(xTaskCreate(health_task,"health",6144,nullptr,2,nullptr)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(time_task,"time",5120,nullptr,2,nullptr)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(network_task,"network",8192,nullptr,3,nullptr)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_LOGI(tag,"LCD ready, internal free %u, PSRAM free %u",
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    check_trial(lcd_w==1024 && lcd_h==600);
}

#include "journal.hpp"
#include "esp_random.h"
#include <time.h>
namespace {
// Audit records and sample windows must not share the backup decoder's peak stack.
[[gnu::noinline]] void append_audit(AuditWriter &decisions,Recorder &writer,int64_t &next_log) {
    LogItem entry{};
    bool writable=writer.permitted() && uxQueueMessagesWaiting(archive)<8;
    auto lost=decisions.lost();
    xSemaphoreTake(guard,portMAX_DELAY);
    bool pending=decisions.take(app->screen().log,entry,writable);
    xSemaphoreGive(guard);
    if(pending) decisions.append(entry,millis());
    if(pending || lost!=decisions.lost()) {
        xSemaphoreTake(guard,portMAX_DELAY);
        app->accounted(decisions.accounted());
        app->audit_state(isolated()?AuditState::unavailable:decisions.ready()?AuditState::ready:AuditState::failed,decisions.lost());
        xSemaphoreGive(guard);
    }
    if(pending || !writable || !decisions.ready()) next_log=millis()+250;
}
[[gnu::noinline]] void append_sample(Journal &file,Recorder &writer,uint32_t session) {
    PendingWindow item{};
    // Single consumer. Preserve FIFO order across an open failure without
    // reserving a second buffer or racing a producer for a free slot.
    if(xQueuePeek(archive,&item,pdMS_TO_TICKS(250))!=pdTRUE) return;
    auto result=AppendResult::not_started;
    if(writer.permitted()) {
        auto release=reader_releases();
        result=file.try_append(BSP_SD_MOUNT_POINT,session,item.sample,item.stamp,item.basis,nullptr,&writer);
        writer.attempted(millis(),result,release);
    }
    const bool consume=!keep_queued(result);
    xSemaphoreTake(guard,portMAX_DELAY);
    app->storage(writer.state());
    if(consume && xQueueReceive(archive,&item,0)==pdTRUE) app->archive_done(result,item.extra);
    if(archived(result)) bench.meters.written(item.sample);
    xSemaphoreGive(guard);
}
void store_task(void *) {
    auto result=sd_result;
    xSemaphoreGive(sd_initialized);
    if(result!=ESP_OK) {
        ESP_LOGW(tag,"SD not mounted: %s",esp_err_to_name(result));
        xSemaphoreTake(guard,portMAX_DELAY);
        app->storage(isolated()?Media::isolated:Media::missing);
        app->audit_state(AuditState::unavailable,0);
        xSemaphoreGive(guard);
        stacks.store.measure();
        vTaskDelete(nullptr);
        return;
    }
    Journal file;
    AuditWriter decisions;
    auto old=external<PastDecisions>();
    auto boot_block=PsramBlock<BootAudit>::allocate();
    if(auto mem=boot_block.get()) new(mem) BootAudit{};
    int64_t next_log=0;
    uint32_t session=esp_random();
    Recorder writer;
    for(;;) {
        xSemaphoreTake(guard,portMAX_DELAY);
        bool rollback=boot_trial.info.phase==BootPhase::reverting;
        xSemaphoreGive(guard);
        if(rollback) {vTaskDelay(pdMS_TO_TICKS(50));continue;}
        if(isolated()) {
            xSemaphoreTake(guard,portMAX_DELAY);
            if(app->screen().medium!=Media::isolated || metrics.disk_total) {
                metrics.disk_used=metrics.disk_total=0;++disk_revision;
                if(metrics.stamp) ++metrics.stamp;
            }
            app->storage(Media::isolated);
            app->audit_state(AuditState::unavailable,decisions.lost());
            xSemaphoreGive(guard);
        }
        struct StoreSession {
            StoreSession(){xSemaphoreTake(archive_gate,portMAX_DELAY);}
            ~StoreSession(){xSemaphoreGive(archive_gate);}
        } session_lock;
#if CONFIG_SECURE_SIGNED_ON_UPDATE
        // The single SD writer drains completed windows before the requested restart.
        xSemaphoreTake(guard,portMAX_DELAY);
        if(retry_storage) {
            writer.retry_now();decisions.retry_now();next_log=0;retry_storage=false;
        }
        const bool restart=restart_drain.commit(boot_trial.info.update,app->screen(),millis(),
                                                !uxQueueMessagesWaiting(archive));
        xSemaphoreGive(guard);
        if(restart) esp_restart();
#endif
        writer.released(reader_releases());
        if(writer.inspect(millis())) {
            const auto observed=Journal::probe();
            uint64_t total=0,avail=0;
            bool ok=esp_vfs_fat_info(BSP_SD_MOUNT_POINT,&total,&avail)==ESP_OK && total && avail<=total;
            if(ok) {
                struct stat st{};
                const char *dir=BSP_SD_MOUNT_POINT "/HC7LOG";
                if(card_stat(dir,&st)==0) ok=S_ISDIR(st.st_mode);
                else if(errno==ENOENT) {
                    AllocationLock allocation;
                    Staging writing;
                    ok=!isolated() && mkdir(dir,0755)==0;
                } else ok=false;
            }
            const bool accepted=file.capacity(writer,millis(),ok,avail,observed);
            xSemaphoreTake(guard,portMAX_DELAY);
            app->storage(writer.state());
            const bool usable=accepted && ok && readable(writer.state());
            metrics.disk_used=usable?total-avail:0;metrics.disk_total=usable?total:0;
            ++disk_revision;
            if(metrics.stamp) ++metrics.stamp;
            xSemaphoreGive(guard);
        }
        if(decisions.due(millis()) && readable(writer.state())) {
            auto initial=decisions.first();
            bool recovered=decisions.recover(BSP_SD_MOUNT_POINT,*old,millis(),boot_block.get());
            if(initial && recovered && !old->unresolved) boot_block.release();
            xSemaphoreTake(guard,portMAX_DELAY);
            app->accounted(decisions.accounted());
            if(initial && recovered) {old->lost=decisions.lost();app->past(*old);}
            else app->audit_state(recovered?AuditState::ready:AuditState::failed,decisions.lost());
            xSemaphoreGive(guard);
        }
        if(millis()>=next_log) append_audit(decisions,writer,next_log);
        installations->process(BSP_SD_MOUNT_POINT,writer.permitted());
        if(catalog_refresh) catalog_refresh->process(BSP_SD_MOUNT_POINT "/HC7MAP.BIN",readable(writer.state()));
        if(auto boot=boot_block.get();!isolated() && boot && !decisions.first() && boot->refresh(*old)) {
            old->lost=decisions.lost();
            old->state=decisions.ready()?AuditState::ready:AuditState::failed;
            xSemaphoreTake(guard,portMAX_DELAY);
            app->past(*old);
            xSemaphoreGive(guard);
            if(!old->unresolved) boot_block.release();
        }
        stacks.store.periodic();
        if(writer.defer()) {
            // Same bounded wait as an idle receive. Never hold the app guard.
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        append_sample(file,writer,session);
    }
}
}
