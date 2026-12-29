// Called from the network worker. Only that task owns "time_src" in NVS.
static TimeLink restore_time() {
    SourceImage image{};
    size_t len=sizeof(image);
    TimeLink link{};
    auto err=prefs?nvs_get_blob(prefs,"time_src",&image,&len):ESP_FAIL;
    if(err==ESP_ERR_NVS_NOT_FOUND) return link;
    if(err!=ESP_OK || len!=sizeof(image) || !image.unpack(link.source)) {
        link.source={TimeMode::off,{}};
        link.save=TimeSave::damaged;
    }
    return link;
}
static void store_time(const TimeSource &source) {
    if(!source.valid()) return;
    auto value=SourceImage::pack(source);
    xSemaphoreTake(guard,portMAX_DELAY);
    net.time.accepts=false;
    net.time.save=TimeSave::pending;
    ++net.time.revision;
    xSemaphoreGive(guard);
    bool ok=prefs && nvs_set_blob(prefs,"time_src",&value,sizeof(value))==ESP_OK &&
            nvs_commit(prefs)==ESP_OK;
    auto actual=restore_time();
    ok=ok && actual.save!=TimeSave::damaged && actual.source==source;
    xSemaphoreTake(guard,portMAX_DELAY);
    if(!ok || !(net.time.source==source)) device_clock.remove_source(millis());
    net.time.source=ok?source:TimeSource{TimeMode::off,{}};
    net.time.save=ok?TimeSave::ok:TimeSave::error;
    xSemaphoreGive(guard);
}
// Resolve only the public pool. A blocked DNS request must not delay disconnect, revoke or acquisition.
static bool numeric_server(const TimeSource &src,char (&ip)[16]) {
    if(!src.valid() || src.mode==TimeMode::off) return false;
    if(src.mode==TimeMode::local) {memcpy(ip,src.ip,sizeof(ip));return true;}
    addrinfo hint{},*answer=nullptr;
    hint.ai_family=AF_INET;hint.ai_socktype=SOCK_DGRAM;
    if(getaddrinfo(src.name(),nullptr,&hint,&answer)!=0 || !answer) return false;
    auto addr=reinterpret_cast<const sockaddr_in*>(answer->ai_addr);
    bool ok=addr && inet_ntop(AF_INET,&addr->sin_addr,ip,sizeof(ip));
    freeaddrinfo(answer);
    return ok;
}
static void time_task(void*) {
    static char address[16];
    bool started=false;
    uint32_t generation=0;
    int64_t next=0;
    for(;;) {
        stacks.ntp.periodic();
        vTaskDelay(pdMS_TO_TICKS(500));
        xSemaphoreTake(guard,portMAX_DELAY);
        auto state=net.time;
        bool online=net.link==Link::online;
        xSemaphoreGive(guard);
        if(!online || generation!=state.revision) {
            if(started) esp_netif_sntp_deinit();
            started=false;generation=state.revision;next=0;
        }
        if(started || !state.current(generation,online) || millis()<next) continue;
        if(!numeric_server(state.source,address)) {next=millis()+30000;continue;}
        xSemaphoreTake(guard,portMAX_DELAY);
        bool active=net.time.current(generation,net.link==Link::online);
        xSemaphoreGive(guard);
        if(!active) continue;
        esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG(address);
        cfg.sync_cb=sync_clock;cfg.wait_for_sync=false;
        started=esp_netif_sntp_init(&cfg)==ESP_OK;
        xSemaphoreTake(guard,portMAX_DELAY);
        net.time.accepts=started && net.time.current(generation,net.link==Link::online);
        xSemaphoreGive(guard);
        next=millis()+30000;
    }
}
