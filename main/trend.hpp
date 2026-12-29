#pragma once
#include "archive.hpp"
#include <stddef.h>
#include <math.h>
#include "time_axis.hpp"
namespace hc {
// Ten plotted series plus one page of independent card readings.
constexpr int max_lines=10, card_rows=5, max_series=max_lines+card_rows;
enum class Statistic : uint8_t { mean,minimum,maximum,last };
struct Key {uint8_t address; Protocol protocol; uint8_t metric;};
struct Query {
    Span range;
    int64_t step;
    uint32_t ticket;
    int n;
    Key keys[max_series];
    Statistic mode;
};
// Compare the ordered source windows between chart read and SD export.
// This detects archive rotation and late writes. It is not authentication.
struct WindowSet {
    uint64_t count,sequence;
    bool estimated;
    void add(const Stored &entry) {
        ++count;
        sequence=sequence*1099511628211ULL+entry.record_check;
        estimated|=entry.basis==TimeBasis::estimated;
    }
};
struct Statistics {
    WindowSet windows;
    uint64_t count,errors;
    double sum;
    float minimum,maximum,last;
    int64_t last_ms;
    double aggregate(Statistic mode) const {
        if(!count) return 0;
        if(mode==Statistic::minimum) return minimum;
        if(mode==Statistic::maximum) return maximum;
        if(mode==Statistic::last) return last;
        return sum/count;
    }
};
// Cache size is independent of the chart limit. A smaller replay can
// reserve fewer floats without changing the layout or bounds of Trend.
template<int> struct StatisticStorage;
// Whole strips never straddle arrays. Grow in five-row increments,
// keeping every successful allocation private to one LCD owner.
struct StatisticPage {
    static constexpr int cells=5*bins;
    float data[cells];
};
struct StatisticPages {
    static constexpr int limit=3*max_series*bins/StatisticPage::cells;
    static_assert(limit*StatisticPage::cells==3*max_series*bins);
    static constexpr int cells=max_series*bins;
    float (&rows)[cells];
    StatisticPage *pages[limit]{};
    int used=0;
    int required(int lines,int steps) const {
        const int spill=4*lines-cells/steps;
        return spill<=0?0:1+(spill-1)/(StatisticPage::cells/steps);
    }
    // A tight heap must be able to admit the previous fixed-pitch layout
    // before a smaller optional cache can become resident. Otherwise a
    // successful growth could consume the last space previously available
    // for a CSV capture or a simultaneous phone reader.
    static int admission(int lines,int steps) {
        const int spill=4*lines-max_series*(bins/steps);
        return spill<=0?0:1+(spill-1)/(StatisticPage::cells/steps);
    }
    float *row(int strip,int steps) {
        const int spill=strip-cells/steps;
        if(spill<0)return rows+strip*steps;
        const int per=StatisticPage::cells/steps;
        return pages[spill/per]->data+(spill%per)*steps;
    }
};
class StatisticBuffer {
    template<int> friend struct StatisticStorage;
    friend struct PanelTrend;
    // Zero flat capacity designates the unused area in this result. Each
    // strip of 'steps' values must fit entirely inside a single array.
    union {
        float *const cells;
        StatisticPages *const storage;
    };
    const int count;
    constexpr StatisticBuffer(float *storage,int capacity):cells(storage),count(capacity),mode{}{}
    explicit StatisticBuffer(StatisticPages &s):storage(&s),count(0),mode{}{}
public:
    template<size_t N> explicit constexpr StatisticBuffer(float (&data)[N])
        :StatisticBuffer(data,static_cast<int>(N/3)){
        static_assert(N>0 && N%3==0 && N<=3*max_series*bins);
    }
    StatisticBuffer(const StatisticBuffer &)=delete;
    StatisticBuffer &operator=(const StatisticBuffer &)=delete;
    Statistic mode[3];
    bool fits(int lines,int steps) const {
        return lines>0 && lines<=max_series && steps>0 && steps<=bins &&
               (count ? lines<=count/steps : storage->required(lines,steps)<=storage->used);
    }
    float *row(int slot,int line,int steps,int lines) {
        if(!count) {
            // Strips [0,lines) contain the displayed results.
            return storage->row((slot+1)*lines+line,steps);
        }
        return cells+slot*count+line*steps;
    }
};
template<int N> struct StatisticStorage final: StatisticBuffer {
    static_assert(N>0 && N<=max_series*bins);
    float data[3*N];
    constexpr StatisticStorage():StatisticBuffer(data,N),data{}{}
};
using Alternatives=StatisticStorage<max_series*bins>;
// Each published row contains exactly the valid bins. A single array makes
// the remaining space contiguous without crossing C++ subarray boundaries.
// The pitch is local to the result, including during concurrent LCD/HTTP reads.
template<int N> struct TrendRows {
    float data[N*bins];
    // Zero-initialized fixed-size fixtures retain the full row pitch.
    int stride;
    int pitch() const {return stride ? stride : bins;}
    float *operator[](int i){return data+i*pitch();}
    const float *operator[](int i) const {return data+i*pitch();}
};
template<int N> struct TrendStorage {
    static_assert(N==1 || N==max_series);
    StatisticBuffer *alternatives;
    bool select(Statistic requested);
    Statistics stats[N];
    Query query;
    int size;
    bool ok,any;
    uint32_t estimated;
    Report report;
    TrendRows<N> values;
    float low[N],high[N];
};
using Trend=TrendStorage<max_series>;
template<int N> struct AccumulatorStorage;
using Accumulator=AccumulatorStorage<max_series>;
bool read_trend(const char *root,const Query &q,Trend &out,Accumulator &work,bool (*cancel)()=nullptr,StatisticBuffer *alternatives=nullptr);
// Each of the two LCD result buffers owns both the visible and alternative
// readings until it is handed back to the reader. Never borrow from the
// other buffer, the shared accumulator, or an in-flight CSV export.
struct PanelTrend final: Trend {
private:
    StatisticPages storage;
    StatisticBuffer tail;
public:
    PanelTrend():Trend{},storage{values.data},tail(storage){}
    template<class Reserve> StatisticBuffer *cache(const Query &q,Reserve reserve) {
        if(q.n<1 || q.n>max_series || q.mode>Statistic::last || q.range.from_ms<=0 ||
           q.range.until_ms<=q.range.from_ms || q.step<=0) return nullptr;
        const auto span=q.range.until_ms-q.range.from_ms;
        if(q.step!=interval(span,q.step)) return nullptr;
        const int size=int((span-1)/q.step+1);
        if(size<1 || size>bins)return nullptr;
        const int need=storage.required(q.n,size);
        if(need>StatisticPages::limit)return nullptr;
        while(storage.used<need) {
            auto p=reserve(storage.used);
            if(!p)return nullptr;
            storage.pages[storage.used++]=p;
        }
        return &tail;
    }
    // Only the private reader may replace this result. Keep the previously
    // successful allocation across queries. Unpublished growth belongs to
    // this attempt and must never strand RAM on a failed or superseded read.
    template<class Reserve,class Release>
    bool load(const char *root,const Query &q,Accumulator &work,bool (*cancel)(),
              Reserve reserve,Release release,bool (*room)()=nullptr) {
        ok=false;alternatives=nullptr;query.ticket=q.ticket;
        const int before=storage.used;
        auto trim=[&](int keep){
            while(storage.used>keep){
                auto &p=storage.pages[--storage.used];
                release(p);p=nullptr;
            }
        };
        auto claim=[&](int i)->StatisticPage*{
            return cancel && cancel()?nullptr:reserve(i);
        };
        auto *alt=cache(q,claim);
        if(alt && storage.used>before) {
            const int keep=storage.used;
            const int steps=int((q.range.until_ms-q.range.from_ms-1)/q.step+1);
            const int admit=StatisticPages::admission(q.n,steps);
            if(admit>keep && (!room || !room())) {
                while(storage.used<admit) {
                    auto *p=claim(storage.used);
                    if(!p){alt=nullptr;break;}
                    storage.pages[storage.used++]=p;
                }
                trim(keep);
            }
        }
        if(!alt)trim(before);
        if((cancel && cancel()) || !read_trend(root,q,*this,work,cancel,alt) || (cancel && cancel())){
            ok=false;alternatives=nullptr;
            trim(before);
            return false;
        }
        return true;
    }
};
// Pointers in ChartRequest are valid for one UI callback only.
struct ChartRequest {
    const Trend *trend;
    uint32_t ticket;
    Contents content;
    int n,series[max_lines];
    uint32_t revision=0;
};
// Own the plotted bins while the SD task runs. Never hold the live trend
// or its alternative buffers beyond the click that requested the copy.
struct ChartCapture {
    Span range;
    Report report;
    int64_t step;
    uint32_t ticket;
    static_assert(max_lines<=INT16_MAX && bins<=INT16_MAX);
    int16_t n,size;
    Contents content;
    Statistic mode;
    Key keys[max_lines];
    // Summary and whole-period CSV are mutually exclusive. Keep the same
    // header size even on dense selections. No pointers into a live trend.
    struct Row {uint16_t first,end;uint32_t offset;};
    static_assert(sizeof(Row)==sizeof(double));
    union {
        double whole[max_lines];
        Row rows[max_lines];
    };
    WindowSet source[max_lines];
    // Only per-bin exports need trailing storage, allocated by the caller.
    float *values;
    size_t capacity;
    static size_t samples(const ChartRequest &r) {
        if(r.content!=Contents::summary || !r.trend || r.n<=0 || r.n>max_lines ||
           r.trend->size<=0 || r.trend->size>bins) return 0;
        return size_t(r.n)*r.trend->size;
    }
private:
    struct Bounds {uint16_t first,end;};
    static size_t layout(const ChartRequest &,Bounds *);
    bool freeze_rows(const ChartRequest &,const Bounds *);
public:
    // Fixed-size test/legacy callers keep a contiguous full row pitch.
    bool freeze(const ChartRequest &r) {return freeze_rows(r,nullptr);}
    // A single UI callback owns the source throughout sizing and copying.
    // Reserve must only provide private storage. The caller owns it even on failure.
    template<class Reserve>
    static bool snapshot(const ChartRequest &r,Reserve reserve) {
        Bounds cuts[max_lines];
        const bool summary=r.content==Contents::summary;
        size_t count=summary?layout(r,cuts):0;
        if(summary && !count)return false;
        auto *p=reserve(count);
        if(!p)return false;
        p->ticket=0;
        return p->capacity==count && p->freeze_rows(r,summary?cuts:nullptr);
    }
    // Called only after valid() and with an index in the original time grid.
    float reading(int i,int j) const {
        const auto &r=rows[i];
        return j<r.first || j>=r.end ? NAN : values[r.offset+unsigned(j-r.first)];
    }
    bool valid(Span) const;
};
inline bool ChartCapture::valid(Span span) const {
    if(!ticket || (content!=Contents::summary && content!=Contents::selected && content!=Contents::period) ||
       mode>Statistic::last || n<=0 || n>max_lines || size<=0 || size>bins ||
       step<=0 || range.from_ms<=0 || range.until_ms<=range.from_ms ||
       span.from_ms!=range.from_ms || span.until_ms!=range.until_ms) return false;
    if(content==Contents::summary) {
        if(!values)return false;
        size_t total=0;
        for(int i=0;i<n;i++) {
            const auto &r=rows[i];
            if(r.offset!=total || r.first>r.end || r.end>size)return false;
            total+=r.end-r.first;
        }
        if(!total || total>capacity)return false;
    }
    auto length=range.until_ms-range.from_ms;
    if(step!=interval(length,step) || (length-1)/step+1!=size) return false;
    for(int i=0;i<n;i++) {
        auto k=keys[i];
        auto *m=lookup(k.protocol);
        if(!m || !k.address || k.address>247 || k.metric>=m->count) return false;
        for(int j=0;j<i;j++) if(keys[j].address==k.address && keys[j].protocol==k.protocol &&
                                keys[j].metric==k.metric) return false;
    }
    return true;
}
// Separate arrays avoid four bytes of alignment padding per cell on RV32.
struct BucketRow {
    double value[bins];
    static constexpr int normal=bins*3/4;
    // Normal reads store one uint32_t count per bucket. Dense reads
    // store 24-bit time offsets here and full counts in private cells.
    alignas(uint32_t) unsigned char scratch[3*bins];
};
static_assert(sizeof(BucketRow)==11*bins);
static_assert(3*bins==BucketRow::normal*sizeof(uint32_t));
static_assert(width<=8);
// A phone query never owns the three alternative statistic rows.
// Its count goes in the unpublished result. For last, the sum is unused.
struct SingleRow { double value[bins]; };
template<int N> struct WorkRow {using type=BucketRow;};
template<> struct WorkRow<1> {using type=SingleRow;};
template<int N> struct ReadRow {
    float *low,*high,*last;
    typename WorkRow<N>::type *bucket;
    float *cells;
    Statistics *stats;
    ReadRow *next;
    Protocol protocol;
    uint8_t metric,bit;
};
template<int N> struct AccumulatorStorage {
    typename WorkRow<N>::type data[N];
    TimeIndex index;
    // Empty head is 255, each chain ends at nullptr. Keep the lookup off the
    // task stack and retain the caller's order within each address.
    static_assert(N>=1 && N<=max_series && N<256);
    uint8_t first[N==1?1:256];
    // Borrowed only during this reader's private scan. Bound once per query
    // so a sample never needs to compute the strip layout.
    ReadRow<N> output[N];
};
// One metric per HTTP request. The reader owns its index even during an LCD scan.
struct WebHistory {AccumulatorStorage<1> work; TrendStorage<1> result;};
static_assert(sizeof(WebHistory)<=154*1024);
static_assert(sizeof(Accumulator)<=900*1024);
bool read_trend(const char *root,const Query &q,TrendStorage<1> &out,AccumulatorStorage<1> &work,bool (*cancel)()=nullptr);
// A zero-line request supersedes a pending ticket without starting another SD scan.
using QueryRequest=bool(*)(const Query &);
void view_trend(Trend &t);
}
