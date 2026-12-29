#pragma once
#include "volume.hpp"
#include "decisions.hpp"
#include <stdio.h>
namespace hc {
enum class AuditState:uint8_t {loading,ready,unavailable,failed};
struct PastDecisions {
    DecisionLog history;
    unsigned damaged,unresolved;
    uint32_t required[64];
    uint64_t conflicting;
    // No more than 60 published models and 64 boot slots.
    uint8_t models,recovered;
    bool recoverable;
    AuditState state;
    uint32_t missing_slots; // Damaged rows only when all valid rows still fit.
    static_assert(DecisionLog::capacity<=32);
    uint64_t lost;
    // Metadata only. Never expose a partially decoded proof as a decision.
    struct Gap {
        int64_t ms,utc;
        uint32_t batch;
        uint8_t plan,mask,protocol,address;
    } gaps[DecisionLog::capacity];
    void gap(unsigned position,const LogItem &item,uint8_t protocol,uint8_t address) {
        if(position<DecisionLog::capacity)
            gaps[position]={item.ms,item.utc,item.batch,item.plan,item.mask,protocol,address};
    }
    void chronological() {
        auto &h=history;
        for(int i=0;i<h.used/2;i++) {
            auto t=h.entries[i];h.entries[i]=h.entries[h.used-i-1];h.entries[h.used-i-1]=t;
        }
    }
};
struct BootAudit;
class AuditFile {
    uint64_t sequence=0;
    uint32_t batch=1;
    uint32_t tail=0,pending_tail=0;
    bool ready=false,uncertain=false,rejected=false,pending_synced=false;
    char path[192]{};
    // A short initial header or first slot has no preceding decision for
    // load() to recognize. Keep one exact fragment only for this live writer.
    uint8_t original[512]{};
    size_t prefix=512;
    uint32_t identity=0;
    bool put_initial(FILE *f,const uint8_t *block,uint32_t header);
    bool finish_initial();
public:
    static constexpr int limit=64;
    bool load(const char *root,PastDecisions &past,BootAudit *boot=nullptr);
    bool append(const LogItem &item,bool (*acknowledged)()=nullptr);
    bool invalid_record() const {return rejected;}
    // Only for this writer after it loaded successfully. Re-read in a
    // scratch buffer without publishing this boot as an earlier session.
    enum class Recovery {blocked, absent, durable, visible_unconfirmed};
    Recovery resume(const char *root,PastDecisions &scratch);
};
// Optional PSRAM copy of the boot ring. Never read current-boot slots into
// previous sessions when an operator supplies a missing protocol later.
struct BootAudit {
    // RAM only. Disk slots retain the full 512-byte format and checksum.
    // HCA1..HCA5 end with the third protocol stamp at offset 228.
    static constexpr size_t span=220+4*criteria;
    static_assert(criteria==3 && sizeof(TriggerProof::inputs)==120 && span==232);
    uint8_t slots[AuditFile::limit][span+4];
    // Kept separately so a lost sequence (including a zeroed slot) cannot
    // be confused with a hole that was already counted at load time.
    static_assert(AuditFile::limit==64);
    uint32_t present[2],waiting[2];
    uint64_t newest;
    unsigned damaged,models;
    bool refresh(PastDecisions &out);
};
// The writer owns this cursor. Capture under the app mutex, release before I/O.
struct AuditCursor {
    uint64_t seen=0,lost=0;
    void observe(const DecisionLog &log) {
        if(log.produced<=seen) return;
        auto waiting=log.produced-seen;
        if(waiting>uint64_t(log.used)) {
            lost+=waiting-log.used;seen=log.produced-log.used;
        }
    }
    bool take(const DecisionLog &log,LogItem &item) {
        observe(log);
        if(log.produced<=seen) return false;
        item=log.at(int(log.produced-seen-1));++seen;return true;
    }
};

// One writer. load/recover/append run outside the application mutex. Only
// copying a log item and accounting for overwritten entries need the lock.
class AuditWriter {
    AuditFile file;
    AuditCursor cursor;
    // Keep the failed item outside the rolling log. A failed return can
    // mean either no write or missing acknowledgement. Resume distinguishes
    // these before a retry is allowed. Never reissue any control command.
    LogItem held{};
    bool opened=false,loaded=false,pending=false;
    int64_t retry=0;
public:
    uint64_t accounted() const {return cursor.seen-uint64_t(pending);}
    void retry_now() {if(!loaded) retry=0;}
    bool ready() const {return loaded;}
    bool first() const {return !opened;}
    uint64_t lost() const {return cursor.lost+uint64_t(pending);}
    bool due(int64_t now) const {return !loaded && now>=retry;}
    bool recover(const char *root,PastDecisions &scratch,int64_t now,BootAudit *boot=nullptr) {
        if(!due(now) || isolated()) return false;
        if(!opened) {
            opened=loaded=file.load(root,scratch,boot) && !isolated();
        } else {
            auto result=file.resume(root,scratch);
            if(isolated()) return false;
            loaded=result!=AuditFile::Recovery::blocked;
            if(result==AuditFile::Recovery::durable) pending=false;
            if(result==AuditFile::Recovery::visible_unconfirmed) {
                // Retain the warning but never duplicate a complete slot.
                ++cursor.lost;pending=false;
            }
        }
        if(!loaded) retry=now+60000;
        return loaded;
    }
    bool take(const DecisionLog &log,LogItem &item,bool writable) {
        cursor.observe(log);
        if(!loaded || !writable) return false;
        if(pending) {item=held;return true;}
        return cursor.take(log,item);
    }
    bool append(const LogItem &item,int64_t now,bool (*acknowledged)()=nullptr) {
        if(!loaded) return false;
        const auto &current=pending?held:item;
        if(!isolated() && file.append(current,acknowledged) && !isolated()) {pending=false;return true;}
        if(file.invalid_record()) {
            ++cursor.lost;pending=false; // Permanent format error, do not starve later decisions.
            return false;
        }
        if(!pending) held=item;
        pending=true;loaded=false;retry=now+60000;
        return false;
    }
};
}
