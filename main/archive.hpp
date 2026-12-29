#pragma once
#include "journal.hpp"
namespace hc {
struct Span {
    int64_t from_ms,until_ms; // zero means unbounded
};
struct Report {
    uint32_t records,corrupt,undated;
    uint32_t sealed_skips; // Complete segments excluded by a body-derived range.
    uint32_t payload_reads; // Includes tail verification. Excludes directory and seam reads.
    uint32_t epoch; // Source generation at the start of the read, including generation zero.
};
using Visit=bool(*)(const Stored &,void *);
using Send=bool(*)(const char *,size_t,void *);
// Single-reader, single-mount cache. Only complete immutable segments are skipped.
struct SegmentRange {
    int64_t first,last;
    uint32_t id;
    // Only one full segment or one smaller tail block per entry.
    // Legacy segments can have all 32768 bad or undated records.
    uint16_t bad,undated;
};
static_assert(segment_size/sizeof(Entry)<=UINT16_MAX && sizeof(SegmentRange)==24);
// The slot already supplies 12 bits of the segment id. Retain the other
// 20 bits in a 16-bit tag and four spare bits. Times are nonnegative. Two
// counters of 15 bits cover all but the two all-bad/all-undated cases.
// Reserve two impossible pairs for those cases and one for an empty slot.
// Only the in-memory hints change. No unaligned access or packed structs.
struct SealedIndex {
    static constexpr uint32_t slots=4096;
    static_assert(segment_size/sizeof(Entry)==32768);
    struct Dates {uint64_t first,last;} dates[slots];
    struct Meta {uint16_t upper,bad,undated;} meta[slots];
    static constexpr uint16_t mask=32767;
    static constexpr uint32_t slot(uint32_t id){return id&(slots-1);}
    void remember(const SegmentRange &r) {
        auto k=slot(r.id);
        auto &d=dates[k];auto &m=meta[k];
        d.first=uint64_t(r.first) | (uint64_t((r.id>>12)&1)<<63);
        d.last=uint64_t(r.last) | (uint64_t((r.id>>13)&1)<<63);
        m.upper=uint16_t(r.id>>16);
        uint16_t bad=r.bad,undated=r.undated;
        if(bad==32768){bad=mask;undated=mask-1;}
        if(undated==32768){bad=mask;undated=mask-2;}
        // Store the complement so a zero-initialized slot is invalid.
        m.bad=uint16_t((bad^mask)|((r.id&0x4000u)<<1));
        m.undated=uint16_t((undated^mask)|(r.id&0x8000u));
    }
    SegmentRange get(uint32_t k) const {
        auto &m=meta[k];auto &d=dates[k];
        if(!(m.bad|m.undated))return {};
        uint32_t id=k | (uint32_t(m.upper)<<16) | uint32_t(d.first>>63)<<12 |
                    uint32_t(d.last>>63)<<13 | ((m.bad&0x8000u)>>1) | (m.undated&0x8000u);
        uint16_t bad=(m.bad&mask)^mask,undated=(m.undated&mask)^mask;
        if(bad==mask && undated>=mask-2) {
            bad=undated==mask-1?32768:0;
            undated=bad?0:32768;
        }
        return {int64_t(d.first&INT64_MAX),int64_t(d.last&INT64_MAX),id,bad,undated};
    }
    void invalidate_bad() {
        for(uint32_t i=0;i<slots;i++)if(get(i).bad)meta[i]={};
    }
};
static_assert(sizeof(SealedIndex)==22*SealedIndex::slots);
struct TimeIndex {
    SealedIndex segments;
    SegmentRange tail_blocks[256];
    uint32_t skipped,skipped_blocks;
    unsigned published_models;
    uint32_t epoch,index_revision;
};
bool visit(const char *root,Span span,Visit yield,void *ctx,Report &report,
           bool (*cancel)()=nullptr,TimeIndex *index=nullptr);
enum class CsvFormat : uint8_t { legacy=1, source=2 };
bool csv(const char *root,Span span,Send send,void *ctx,Report &report,bool (*cancel)()=nullptr,
         uint64_t *lines=nullptr,CsvFormat format=CsvFormat::source);
enum class FileState : uint8_t { idle,writing,done,failed,low_space,cancelled,read_failed,space_unknown,unconfirmed };
enum class CopySpace : uint8_t { ready,low,unknown };
enum class ReadHealth : uint8_t { ready,recovering,unresolved };
ReadHealth read_health();
ReadHealth export_directory_health();
void recover_reader();
uint32_t reader_releases();
enum class Contents : uint8_t { archive,summary,selected,period };
struct ChartCapture;
struct ChartRequest;
struct CopyStatus {
    FileState state;
    Report report;
    char name[20];
    uint32_t parts;
    Span range;
    bool stopping,finishing,residue;
    bool empty=false;
    uint64_t rows;
    Contents content=Contents::archive;
    uint32_t ticket=0;
    uint8_t checked_percent=0;
    uint32_t checking_part=0;
    uint32_t uncertain_id=0; // Directory lookup aid only, never a confirmed path.
    uint32_t uncertain_epoch=0;
    bool check_original(bool readable) const {
        return !readable || uncertain_epoch!=Journal::epoch();
    }
    bool prior_uncertain=false;
    bool close_fault=false; // Stop rotating private export targets on this mount.
    bool earlier=false;
    uint32_t earlier_id=0,earlier_epoch=0;
    // Keep one replacement attempt. Never discard an unresolved pair
    // by allocating yet another target after a second publication fault.
    ReadHealth directory=ReadHealth::ready;
    bool paused() const {return close_fault || earlier || directory!=ReadHealth::ready;}
    bool accepts_copy() const {return !paused() && state!=FileState::writing && export_directory_health()==ReadHealth::ready;}
    void replace(CopyStatus next) {
        if(next.state==FileState::unconfirmed && (state==FileState::unconfirmed || prior_uncertain)) {
            next.earlier=true;
            next.earlier_id=uncertain_id;
            next.earlier_epoch=uncertain_epoch;
        }
        // Retain the warning through intervening failures and through
        // the first successful replacement, including an asynchronous job.
        if(next.state!=FileState::unconfirmed &&
           (state==FileState::unconfirmed || (state!=FileState::done && prior_uncertain))) {
            next.prior_uncertain=true;
            next.uncertain_id=uncertain_id;
            next.uncertain_epoch=uncertain_epoch;
        }
        *this=next;
    }
    bool previous(bool readable) const {
        return state==FileState::done && (!readable || report.epoch!=Journal::epoch());
    }
};
struct CopyControl {
    enum : uint32_t { active,stop,publish,settled };
    uint32_t state{},records{},checked{},volume{},count{};
    void (*service)()=nullptr; // Copy worker only. No UI or filesystem lock held.
    uint32_t epoch{}; // Set once by reset before the producer hands off the job.
    void reset(uint32_t source=Journal::epoch()) {
        epoch=source;
        __atomic_store_n(&count,0,__ATOMIC_RELAXED);
        __atomic_store_n(&volume,0,__ATOMIC_RELAXED);
        __atomic_store_n(&checked,0,__ATOMIC_RELAXED);
        __atomic_store_n(&records,0,__ATOMIC_RELAXED);
        __atomic_store_n(&state,active,__ATOMIC_RELEASE);
    }
    bool claim(uint32_t next) {
        uint32_t expected=active;
        return __atomic_compare_exchange_n(&state,&expected,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool stopped() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE)==stop;}
    void advance(uint32_t n) {__atomic_store_n(&records,n,__ATOMIC_RELEASE);}
    void progress(uint32_t percent){__atomic_store_n(&checked,percent,__ATOMIC_RELEASE);}
    void volumes(uint32_t total){__atomic_store_n(&count,total,__ATOMIC_RELEASE);}
    void checking(uint32_t i){__atomic_store_n(&volume,i,__ATOMIC_RELEASE);}
    CopyStatus snapshot(CopyStatus s) const {
        if(s.state==FileState::unconfirmed) s.directory=export_directory_health();
        if(s.state==FileState::writing) {
            auto value=__atomic_load_n(&state,__ATOMIC_ACQUIRE);
            s.stopping=value==stop;s.finishing=value==publish;
            s.rows=__atomic_load_n(&records,__ATOMIC_ACQUIRE);
            if(s.finishing) {
                s.checked_percent=uint8_t(__atomic_load_n(&checked,__ATOMIC_ACQUIRE));
                s.checking_part=__atomic_load_n(&volume,__ATOMIC_ACQUIRE);
                s.parts=__atomic_load_n(&count,__ATOMIC_ACQUIRE);
            }
        }
        return s;
    }
};
using CopyRequest=bool(*)(Span,bool cancel,const ChartRequest *,uint32_t source);
constexpr uint32_t max_part_rows=1000000;
CopyStatus copy_csv(const char *root,Span span,uint32_t identifier,CopySpace (*space)()=nullptr,uint32_t limit=max_part_rows,CopyControl *job=nullptr,bool (*cancel)()=nullptr,const ChartCapture *chart=nullptr);
bool minute_utc(const char *text,int64_t &ms);
bool csv_range(const char *query,Span &span,CsvFormat *format=nullptr);
bool date_utc(const char *text,int64_t &ms);
}
