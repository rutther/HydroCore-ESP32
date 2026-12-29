// Keep one UTC half-open interval per plotted bin. Empty bins stay empty.
// Avoid re-scanning storage or consulting the live UI after a snapshot.
static bool csv_utc(int64_t ms,char (&s)[26]) {
    if(ms<=0) return false;
    time_t at=time_t(ms/1000);
    if(int64_t(at)!=ms/1000) return false;
    struct tm tm{};
#ifdef _WIN32
    if(gmtime_s(&tm,&at)) return false;
#else
    if(!gmtime_r(&at,&tm)) return false;
#endif
    if(strftime(s,20,"%Y-%m-%dT%H:%M:%S",&tm)!=19) return false;
    return snprintf(s+19,7,".%03dZ",int(ms%1000))==5;
}
static bool write_summary(const ChartCapture &c,Destination &d,bool (*cancel)()) {
    static constexpr const char *kinds[]={"mean","min","max","last"};
    bool period=c.content==Contents::period;
    int64_t step=period?c.range.until_ms-c.range.from_ms:c.step;
    // The end of each UTC bin is exactly the start of the next one.
    // csv_utc emits 24 bytes plus the terminator. Keep both comma-delimited
    // timestamps and the common step at the front of the existing row.
    constexpr size_t stamp=24, field=stamp+1, times=field*2;
    char when[26],buf[160];
    if(!csv_utc(c.range.from_ms,when))return false;
    buf[stamp]=buf[field+stamp]=',';
    int length=snprintf(buf+times,sizeof(buf)-times,"%lld,",(long long)step);
    if(length<=0 || size_t(length)>=sizeof(buf)-times)return false;
    const size_t prefix=times+size_t(length);
    const char *kind=kinds[unsigned(c.mode)];
    size_t kind_size=strlen(kind);
    for(int i=0;i<c.n;i++) {
        auto key=c.keys[i];
        const auto &f=lookup(key.protocol)->field[key.metric];
        // A built-in assignment via the union member starts the lifetime
        // of the implicit-lifetime labels array before any field is read.
        d.labels[i].field=&f;
        auto &label=d.labels[i];
        int n=snprintf(label.id,sizeof label.id,"%u,%u,",unsigned(key.address),unsigned(key.protocol));
        if(n<=0 || size_t(n)>=sizeof label.id)return false;
        const size_t k=strlen(f.key),title=strlen(f.title),unit=strlen(f.unit);
        if(prefix+n+k+title+unit+kind_size+4+28+2>sizeof buf)return false;
        label.len=uint8_t(n);label.key=uint8_t(k);label.title=uint8_t(title);label.unit=uint8_t(unit);
    }
    for(int j=0;j<(period?1:c.size);j++) {
        int64_t start=c.range.from_ms+j*step;
        int64_t end=c.range.until_ms-start<step?c.range.until_ms:start+step;
        memcpy(buf,when,stamp);
        if(!csv_utc(end,when))return false;
        memcpy(buf+field,when,stamp);
        if(c.n>int(d.limit) || (d.rows+c.n>d.limit && !d.begin())) return false;
        for(int i=0;i<c.n;i++) {
            if((d.job && d.job->stopped()) || (cancel && cancel())) return false;
            const auto &label=d.labels[i];
            const auto &f=*label.field;
            memcpy(buf+prefix,label.id,label.len);
            size_t used=prefix+label.len;
            auto append=[&](const char *text,size_t count) {
                memcpy(buf+used,text,count);
                used+=count;buf[used++]=',';
            };
            append(f.key,label.key);append(f.title,label.title);
            append(f.unit,label.unit);append(kind,kind_size);
            double value=period?c.whole[i]:c.reading(i,j);
            if(isinf(value))return false;
            if(isfinite(value)) {
                int n=snprintf(buf+used,sizeof(buf)-used,period?"%.17g":"%.9g",value);
                if(n<=0 || size_t(n)+2>sizeof(buf)-used)return false;
                used+=size_t(n);
            }
            buf[used++]='\r';buf[used++]='\n';
            if(!stream_file(buf,used,&d))return false;
            ++d.lines;
        }
        if(d.job) d.job->advance(uint32_t(d.lines));
    }
    return true;
}
static bool selected_window(const Stored &entry,void *ctx) {
    auto &d=*static_cast<Destination*>(ctx);
    const auto &filter=*d.chart;
    const auto &sensor=entry.snap.sensor;
    unsigned matched=0;
    for(int i=0;i<filter.n;i++) {
        auto k=filter.keys[i];
        if(k.address==sensor.address && k.protocol==sensor.protocol && (sensor.selected&(1u<<k.metric))) {
            matched|=1u<<k.metric;
            d.scanned[i].add(entry);
        }
    }
    matched&=sensor.selected;
    if(!matched) return true;
    auto selected=entry;
    selected.snap.sensor.selected=uint8_t(matched);
    selected.snap.window.alarm={};
    if(!file_window(selected,ctx)) return false;
    ++d.selected;
    return true;
}
