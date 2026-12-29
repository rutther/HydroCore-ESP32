// Passive serial evidence. Snapshot only counters, never config strings or credentials.
static_assert(int(Pause::active)==0 && int(Pause::manual)==1 &&
              int(Pause::gap)==2 && int(Pause::unreadable)==3 &&
              int(Pause::pins)==4 && int(Pause::command)==5 && int(Pause::configuration)==6 &&
              int(PauseWrite::idle)==0 && Contacts::limit_ms==250,
              "Review serial capture protocol before changing hold semantics");
struct Bench {
    unsigned ui,one,two,release,touch_errors,observations,gap;
    unsigned good,bad;
    unsigned boot_hold,boot_pins,hold_errors;
    uint8_t abnormal_holds;
    bool bus;
    MeterEvidence meters;
};
static Bench bench{};
#ifdef HC7_HEAP_STUDY
// heap_caps_get_info walks the blocks under a heap lock. Never call it in the
// acquisition loop, the output path, or with the application mutex held.
static void heap_record(unsigned phase,long long ms) {
    const auto start=esp_timer_get_time();
    multi_heap_info_t in{},dma{},ext{};
    heap_caps_get_info(&in,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    heap_caps_get_info(&dma,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA|MALLOC_CAP_8BIT);
    heap_caps_get_info(&ext,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    const auto cost=esp_timer_get_time()-start;
    ESP_LOGI(tag,"HC7_MEM phase=%u ms=%lld ifree=%u imin=%u iblock=%u dfree=%u dmin=%u dblock=%u pfree=%u pmin=%u pblock=%u us=%lld END",
        phase,ms,unsigned(in.total_free_bytes),unsigned(in.minimum_free_bytes),unsigned(in.largest_free_block),
        unsigned(dma.total_free_bytes),unsigned(dma.minimum_free_bytes),unsigned(dma.largest_free_block),
        unsigned(ext.total_free_bytes),unsigned(ext.minimum_free_bytes),unsigned(ext.largest_free_block),(long long)cost);
}
#endif
static TaskHandle_t io_worker,di_worker;
static void boot_record(uint8_t mask) {
    esp_chip_info_t chip{};
    esp_chip_info(&chip);
    auto desc=esp_app_get_description();
    char hash[65];
    for(unsigned i=0;i<32;i++) snprintf(hash+i*2,3,"%02x",desc->app_elf_sha256[i]);
    uint32_t flash=0;
    if(esp_flash_get_physical_size(nullptr,&flash)!=ESP_OK) flash=0;
    ESP_LOGI(tag,"HC7_BOOT elf=%s rev=%u flash=%u psram=%u reset=%d lock=%d pins=%u END",
        hash,unsigned(chip.revision),unsigned(flash),
        unsigned(heap_caps_get_total_size(MALLOC_CAP_SPIRAM)),int(esp_reset_reason()),int(mask==0),unsigned(mask));
}
static void snapshot_record() {
    xSemaphoreTake(guard,portMAX_DELAY);
    auto b=bench;
    auto &d=app->screen();
    Sensor sensors[slots];memcpy(sensors,d.config.sensors,sizeof(sensors));
    unsigned pins=d.pin_fault,written=d.records,missed=d.lost,c1=d.changes[0],c2=d.changes[1];
    auto passes=d.inputs.passes;
    auto pair_start=d.inputs.completed_start;
    int media=int(d.medium),fault=d.config_fault,paused=d.decision.stopped;
    const auto hold=d.hold;
    long long now=millis();
    unsigned age=d.pin_sample.current(now)<0?UINT32_MAX:unsigned(now-d.pin_sample.ms);
    xSemaphoreGive(guard);
    char detail[MeterEvidence::capacity];b.meters.describe(sensors,detail);
    stacks.health.measure();
    unsigned stack_di=uxTaskGetStackHighWaterMark(di_worker);
    unsigned stack_io=uxTaskGetStackHighWaterMark(io_worker);
    unsigned mem=heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT|MALLOC_CAP_INTERNAL);
#ifdef HC7_HEAP_STUDY
    heap_record(2,now);
#endif
    ESP_LOGI(tag,"HC7_RUN ms=%lld ui=%u one=%u two=%u up=%u err=%u di=%u gap=%u c1=%u c2=%u paired=%u pair_start=%lld bus=%d ok=%u bad=%u media=%d saved=%u lost=%u fault=%d paused=%d boot_hold=%u boot_pins=%u hold=%u hold_write=%u hold_err=%u hold_seen=%u pin_age=%u pins=%u ram=%u di_stack=%u io_stack=%u main=%u lcd=%u sd=%u trend=%u csv=%u net=%u ntp=%u health=%u live=%u web=%u epoch=%u meters=%s END",
        now,b.ui,b.one,b.two,b.release,b.touch_errors,b.observations,b.gap,c1,c2,unsigned(passes),(long long)pair_start,int(b.bus),
        b.good,b.bad,media,written,missed,fault,paused,b.boot_hold,b.boot_pins,
        unsigned(hold.reason),unsigned(hold.write),b.hold_errors,unsigned(b.abnormal_holds),age,pins,mem,stack_di,stack_io,
        stacks.main.value(),stacks.ui.value(),stacks.store.value(),stacks.trend.value(),stacks.copy.value(),
        stacks.network.value(),stacks.ntp.value(),stacks.health.value(),stacks.live.value(),stacks.download.value(),b.meters.epoch,detail);
}
