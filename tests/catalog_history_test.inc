// The same card is booted without HC7MAP, then its exact library is added.
static void catalog_history_tests(Catalog &source,const uint8_t *raw,Stored sample) {
    static Catalog empty;
    static TimeIndex cache{};
    static PastDecisions past{};
    empty.read(nullptr,nullptr);
    constexpr int64_t utc=1700000000000LL;
    sample.epoch_ms=utc;
    const auto record=encode_entry(sample);
    auto out=fopen("restore/HC7LOG/00000001.HC7","wb");
    assert(out);
    for(int i=0;i<128;i++) assert(fwrite(&record,sizeof record,1,out)==1);
    assert(!fclose(out));
    auto collect=[](const Stored &s,void*) {
        assert(s.snap.sensor.protocol==Protocol(8) && s.snap.sensor.address==1);
        return true;
    };
    AuditFile previous;
    LogItem item{1000,Decision::running,1,1,{1,-1},false,Pause::active,Load::pump,0,0,0};
    assert(previous.load("restore",past) && previous.append(item));
    auto extra=item;
    extra.proof={{{1,Protocol(8),0,0,8,9,21}},Trigger::all,1,1,0};
    assert(previous.append(extra));
    catalog=&empty;
    Report report{},cold{};
    Span window{utc,utc+1};
    // Directory, file, first 8 KiB, second 8 KiB. Publish between records
    // 64 and 65, while a streaming export already owns its response.
    static Catalog concurrent;
    concurrent.read(nullptr,nullptr);
    static const uint8_t *library_bytes;
    static unsigned calls;
    library_bytes=raw;calls=0;catalog=&concurrent;
    auto publish=[](){
        if(++calls==4) assert(concurrent.append(library_bytes,658)==CatalogResult::additions);
        return false;
    };
    uint64_t rows=0;
    auto send=[](const char*,size_t,void*){return true;};
    assert(csv("restore",window,send,nullptr,report,publish,&rows));
    fprintf(stderr,"mid-export: calls=%u records=%u bad=%u rows=%llu\n",calls,report.records,report.corrupt,(unsigned long long)rows);
    assert(concurrent.size()==2 && !report.records && report.corrupt==128 && !rows);
    assert(csv("restore",window,send,nullptr,report,nullptr,&rows));
    assert(report.records==128 && !report.corrupt && rows>=128);
    catalog=&empty;
    assert(visit("restore",window,collect,nullptr,report,nullptr,&cache));
    assert(report.records==0 && report.corrupt==128);
    AuditFile boot;
    static BootAudit snapshot;
    assert(boot.load("restore",past,&snapshot) && past.history.used==1);
    assert(!past.damaged && past.unresolved==1 && !snapshot.refresh(past));
    assert(past.gaps[0].protocol==8 && past.gaps[0].address==1 && !past.gaps[1].protocol);
    const bool appended=boot.append(item);
    assert(empty.append(raw,658)==CatalogResult::additions);
    assert(snapshot.refresh(past) && !past.damaged && !past.unresolved);
    {
        static BootAudit trial;
        trial=snapshot;trial.models=0;
        trial.slots[1][8]^=1;
        assert(trial.refresh(past) && past.damaged==1 && past.history.used==1 && past.missing_slots==1);
        snapshot.models=0;
        assert(snapshot.refresh(past) && !past.damaged && !past.missing_slots);
    }
    assert(past.history.used==2 && past.history.at(0).batch==1);
    assert(!past.gaps[0].protocol);
    assert(!snapshot.refresh(past));
    assert(visit("restore",window,collect,nullptr,report,nullptr,&cache));
    assert(visit("restore",window,collect,nullptr,cold));
    AuditFile restart;
    assert(restart.load("restore",past));
    fprintf(stderr,"hot reload: indexed=%u cold=%u bad=%u appended=%d previous=%d\n",
            report.records,cold.records,report.corrupt,appended,past.history.used);
    assert(cold.records==128 && report.records==cold.records && !report.corrupt);
    assert(appended && past.history.used==3 && past.history.at(0).batch==2);
    assert(past.history.at(1).proof.row[0].protocol==Protocol(8));
    // Same numeric id, wrong instrument definition. Nothing may be relabelled.
    source.entries[0].identity++;
    catalog=&source;
    assert(restart.load("restore",past) && past.unresolved==1 && past.history.used==2);
    assert(past.gaps[1].protocol==8 && past.gaps[1].batch==1 && !past.gaps[0].protocol);
    assert(visit("restore",window,collect,nullptr,cold) && !cold.records && cold.corrupt==128);
    source.entries[0].identity--;
    // Every slot needs a missing protocol; a full turn must not replace the
    // previous-boot snapshot with data written in this boot.
    for(int i=0;i<AuditFile::limit;i++) {extra.ms=2000+i;assert(restart.append(extra));}
    static Catalog later;
    later.read(nullptr,nullptr);
    catalog=&later;
    assert(boot.load("restore",past,&snapshot) && past.unresolved==AuditFile::limit);
    assert(!past.history.used && !past.damaged);
    assert(past.gaps[29].ms==2034 && past.gaps[0].ms==2063);
    for(int i=0;i<AuditFile::limit;i++) assert(boot.append(item));
    assert(later.append(raw,658)==CatalogResult::additions);
    // A bit flip in a retained sequence must not remove the decision silently.
    for(int slot=0;slot<AuditFile::limit;slot++) {
        auto trial=snapshot;
        trial.slots[slot][8+slot/8]^=1u<<(slot%8);
        assert(trial.refresh(past) && past.recovered==63 && past.damaged==1 && !past.unresolved && !past.missing_slots && past.history.used==DecisionLog::capacity);
        trial=snapshot;
        memset(trial.slots[slot],0,sizeof trial.slots[slot]);
        assert(trial.refresh(past) && past.recovered==63 && past.damaged==1 && !past.unresolved && !past.missing_slots && past.history.used==DecisionLog::capacity);
    }
    auto stale=snapshot;
    // Retain a CRC-valid, older generation at one ring position.
    stale.newest+=AuditFile::limit;
    assert(stale.refresh(past) && !past.recovered && !past.damaged && !past.history.used && !past.unresolved);
    auto hole=snapshot;
    hole.present[1]&=~(1u<<31);
    memset(hole.slots[63],0,sizeof hole.slots[63]);
    hole.damaged=1;
    assert(hole.refresh(past) && past.damaged==1 && !past.unresolved);
    puts("PASS boot sequence, erased slot, older generation, existing hole counted once");
    assert(snapshot.refresh(past) && past.history.used==DecisionLog::capacity && past.recovered==64);
    snapshot.models=0;
    assert(snapshot.refresh(past) && !past.recovered);
    puts("PASS recovered count 63 damaged, 0 expired, 64 restored, 0 replay");
    assert(!past.unresolved && !past.damaged && past.history.at(0).ms==2063);
    assert(past.history.at(29).ms==2034 && past.history.at(0).batch==3);
    assert(restart.load("restore",past) && past.history.at(0).batch==4);
    catalog=&source;
    puts("PASS: 128 restored windows, mismatched identity, missing audit tail and full boot-ring turnover");
}
