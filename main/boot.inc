// Included by main.cpp after bench counters are declared.
#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "The 7B maintenance path requires rollback in the matching bootloader"
#endif
static Trial boot_trial;
static bool previous_ok;
static TrialNote transfer_note;
static Transfer continuity=Transfer::missing;
static bool write_transfer(const TrialNote &value) {
    TrialNote actual{};
    size_t n=sizeof(actual);
    return prefs && nvs_set_blob(prefs,"ota_note",&value,sizeof(value))==ESP_OK &&
        nvs_commit(prefs)==ESP_OK && nvs_get_blob(prefs,"ota_note",&actual,&n)==ESP_OK &&
        n==sizeof(actual) && !memcmp(&actual,&value,n);
}
static void retire_transfer() {
    if(prefs && (nvs_erase_key(prefs,"ota_note")!=ESP_OK || nvs_commit(prefs)!=ESP_OK))
        ESP_LOGW(tag,"could not retire OTA note");
}
static void recover_transfer() {
    size_t n=sizeof(transfer_note);
    if(!prefs || nvs_get_blob(prefs,"ota_note",&transfer_note,&n)!=ESP_OK || n!=sizeof(transfer_note)) return;
    auto &f=boot_trial.info;
    auto other=esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t desc{};
    if(!other || esp_ota_get_partition_description(other,&desc)!=ESP_OK) return;
    auto running=esp_app_get_description()->app_elf_sha256;
    if(f.phase==BootPhase::testing) {
        auto result=transfer_note.enter(desc.app_elf_sha256,running,app->stamp());
        if(result!=Transfer::missing && write_transfer(transfer_note)) continuity=result;
        return;
    }
    if(!f.known) return;
    esp_ota_img_states_t state=ESP_OTA_IMG_UNDEFINED;
    if(esp_ota_get_state_partition(other,&state)!=ESP_OK) return;
    auto receipt=transfer_note.result(running,desc.app_elf_sha256,
        state==ESP_OTA_IMG_INVALID,state==ESP_OTA_IMG_ABORTED);
    if(receipt!=TrialReceipt::none) {
        f.receipt=receipt;
        f.phase=BootPhase::restored;
        retire_transfer();
    }
}
static void identify_image() {
    const auto part=esp_ota_get_running_partition();
    const auto desc=esp_app_get_description();
    auto &f=boot_trial.info;
    snprintf(f.version,sizeof(f.version),"%.32s",desc->version);
    snprintf(f.slot,sizeof(f.slot),"%.11s",part?part->label:"?");
    for(int i=0;i<6;i++) snprintf(f.build+i*2,3,"%02x",desc->app_elf_sha256[i]);
    esp_ota_img_states_t state=ESP_OTA_IMG_UNDEFINED;
    f.known=part && esp_ota_get_state_partition(part,&state)==ESP_OK && state==ESP_OTA_IMG_VALID;
    if(state==ESP_OTA_IMG_PENDING_VERIFY) {
        previous_ok=esp_ota_check_rollback_is_possible();
        auto other=esp_ota_get_next_update_partition(nullptr);
        esp_app_desc_t older{};
        previous_ok=previous_ok && other && esp_ota_get_partition_description(other,&older)==ESP_OK;
        if(previous_ok && release_id(older.version,sizeof(older.version)))
            snprintf(f.previous,sizeof(f.previous),"%.14s",older.version);
        boot_trial.begin(millis());
        if(!previous_ok) boot_trial.info.blocker=Blocker::previous;
    }
    ESP_LOGI(tag,"7B slot %s build %s trial %d fallback %d",f.slot,f.build,int(f.blocking()),int(previous_ok));
}
static bool choose_boot(bool accept) {
    if(xSemaphoreTake(guard,pdMS_TO_TICKS(40))!=pdTRUE) return false;
    auto ok=boot_trial.choose(accept);
    xSemaphoreGive(guard);
    return ok;
}
HC7_COMPACT static void check_trial(bool lcd_ok) {
    unsigned ui=0,di=0;
    for(;;) {
        xSemaphoreTake(guard,portMAX_DELAY);
        if(boot_trial.info.phase!=BootPhase::testing) {xSemaphoreGive(guard);return;}
        auto &d=app->screen();
        app->latch_outputs(check_outputs());
        auto ok=Startup{previous_ok,lcd_ok && bench.ui!=ui,!d.config_fault && prefs!=0,
            !d.pin_fault && d.pin_sample.current(millis())==0,bench.bus,bench.observations!=di &&
            bench.gap<=Contacts::limit_ms,!isolated() && d.medium==Media::writable && !d.lost,maintenance_state(d),continuity};
        ui=bench.ui;di=bench.observations;
        boot_trial.tick(millis(),ok);
        auto phase=boot_trial.info.phase;
        bool expired=boot_trial.info.expired;
        xSemaphoreGive(guard);
        if(phase!=BootPhase::testing) {
            if(phase==BootPhase::service) return;
            bool keep=phase==BootPhase::accepting;
            auto result=ESP_FAIL;
            if(keep) result=esp_ota_mark_app_valid_cancel_rollback();
            else if(xSemaphoreTake(archive_gate,pdMS_TO_TICKS(4000))==pdTRUE) {
                if(continuity!=Transfer::missing) {
                    transfer_note.mark(expired?Progress::timeout:Progress::manual);
                    if(!write_transfer(transfer_note)) ESP_LOGW(tag,"rollback reason could not be recorded");
                }
                result=esp_ota_mark_app_invalid_rollback_and_reboot();
                xSemaphoreGive(archive_gate);
            }
            // IDF only returns from rollback on failure. Verify the new state before reporting success.
            esp_ota_img_states_t state=ESP_OTA_IMG_UNDEFINED;
            bool verified=keep && result==ESP_OK &&
                esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK && state==ESP_OTA_IMG_VALID;
            xSemaphoreTake(guard,portMAX_DELAY);
            boot_trial.finish(verified);
            boot_trial.info.known=verified;
            xSemaphoreGive(guard);
            if(verified) retire_transfer();
            ESP_LOGI(tag,"7B trial confirmed %d",int(verified));
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
