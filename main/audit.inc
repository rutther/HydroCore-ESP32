#include "compact.hpp"
// One aligned slot per decision. CRC and slot position must both agree.
using Block=uint8_t[512];
static bool audit_header(const Block &b) {
    return !memcmp(b,"HC7AUD01",8) && get(b+8)==AuditFile::limit &&
        get(b+508)==checksum(b,508);
}
// Validate the full slot before accepting its prefix. Continue from the
// same running sum so an unrecognised, nonzero tail remains covered too.
template<size_t N> static bool audit_decode(const uint8_t (&b)[N],int slot,uint64_t &seq,LogItem &v,
        const uint8_t **unresolved=nullptr,uint32_t *prefix_crc=nullptr) {
    static_assert(N==512 || N==BootAudit::span+4);
    auto n=get(b+8,8);
    bool exact=!memcmp(b,"HCA5",4);
    bool strict=!memcmp(b,"HCA4",4);
    bool filtered=exact || (strict && b[49]) || !memcmp(b,"HCA3",4);
    bool detailed=strict || filtered || !memcmp(b,"HCA2",4);
    if((!detailed && memcmp(b,"HCA1",4)) || !n || n>=INT64_MAX || (n-1)%AuditFile::limit!=unsigned(slot))
        return false;
    const auto prefix=checksum(b,BootAudit::span);
    uint32_t crc=prefix;
    if constexpr(N==512)crc=extend_checksum(prefix,b+BootAudit::span,N-4-BootAudit::span);
    if(get(b+N-4)!=crc) return false;
    if(prefix_crc)*prefix_crc=prefix;
    if(!get(b+4) || get(b+16,8)>INT64_MAX || get(b+24,8)>=4102444800000LL ||
       b[32]>unsigned(Decision::collecting) || b[33]<1 || b[33]>plans || !b[34] || b[34]>=(1u<<channels) ||
       b[35]>2 || b[36]>2 || b[37]>1 || b[38]>unsigned(N==512?Pause::command:Pause::configuration) || b[39]>unsigned(Load::other) || b[40]>15)
        return false;
    seq=n;
    v={int64_t(get(b+16,8)),Decision(b[32]),b[33],b[34],{int8_t(b[35]-1),int8_t(b[36]-1)},
       bool(b[37]),Pause(b[38]),Load(b[39]),int64_t(get(b+24,8)),uint32_t(get(b+4)),b[40],uint32_t(get(b+41)),b[45]};
    // Old readers retain a safe fallback and can still read the full ring.
    // The extension is meaningful only under a verified full-slot CRC.
    if constexpr(N==512)
        if(v.pause==Pause::unreadable && !memcmp(b+BootAudit::span,"HCSTOP01",8))
            v.pause=Pause::configuration;
    if(detailed) {
        auto &proof=v.proof;
        proof.kind=Trigger(b[46]);proof.count=b[47];proof.met=b[48];proof.sustain=uint16_t(get(b+50,2));
        if(!proof.count || proof.count>criteria || filtered!=(b[49]!=0)) return false;
        proof.reduction.code=b[49];
        if(!proof.reduction.valid() || proof.reduction.displayed()!=exact) return false;
        for(int j=0;j<proof.count;++j) {
            auto q=b+52+j*16;
            auto &r=proof.row[j];
            if(filtered) for(unsigned i=0;i<proof.reduction.count();++i) {
                auto bits=uint32_t(get(b+100+40*j+4*i));
                memcpy(&proof.inputs[j][i],&bits,4);
            }
            if(q[1]>3) {
                const auto stamp=get(b+220+j*4);
                if(!stamp || q[1]>=64 || q[2]>=4) return false;
                if(stamp!=model_stamp(Protocol(q[1]))) {
                    // Header, physical position and CRC have already passed.
                    // Reserve the slot even when its meaning is unavailable.
                    if(unresolved) *unresolved=q;
                    return false;
                }
            }
            r.address=q[0];r.protocol=Protocol(q[1]);r.metric=q[2];r.comparison=q[3];
            auto a=uint32_t(get(q+4)),x=uint32_t(get(q+8));
            memcpy(&r.trip,&a,4);memcpy(&r.value,&x,4);r.age_ms=uint32_t(get(q+12));
        }
        if(!exact && proof.has_strict()!=strict) return false;
    }
    return v.mapping_valid();
}
// Inspect every condition, including any after the first unavailable one.
// Only CRC-checked slots with a bounded proof count reach this function.
template<size_t N> static void audit_requirements(const uint8_t (&b)[N],PastDecisions &out) {
    static_assert(N==512 || N==BootAudit::span+4);
    for(unsigned j=0;j<b[47];j++) {
        auto code=b[53+16*j];
        if(code<=3 || code>=64) continue;
        auto stamp=uint32_t(get(b+220+4*j));
        if(!stamp || stamp==model_stamp(Protocol(code))) continue;
        if(out.required[code] && out.required[code]!=stamp) out.conflicting|=uint64_t(1)<<code;
        out.required[code]=stamp;
    }
}
static_assert(sizeof(Catalog::entries)/sizeof(Instrument)<=UINT8_MAX);
HC7_COMPACT bool BootAudit::refresh(PastDecisions &out) {
    auto count=catalog?catalog->size():0u;
    if(count==models) return false;
    models=count;
    out.history={};out.damaged=damaged;out.unresolved=0;out.recovered=0;
    memset(out.required,0,sizeof out.required);
    out.conflicting=0;out.models=count;out.recoverable=true;
    memset(out.gaps,0,sizeof out.gaps);
    unsigned pos=0,broken=0;
    out.missing_slots=0;
    auto damage=[&](){
        const unsigned slot=pos+broken++;
        if(slot<DecisionLog::capacity)out.missing_slots|=1u<<slot;
        ++out.damaged;
    };
    for(uint64_t n=newest;n && newest-n<AuditFile::limit;n--) {
        int i=int((n-1)%AuditFile::limit);
        if(get(slots[i]+8,8)!=n) {
            // A valid sector can be from an older turn. Only a changed
            // image of an originally retained slot counts as new damage.
            if((present[i/32] & (1u<<(i%32))) &&
                    get(slots[i]+span)!=checksum(slots[i],span)) damage();
            continue;
        }
        LogItem item{};uint64_t check=0;const uint8_t *missing=nullptr;
        const uint32_t bit=1u<<(i%32);
        if(audit_decode(slots[i],i,check,item,&missing)) {
            // Only previously undecodable records from the same retained
            // generation count. A missing, damaged or expired slot never does.
            if(waiting[i/32]&bit)++out.recovered;
            waiting[i/32]&=~bit;
            if(out.history.used<DecisionLog::capacity) out.history.add(item);
            ++pos;
        }
        else if(missing) {
            waiting[i/32]|=bit;
            ++out.unresolved;out.gap(pos++,item,missing[1],missing[0]);
            audit_requirements(slots[i],out);
        }
        else damage();
    }
    // Never displace a readable row or reinterpret protocol gaps.
    if(!pos || pos+broken>DecisionLog::capacity) out.missing_slots=0;
    out.chronological();
    return true;
}
bool AuditFile::load(const char *root,PastDecisions &past,BootAudit *boot) {
    ready=false;sequence=0;batch=1;tail=0;uncertain=false;prefix=512;
    if(boot) {
        memset(boot->slots,0,sizeof boot->slots);
        boot->models=catalog?catalog->size():0u;
        boot->present[0]=boot->present[1]=0;
        boot->waiting[0]=boot->waiting[1]=0;
        boot->newest=0;boot->damaged=0;
    }
    past={};past.state=AuditState::failed;
    past.models=catalog?catalog->size():0u;past.recoverable=boot!=nullptr;
    if(snprintf(path,sizeof(path),"%s/HC7LOG/DECISION.BIN",root)>=int(sizeof(path))) return false;
    FILE *f=fopen(path,"rb");
    if(!f) {
        if(errno!=ENOENT) return false;
        past.state=AuditState::ready;ready=true;
        return true;
    }
    Block b;
    bool ok=fseek(f,0,SEEK_END)==0;
    long bytes=ok?ftell(f):-1;
    ok=bytes>=512 && bytes<=(limit+1)*512 && !fseek(f,0,SEEK_SET) &&
        fread(b,1,512,f)==512 && audit_header(b);
    int latest=-1;
    for(int i=0;ok && i<limit && (i+1)*512<bytes;i++) {
        auto len=fread(b,1,512,f);
        if(len!=512 && ferror(f)) {ok=false;break;}
        LogItem v{};uint64_t n=0;const uint8_t *missing=nullptr;
        uint32_t prefix_crc=0;
        if(len!=512 || !audit_decode(b,i,n,v,&missing,&prefix_crc)) {
            if(!missing) {++past.damaged;continue;}
            ++past.unresolved;
            audit_requirements(b,past);
        }
        if(boot) {
            auto *saved=boot->slots[i];
            memcpy(saved,b,BootAudit::span);
            // Preserve this cause on a later catalog refresh without
            // extending the 64-slot PSRAM boot snapshot.
            if(v.pause==Pause::configuration) {
                saved[38]=uint8_t(v.pause);
                prefix_crc=checksum(saved,BootAudit::span);
            }
            put(saved+BootAudit::span,prefix_crc);
            boot->present[i/32]|=1u<<(i%32);
            if(missing)boot->waiting[i/32]|=1u<<(i%32);
        }
        if(n>sequence) {latest=i;sequence=n;tail=uint32_t(get(b+508));batch=v.batch+1;}
    }
    if(latest>=0 && ok) {
        // Read in reverse ring order into a temporary reverse list and then restore chronology.
        unsigned pos=0;
        for(int d=0;d<limit && uint64_t(d)<sequence && past.history.used<DecisionLog::capacity;d++) {
            int slot=(latest+limit-d)%limit;
            if((slot+2)*512>bytes) continue;
            if(fseek(f,(slot+1)*512,SEEK_SET) || fread(b,1,512,f)!=512) {ok=false;break;}
            uint64_t n=0;LogItem item{};const uint8_t *missing=nullptr;
            if(audit_decode(b,slot,n,item,&missing) && n==sequence-d) {
                past.history.add(item);++pos;
            } else if(missing && n==sequence-d) past.gap(pos++,item,missing[1],missing[0]);
        }
        past.chronological();
    }
    if(fclose(f)!=0 || !ok || !batch || (past.damaged && latest<0)) return false;
    if(boot) {boot->newest=sequence;boot->damaged=past.damaged;}
    past.state=AuditState::ready;ready=true;return true;
}
bool AuditFile::put_initial(FILE *f,const uint8_t *block,uint32_t header) {
    const auto n=fwrite(block,1,512,f);
    if(n!=512) {
        prefix=n;
        identity=header;
        memcpy(original,block,512);
        return false;
    }
    return !ferror(f) && durable(f);
}
bool AuditFile::finish_initial() {
    if(sequence || prefix>=512) return false;
    AllocationLock allocation;
    if(isolated()) return false;
    [[maybe_unused]] Staging writing;
    FILE *f=fopen(path,"rb+");
    if(!f) return false;
    // No truncation or replacement. Do not touch a changed header, a longer
    // file, another writer's first slot or data inherited from a prior boot.
    Block b{};
    const long offset=uncertain?512:0;
    bool ok=!fseek(f,0,SEEK_END) && ftell(f)==offset+long(prefix) && !fseek(f,0,SEEK_SET);
    if(ok && uncertain) ok=fread(b,1,512,f)==512 && audit_header(b) && get(b+508)==identity;
    if(ok && prefix) ok=fread(b,1,prefix,f)==prefix && !memcmp(b,original,prefix);
    if(ok && !ferror(f) && !fseek(f,0,SEEK_END) && ftell(f)==offset+long(prefix)) {
        prefix+=fwrite(original+prefix,1,512-prefix,f);
        ok=prefix==512 && !ferror(f) && durable(f);
        if(uncertain) pending_synced=ok;
    } else ok=false;
    return fclose(f)==0 && ok;
}
AuditFile::Recovery AuditFile::resume(const char *root,PastDecisions &scratch) {
    AuditFile current;
    if(!root) return Recovery::blocked;
    if(!current.load(root,scratch)) {
        if(strcmp(path,current.path) || !finish_initial() || !current.load(root,scratch))
            return Recovery::blocked;
    }
    if(strcmp(path,current.path)) return Recovery::blocked;
    bool committed=uncertain && current.sequence==sequence+1 && current.tail==pending_tail;
    if(!committed && (current.sequence!=sequence || current.tail!=tail)) return Recovery::blocked;
    if(committed && sequence) {
        // Check the preceding record too. The latest slot alone could be
        // copied onto a different file during maintenance.
        FILE *file=fopen(path,"rb");
        if(!file) return Recovery::blocked;
        Block b{};
        int slot=int((sequence-1)%limit);
        bool ok=!fseek(file,(slot+1)*512,SEEK_SET) && fread(b,1,512,file)==512 &&
            get(b+8,8)==sequence && get(b+508)==tail && checksum(b,508)==tail;
        if(fclose(file) || !ok) return Recovery::blocked;
    }
    sequence=current.sequence;
    tail=current.tail;
    ready=true;uncertain=false;prefix=512;
    if(!committed) return Recovery::absent;
    // A readable slot can still live only in a write-back cache. Only a
    // successful sync on the originating write proves a lost acknowledgement.
    return pending_synced?Recovery::durable:Recovery::visible_unconfirmed;
}
bool AuditFile::append(const LogItem &v,bool (*acknowledged)()) {
    rejected=!v.mapping_valid();
    if(!ready || uncertain || sequence>=INT64_MAX-1 || rejected) return false;
    AllocationLock allocation;
    if(isolated()) return false;
    [[maybe_unused]] Staging writing;
    FILE *f=fopen(path,"rb+");
    Block b{};
    if(!f && errno==ENOENT && !sequence) {
        f=fopen(path,"wb");
        if(!f) return false;
        memcpy(b,"HC7AUD01",8);put(b+8,limit);put(b+508,checksum(b,508));
        bool created=put_initial(f,b,0);
        if(fclose(f) || !created) return false;
        f=fopen(path,"rb+");
    }
    if(!f) return false;
    bool ok=fread(b,1,512,f)==512 && audit_header(b);
    const auto header=ok?uint32_t(get(b+508)):0u;
    // A valid file header alone does not identify our writer position.
    // Check the last confirmed slot and refuse to overwrite a newer entry
    // from another writer or a replacement medium.
    if(ok && sequence) {
        int previous=int((sequence-1)%limit);
        ok=!fseek(f,(previous+1)*512,SEEK_SET) && fread(b,1,512,f)==512 &&
            get(b+8,8)==sequence && get(b+508)==tail && checksum(b,508)==tail;
    }
    uint64_t n=sequence+1;
    int slot=int(sequence%limit);
    if(ok) {
        ok=!fseek(f,0,SEEK_END);
        auto size=ok?ftell(f):-1L;
        ok=size>=512 && size<=(limit+1)*512;
        if(ok && size>=(slot+2)*512)
            ok=!fseek(f,(slot+1)*512,SEEK_SET) && fread(b,1,512,f)==512 &&
                (get(b+8,8)<=sequence || get(b+508)!=checksum(b,508));
    }
    memset(b,0,sizeof(b));memcpy(b,"HCA1",4);
    put(b+4,batch);put(b+8,n,8);put(b+16,v.ms,8);put(b+24,v.utc,8);
    b[32]=uint8_t(v.result);b[33]=v.plan;b[34]=v.mask;b[35]=v.levels[0]+1;b[36]=v.levels[1]+1;
    b[37]=v.reconfigured;b[38]=uint8_t(v.pause);b[39]=uint8_t(v.load);b[40]=v.blockers;put(b+41,v.blocked_by);b[45]=v.verify;
    if(v.pause==Pause::configuration) {
        b[38]=uint8_t(Pause::unreadable);
        memcpy(b+BootAudit::span,"HCSTOP01",8);
    }
    if(v.proof.count) {
        auto &proof=v.proof;
        memcpy(b,proof.reduction.displayed()?"HCA5":proof.has_strict()?"HCA4":proof.reduction.code?"HCA3":"HCA2",4);
        b[49]=proof.reduction.code;
        b[46]=uint8_t(proof.kind);b[47]=proof.count;b[48]=proof.met;put(b+50,proof.sustain,2);
        for(int j=0;j<proof.count;++j) {
            auto q=b+52+j*16;
            auto &r=proof.row[j];
            put(b+220+j*4,model_stamp(r.protocol));
            q[0]=r.address;q[1]=uint8_t(r.protocol);q[2]=r.metric;q[3]=r.comparison;
            if(proof.reduction.code) for(unsigned i=0;i<proof.reduction.count();++i) {
                uint32_t bits;memcpy(&bits,&proof.inputs[j][i],4);
                put(b+100+40*j+4*i,bits);
            }
            uint32_t a,x;
            memcpy(&a,&r.trip,4);memcpy(&x,&r.value,4);
            put(q+4,a);put(q+8,x);put(q+12,r.age_ms);
        }
    }
    put(b+508,checksum(b,508));
    LogItem test{};uint64_t check;
    rejected=!audit_decode(b,slot,check,test);
    if(rejected) {fclose(f);return false;}
    ok=ok && !fseek(f,(slot+1)*512,SEEK_SET);
    if(ok) {
        uncertain=true;pending_tail=uint32_t(get(b+508));
        ok=sequence?(fwrite(b,1,512,f)==512 && !ferror(f) && durable(f)):put_initial(f,b,header);
        pending_synced=ok;
    }
    if(fclose(f)!=0) ok=false;
    writing.finish();
    allocation.release();
    if(ok && acknowledged && !acknowledged()) ok=false;
    if(ok) {sequence=n;tail=pending_tail;uncertain=false;}
    else ready=false;
    return ok;
}
