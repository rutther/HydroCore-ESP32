// Only signed application builds have an installer. Shared worker with CSV, never the LVGL task.
#if CONFIG_SECURE_SIGNED_ON_UPDATE
#if !CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT || !CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME || CONFIG_SECURE_BOOT
#error "Use the dedicated software-signed 7B build"
#endif
static_assert(sizeof(esp_app_desc_t)==256 && offsetof(esp_app_desc_t,app_elf_sha256)==144 &&
    offsetof(esp_app_desc_t,version)==16 && offsetof(esp_app_desc_t,project_name)==48);
static_assert(sizeof(esp_image_header_t)==24 && offsetof(esp_image_header_t,chip_id)==12 &&
    ESP_CHIP_ID_ESP32P4==0x12 && sizeof(esp_image_segment_header_t)==8);
static Candidate preview_image;
static RestartDrain restart_drain;
static bool retry_storage;
static Install maintenance_check() { // guard held
    auto &d=app->screen();
    app->latch_outputs(check_outputs());
    if(d.pin_sample.current(millis())!=0 || !prefs) return Install::locked;
    if(isolated()) return Install::storage;
    return maintenance_ready(d,boot_trial.info,metrics,net.sharing || streaming,
                             discovery.busy || file_status.state==FileState::writing);
}
static bool update_request(Request r,const RestartReceipt &seen) {
    if(xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    auto &u=boot_trial.info.update;
    const auto &d=app->screen();
    bool ok=d.accept_update(u,r,seen);
    if(ok) {
        if(r==Request::close) u={};
        else if(r==Request::retry_media) retry_storage=true;
        else if(r==Request::restart || r==Request::acknowledge)
            ok=restart_drain.begin(u,d,r,seen,millis());
        else {
            auto error=maintenance_check();
            if(error!=Install::idle) u.state=error;
            else {
                FileJob job{{},true,r==Request::install};
                u.progress=0;
                u.state=job.write?Install::writing:Install::checking;
                if(!copies || xQueueSend(copies,&job,0)!=pdTRUE) u.state=Install::busy;
            }
        }
    }
    xSemaphoreGive(guard);
    return ok;
}
static const esp_partition_t *inactive_slot() {
    auto a=esp_ota_get_running_partition();
    auto b=esp_ota_get_next_update_partition(nullptr);
    auto slot=[](const esp_partition_t *p) {
        return p && p->type==ESP_PARTITION_TYPE_APP && p->size==Candidate::capacity &&
            ((p->subtype==ESP_PARTITION_SUBTYPE_APP_OTA_0 && p->address==0x20000) ||
             (p->subtype==ESP_PARTITION_SUBTYPE_APP_OTA_1 && p->address==0xc20000));
    };
    esp_ota_img_states_t state=ESP_OTA_IMG_UNDEFINED;
    return slot(a) && slot(b) && a->address!=b->address && esp_ota_get_boot_partition()==a &&
        esp_ota_get_state_partition(a,&state)==ESP_OK && state==ESP_OTA_IMG_VALID?b:nullptr;
}
struct OtaSlot {
    const esp_partition_t *dest;
    esp_ota_handle_t handle;
    unsigned last;
    bool start(size_t n) {return n<=dest->size && esp_ota_begin(dest,OTA_WITH_SEQUENTIAL_WRITES,&handle)==ESP_OK;}
    bool write(const uint8_t *buf,size_t n) {return esp_ota_write(handle,buf,n)==ESP_OK;}
    void abort() {esp_ota_abort(handle);}
    void progress(unsigned value) {
        if(value==last) return;
        last=value;
        xSemaphoreTake(guard,portMAX_DELAY);
        boot_trial.info.update.progress=value;
        xSemaphoreGive(guard);
        vTaskDelay(1);
    }
    Install finish(const Candidate &c) {
        if(esp_ota_end(handle)!=ESP_OK) return Install::signature;
        esp_app_desc_t desc{};
        if(esp_ota_get_partition_description(dest,&desc)!=ESP_OK || memcmp(&desc,c.prefix+32,sizeof(desc)) ||
           inactive_slot()!=dest) return Install::partition;
        xSemaphoreTake(guard,portMAX_DELAY);
        auto err=maintenance_check();
        auto before=app->stamp();
        xSemaphoreGive(guard);
        if(err!=Install::idle) return err;
        TrialNote staged{};
        staged.stage(esp_app_get_description()->app_elf_sha256,desc.app_elf_sha256,before);
        if(!write_transfer(staged)) return Install::note;
        if(isolated()) return Install::storage;
        esp_ota_img_states_t state=ESP_OTA_IMG_UNDEFINED;
        if(esp_ota_set_boot_partition(dest)!=ESP_OK || esp_ota_get_boot_partition()!=dest ||
           esp_ota_get_state_partition(dest,&state)!=ESP_OK || state!=ESP_OTA_IMG_NEW) return Install::uncertain;
        return Install::staged;
    }
};
static Install read_package(bool install) {
    if(isolated()) return Install::storage;
    const auto *dest=inactive_slot();
    if(!dest) return Install::partition;
    const char *path=BSP_SD_MOUNT_POINT "/HC7B.BIN";
    struct stat s{};
    if(card_stat(path,&s)) return errno==ENOENT?Install::missing:Install::io;
    if(!S_ISREG(s.st_mode) || s.st_size<8192 || uint64_t(s.st_size)>dest->size) return Install::invalid;
    CardInput input{fopen(path,"rb")};
    Candidate current{};
    current.bytes=size_t(s.st_size);
    if(!input.read(current.prefix,sizeof(current.prefix))) return Install::io;
    const auto *desc=esp_app_get_description();
    auto result=current.inspect(boot_trial.info.version,desc->app_elf_sha256);
    if(result!=Install::preview) return result;
    if(!install) {
        if(!input.close()) return Install::io;
        preview_image=current;return result;
    }
    OtaSlot slot{dest,0,0};
    auto buf=static_cast<uint8_t *>(heap_caps_malloc(4096,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    if(!buf) return Install::busy;
    result=transfer(preview_image,current,input,slot,buf,4096);
    heap_caps_free(buf);
    return result;
}
static void process_package(bool install) {
    auto result=read_package(install);
    xSemaphoreTake(guard,portMAX_DELAY);
    auto &u=boot_trial.info.update;
    if(isolated() && (result==Install::preview || result==Install::missing ||
                      result==Install::io || result==Install::changed)) result=Install::storage;
    if(result==Install::preview) snprintf(u.version,sizeof(u.version),"%.14s",preview_image.version());
    u.state=result;
    xSemaphoreGive(guard);
}
#endif
