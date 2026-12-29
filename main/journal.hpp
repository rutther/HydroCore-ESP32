#pragma once
#include "core.hpp"
#include "volume.hpp"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
#include "writer_directory.hpp"
#endif

namespace hc {
struct Entry {
    uint8_t bytes[128];
};
constexpr size_t segment_size=4u*1024*1024;
// A legacy writer could append one extra record to an understated full
// segment. Keep the old bytes, read the overhang, never extend that file.
constexpr size_t recoverable_size=segment_size+sizeof(Entry);
constexpr uint32_t samples_per_seal=segment_size/sizeof(Entry)-1;
// FAT and the desktop fixture open 8.3 names without regard to case.
// Reject aliases on other filesystems rather than reopen the wrong file.
inline bool segment_id(const char *name,uint32_t &id) {
    uint32_t value=0;
    bool alias=false;
    id=0;
    for(int i=0;i<12;i++) {
        char c=name[i];
        if(!c) return true;
        if(c>='a' && c<='z') {alias=true;c=char(c-'a'+'A');}
        if(i>=8) {
            if(c!=".HC7"[i-8]) return true;
        } else {
            if(c>='0' && c<='9') value=value*16+(c-'0');
            else if(c>='A' && c<='F') value=value*16+(c-'A'+10);
            else return true;
        }
    }
    if(name[12]) return true;
#if !defined(_WIN32) && !defined(ESP_PLATFORM)
    if(alias) return false;
#else
    (void)alias;
#endif
    id=value;
    return id!=0;
}
// Full nonempty windows. Excludes audit, exports and FAT allocation.
inline uint32_t daily_bytes(const Config &cfg) {
    double records=0;
    for(const auto &s:cfg.sensors)
        if(lookup(s.protocol) && s.persist_s) records+=86400.0/s.persist_s;
    return uint32_t(records*sizeof(Entry)*(1.0+1.0/samples_per_seal)+0.5);
}
struct Seal {
    uint32_t segment,count,undated;
    int64_t first,last;
    void include(int64_t utc);
    Entry encode() const;
    bool read(const Entry &,uint32_t expected_id);
};
struct Stored {
    uint32_t session;
    int64_t epoch_ms;
    Snapshot snap;
    TimeBasis basis=TimeBasis::legacy;
    uint32_t record_check=0; // retained from a verified on-disk window, never written as a new field
};
Entry encode_entry(const Stored &data);
bool decode_entry(const Entry &entry, Stored &data,unsigned published_limit=60);
// A write that reached fwrite may already be on disk. Only retry a valid
// window that failed before any bytes were submitted to the file.
enum class AppendResult { confirmed, not_started, uncertain, invalid, verified_after_close, recheck };
constexpr bool archived(AppendResult result) {
    return result==AppendResult::confirmed || result==AppendResult::verified_after_close;
}
constexpr bool keep_queued(AppendResult result) {
    return result==AppendResult::not_started || result==AppendResult::recheck;
}
enum class Media : uint8_t { starting, missing, writable, full, write_error, inaccessible, isolated };
inline bool readable(Media m) {
    return m==Media::writable || m==Media::full || m==Media::write_error;
}
constexpr uint64_t journal_floor=1024*1024;
constexpr uint64_t export_floor=17*journal_floor;
struct Headroom {
    int days=-1; // Complete days at configured rate, not a retention guarantee.
    bool copy_low=false;
    bool warn() const {return days>=0 && days<7;}
};
inline Headroom headroom(const Config &cfg,Media m,uint64_t total,uint64_t used) {
    if(m!=Media::writable || !total || used>total) return {};
    auto free=total-used;
    Headroom result{-1,free<export_floor};
    auto bytes=daily_bytes(cfg);
    if(bytes) {
        auto days=(free>journal_floor?free-journal_floor:0)/bytes;
        result.days=days>INT32_MAX?INT32_MAX:int(days);
    }
    return result;
}
struct CapacityProbe {
    uint32_t epoch,space;
};
class Recorder {
    friend class Journal;
    CapacityProbe grant{};
    static CapacityProbe current();
    int64_t retry_=0;
    unsigned credits_=0;
    Media state_=Media::starting;
    // Full and inaccessible take display priority, but neither answers
    // whether the last failed write has been followed by a clean append.
    bool write_fault_=false;
    bool waiting_release_=false;
    uint32_t observed_release_=0;
public:
    // Eight 1 s streams over one retry interval, plus four seconds' margin
    // for polling, an already queued burst or a simultaneous configuration change.
    static constexpr unsigned pending_capacity=slots*64;
    // Restart attempts may time out, but must not force a dequeue.
    bool defer() const {return !permitted();}
    Media state() const {
        if(isolated()) return Media::isolated;
        if(credits_ || state_==Media::writable) {
            const auto now=current();
            if(grant.epoch!=now.epoch) return Media::inaccessible;
            if(grant.space!=now.space) return Media::full;
        }
        return state_;
    }
    bool inspect(int64_t ms) const {return !isolated() && ms>=retry_ && !permitted();}
    void capacity(int64_t ms,bool accessible,uint64_t bytes) {
        waiting_release_=false;
        if(!accessible || bytes<journal_floor) {
            state_=accessible?Media::full:Media::inaccessible;
            retry_=ms+60000;credits_=0;
        } else {
            // Keep a write failure visible until the next actual append succeeds.
            state_=write_fault_?Media::write_error:Media::writable;
            grant=current();credits_=128;retry_=0;
        }
    }
    void retry_now() {if(!permitted()) retry_=0;}
    bool permitted() const {
        if(!credits_ || isolated()) return false;
        const auto now=current();
        return grant.epoch==now.epoch && grant.space==now.space;
    }
    // Only a refused append (no bytes sent) can be brought forward by
    // a reader releasing its original file. Never replay uncertain data.
    void released(uint32_t current_release) {
        if(waiting_release_ && current_release!=observed_release_) {
            waiting_release_=false;
            if(state()==Media::write_error) retry_now();
        }
    }
    void attempted(int64_t ms,AppendResult result,uint32_t before_append=0) {
        waiting_release_=result==AppendResult::not_started;
        observed_release_=before_append;
        if(result==AppendResult::recheck) {credits_=0;retry_=0;return;}
        // A successful readback does not clear a filesystem error. Check
        // space and demand a clean write before restoring media health.
        if(result!=AppendResult::invalid) written(ms,result==AppendResult::confirmed);
    }
    void written(int64_t ms,bool ok) {
        if(!ok) {write_fault_=true;state_=Media::write_error;retry_=ms+60000;credits_=0;}
        else if(credits_) {--credits_;write_fault_=false;state_=Media::writable;}
    }
};
struct AppendAt { uint32_t segment,offset,epoch; };
class Journal {
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
    WriterDirectory listing;
#endif
    // Owned by the sole writer. Capacity, epoch changes and segment
    // rotation cannot prove that FatFs released a failed VFS close.
#if defined(ESP_PLATFORM) || defined(HC_TEST_FAT_SCAN)
    // The P4 accepts just the mounted volume and an eight-digit segment.
    // Include the terminator and use this same bound for both path copies.
    char pending_close[sizeof(CONFIG_BSP_SD_MOUNT_POINT "/HC7LOG/FFFFFFFF.HC7")]{};
#else
    char pending_close[192]{};
#endif
    bool released() const;
    // One mounted archive. Readers own their indexes, the store task can
    // revoke them without touching reader memory or locking a slow consumer.
    inline static uint32_t generation=0;
    inline static uint32_t reread=0;
    inline static uint32_t low=0;
    uint32_t seen=0;
    void interrupt() {
        segment=expected=0;seal={};
        discontinuity();
    }
    AppendResult store(const char *,uint32_t,const Snapshot &,int64_t,TimeBasis,const AppendAt *,const Recorder *);
public:
    static uint32_t epoch() {
        auto id=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
        return (id&0x7FFFFFFFu) | (isolated()?0x80000000u:0u);
    }
    static void discontinuity();
    static uint32_t index_revision() {return __atomic_load_n(&reread,__ATOMIC_ACQUIRE);}
    static CapacityProbe probe() {return {epoch(),__atomic_load_n(&low,__ATOMIC_ACQUIRE)};}
    static void observe_free(uint64_t bytes);
    bool capacity(Recorder &writer,int64_t now,bool accessible,uint64_t bytes,CapacityProbe observed=probe());
    AppendResult try_append(const char *root,uint32_t session,const Snapshot &item,int64_t epoch_ms,TimeBasis basis,
                            const AppendAt *position=nullptr,const Recorder *budget=nullptr) {
        if(isolated()) return AppendResult::not_started;
        auto current=epoch();
        if(budget && !budget->permitted()) return AppendResult::recheck;
        if(seen!=current) {segment=expected=0;seal={};seen=current;}
        auto result=store(root,session,item,epoch_ms,basis,position,budget);
        if(archived(result) && isolated()) result=AppendResult::uncertain;
        if(budget && result==AppendResult::not_started && !budget->permitted()) return AppendResult::recheck;
        if(result!=AppendResult::confirmed && result!=AppendResult::invalid) interrupt();
        return result;
    }
    bool append(const char *root,uint32_t session,const Snapshot &item,int64_t epoch_ms,TimeBasis basis=TimeBasis::legacy) {
        return archived(try_append(root,session,item,epoch_ms,basis));
    }
private:
    uint32_t segment=0,expected=0;
    Seal seal{};
};
inline CapacityProbe Recorder::current() {return Journal::probe();}
}
