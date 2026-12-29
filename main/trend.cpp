#include "trend.hpp"
#include <math.h>
#include <string.h>
namespace hc {
size_t ChartCapture::layout(const ChartRequest &r,Bounds *cuts) {
    if(!samples(r) || !r.ticket || !r.trend->ok)return 0;
    const auto &t=*r.trend;
    if(t.query.n<r.n || t.query.n>max_series || (t.values.stride && t.values.stride!=t.size))return 0;
    size_t count=0;
    for(int i=0;i<r.n;i++) {
        int index=r.series[i];
        if(index<0 || index>=t.query.n)return 0;
        const auto *v=t.values[index];
        int first=0,end=t.size;
        // Only NaNs are blank. Zero, signed zero and subnormals are data.
        // Infinities must reach the validation loop and fail the whole job.
        while(first<end && isnan(v[first]))++first;
        while(end>first && isnan(v[end-1]))--end;
        cuts[i]={uint16_t(first),uint16_t(end)};
        count+=end-first;
    }
    return count;
}
bool ChartCapture::freeze_rows(const ChartRequest &req,const Bounds *cuts) {
    ticket=0;
    if(!req.trend || !req.trend->ok || !req.ticket || req.n<=0 || req.n>max_lines) return false;
    const auto &t=*req.trend;
    const auto &q=t.query;
    if(q.n<req.n || q.n>max_series || t.size<=0 || t.size>bins ||
       t.report.epoch!=Journal::epoch()) return false;
    // A corrupt pitch can cross into another metric or beyond the last row.
    // Zero stride denotes a full-width, fixed-pitch fixture.
    // Published packed results always use the exact grid width. A larger
    // pitch can still be in bounds but silently move every row after the first.
    if(req.content==Contents::summary && t.values.stride && t.values.stride!=t.size)return false;
    range=q.range;report=t.report;step=q.step;content=req.content;
    n=req.n;size=t.size;mode=q.mode;
    unsigned total=0;
    for(int i=0;i<n;i++) {
        int index=req.series[i];
        if(index<0 || index>=q.n) return false;
        keys[i]=q.keys[index];
        source[i]=t.stats[index].windows;
        if(content==Contents::summary) {
            rows[i].first=cuts?cuts[i].first:0;
            rows[i].end=cuts?cuts[i].end:uint16_t(size);
            rows[i].offset=total;
            total+=rows[i].end-rows[i].first;
        }
    }
    ticket=req.ticket;
    if(!valid(range)) {ticket=0;return false;}
    if(content==Contents::period) {
        bool any=false;
        for(int i=0;i<n;i++) {
            const auto &s=t.stats[req.series[i]];
            whole[i]=s.count?s.aggregate(mode):NAN;
            if(s.count && !isfinite(whole[i])) {ticket=0;return false;}
            any|=s.count>0;
        }
        if(!any) {ticket=0;return false;}
    }
    if(content==Contents::summary) {
        bool any=false;
        for(int i=0;i<n;i++) {
            auto &r=rows[i];
            const auto *src=t.values[req.series[i]];
            auto *dst=values+r.offset;
            for(int k=r.first;k<r.end;k++) {
                float v=src[k];
                if(isinf(v)) {ticket=0;return false;}
                *dst++=v;
                any|=isfinite(v);
            }
        }
        if(!any) {ticket=0;return false;}
    }
    return true;
}
template<int N> struct Job {
    const Query &q;
    ReadRow<N> *rows;
    const uint8_t *first;
    uint32_t &estimated;
    bool cache;
    bool (*cancel)();
    // Relative to the query start, including when the end is INT64_MAX.
    int64_t bin_start=0;
    int bin=0;
};
// During the private scan no output floats exist yet. Use the four bytes of
// each unpublished result to compare exact millisecond offsets. Never convert
// them to float (one day exceeds the exact integer range of binary32).
static bool newest(float &cell,uint32_t count,uint32_t offset) {
    static_assert(sizeof(cell)==sizeof(offset));
    if(count) {
        uint32_t previous;
        memcpy(&previous,&cell,sizeof(previous));
        if(offset<previous) return false;
    }
    memcpy(&cell,&offset,sizeof(offset));
    return true;
}
// At more than 3240 bins, one bin must be shorter than 2^24 ms.
// Keep counts in the unpublished result and use only 3 bytes per offset.
static uint32_t read_count(const void *cell) {
    uint32_t n;
    memcpy(&n,cell,sizeof(n));
    return n;
}
static bool newest_dense(BucketRow &row,int k,uint32_t count,uint32_t offset) {
    auto *cell=row.scratch+3*k;
    if(count) {
        uint32_t old=cell[0]|(uint32_t(cell[1])<<8)|(uint32_t(cell[2])<<16);
        if(offset<old)return false;
    }
    cell[0]=uint8_t(offset);cell[1]=uint8_t(offset>>8);cell[2]=uint8_t(offset>>16);
    return true;
}
// Without the LCD alternative cache we only need one statistic.
// For last, the offset and original value together fit in the unused
// bytes of the double sum. Never evaluate those bytes as floating point.
struct TimedValue {uint32_t ms;float reading;};
static_assert(sizeof(TimedValue)==sizeof(double));
static TimedValue timed(const double &slot) {
    TimedValue v;memcpy(&v,&slot,sizeof(v));return v;
}
template<int N,bool dense> static bool add(const Stored &s,void *ctx) {
    auto &j=*static_cast<Job<N>*>(ctx);
    if(j.cancel && j.cancel()) return false;
    auto &q=j.q;auto &sensor=s.snap.sensor;auto &w=s.snap.window;
    if(s.epoch_ms<q.range.from_ms || s.epoch_ms>=q.range.until_ms) return false;
    int first=0;
    if constexpr(N==1) {
        if(sensor.address!=q.keys[0].address)return true;
    } else {
        first=j.first[sensor.address];
        if(first==255)return true;
    }
    const auto dt=s.epoch_ms-q.range.from_ms;
    auto distance=dt-j.bin_start;
    if(distance>=q.step || distance<0) {
        if(distance>=q.step && distance<2*q.step) {
            ++j.bin;
            j.bin_start+=q.step;
        } else {
            j.bin=int(dt/q.step);
            j.bin_start=j.bin*q.step;
        }
        distance=dt-j.bin_start;
    }
    const int k=j.bin;
    const auto off=uint32_t(distance);
    bool matched=false;
    for(auto *it=j.rows+first;it;it=N==1?nullptr:it->next) {
        auto &dst=*it;
        if(sensor.protocol!=dst.protocol || !(sensor.selected&dst.bit)) continue;
        matched=true;
        auto &row=*dst.bucket;
        // The count alone determines whether a bucket has a value. Empty
        // buckets can contain poison from an earlier scan. A first sample
        // adds to +0.0, retaining the original signed-zero behaviour.
        auto &value=row.value[k];
        auto &cell=dst.cells[k];
        void *counter=&cell;
        if constexpr(N!=1 && !dense)counter=row.scratch+sizeof(uint32_t)*k;
        auto count=read_count(counter);
        auto newer=[&](){
            if constexpr(N==1)return !count || off>=timed(value).ms;
            else return dense?newest_dense(row,k,count,off):newest(cell,count,off);
        };
        int m=dst.metric;
        auto &stats=*dst.stats;
        stats.windows.add(s);
        stats.errors+=w.errors;
        if(!w.good) continue;
        if(!stats.count || w.low[m]<stats.minimum) stats.minimum=w.low[m];
        if(!stats.count || w.high[m]>stats.maximum) stats.maximum=w.high[m];
        if(!stats.count || s.epoch_ms>=stats.last_ms) {
            stats.last_ms=s.epoch_ms;stats.last=w.last[m];
        }
        stats.count+=w.good;
        stats.sum+=w.sum[m];
        if(N!=1 && j.cache) {
            value=(count?value:0.)+w.sum[m];
            auto &lo=dst.low[k];
            auto &hi=dst.high[k];
            auto &last=dst.last[k];
            if(!count || w.low[m]<lo) lo=w.low[m];
            if(!count || w.high[m]>hi) hi=w.high[m];
            if(newer()) last=w.last[m];
        } else {
            switch(q.mode) {
            case Statistic::mean: value=(count?value:0.)+w.sum[m];break;
            case Statistic::minimum: if(!count || w.low[m]<value) value=w.low[m];break;
            case Statistic::maximum: if(!count || w.high[m]>value) value=w.high[m];break;
            case Statistic::last:
                if(newer()) {
                    if constexpr(N==1) {
                        TimedValue v{off,w.last[m]};
                        memcpy(&value,&v,sizeof(v));
                    } else value=w.last[m];
                }
                break;
            }
        }
        if(UINT32_MAX-count<w.good) return false;
        count+=w.good;
        memcpy(counter,&count,sizeof(count));
    }
    if(matched && s.basis==TimeBasis::estimated) ++j.estimated;
    return true;
}
template<int N> bool TrendStorage<N>::select(Statistic requested) {
    if(!ok || query.n<1 || query.n>N || requested>Statistic::last) return false;
    if(requested==query.mode) return true;
    auto alt=alternatives;
    if(!alt || !alt->fits(query.n,size)) return false;
    int index=0;
    while(index<3 && alt->mode[index]!=requested) ++index;
    if(index==3) return false;
    for(int i=0;i<query.n;i++) {
        float lo=INFINITY,hi=-INFINITY;
        auto *other=alt->row(index,i,size,query.n);
        auto *displayed=values[i];
        for(int k=0;k<size;k++) {
            auto &current=displayed[k];
            auto &next=other[k];
            float tmp=current;current=next;next=tmp;
            if(current<lo) lo=current;
            if(current>hi) hi=current;
        }
        low[i]=lo;high[i]=hi;
    }
    alt->mode[index]=query.mode;
    query.mode=requested;
    return true;
}
// Chart actions in view.cpp also select cached statistics. Emit the out-of-line
// definitions even when the P4 optimizer inlines every call in this file.
template bool TrendStorage<max_series>::select(Statistic);
template bool TrendStorage<1>::select(Statistic);
template<int N> static bool read_impl(const char *root,const Query &q,TrendStorage<N> &out,
                                     AccumulatorStorage<N> &work,bool (*cancel)(),StatisticBuffer *alt) {
    out.query=q;out.size=0;out.estimated=0;out.any=out.ok=false;out.report={};
    if constexpr(N==1) {
        out.alternatives=nullptr;
        if(alt)return false;
    } else out.alternatives=alt;
    if(q.n<1 || q.n>N || q.mode>Statistic::last || q.step<=0 ||
       q.range.from_ms<=0 || q.range.until_ms<=q.range.from_ms) return false;
    auto span=q.range.until_ms-q.range.from_ms;
    if(q.step!=interval(span,q.step)) return false;
    out.size=int((span+q.step-1)/q.step);
    if(out.size<=0 || out.size>bins) return false;
    const bool dense=out.size>BucketRow::normal;
    // Intervals over 2^24 ms can only cover <=927 bins before the
    // 180-day threshold, then <=1098 daily bins. Guard future policies.
    if(dense && q.step>(1LL<<24))return false;
    out.values.stride=out.size;
    if(alt && !alt->fits(q.n,out.size)) alt=out.alternatives=nullptr;
    if(alt) for(int i=0;i<3;i++) alt->mode[i]=Statistic(i+1);
    for(int i=0;i<q.n;i++) {
        auto &key=q.keys[i];auto *m=lookup(key.protocol);
        if(!m || key.metric>=m->count || key.address<1 || key.address>247) return false;
        if(N==1 || dense)memset(out.values[i],0,sizeof(uint32_t)*out.size);
        else if constexpr(N!=1) memset(work.data[i].scratch,0,sizeof(uint32_t)*out.size);
        auto &r=work.output[i];
        r.cells=out.values[i];r.bucket=&work.data[i];r.stats=&out.stats[i];
        if(alt) {
            r.low=alt->row(0,i,out.size,q.n);
            r.high=alt->row(1,i,out.size,q.n);
            r.last=alt->row(2,i,out.size,q.n);
        }
        out.low[i]=INFINITY;out.high[i]=-INFINITY;
    }
    memset(out.stats,0,sizeof(out.stats));
    if constexpr(N!=1)memset(work.first,255,sizeof(work.first));
    for(int i=q.n-1;i>=0;i--) {
        auto &r=work.output[i];
        r.metric=q.keys[i].metric;
        r.bit=uint8_t(1u<<r.metric);
        r.protocol=q.keys[i].protocol;
        if constexpr(N!=1) {
            auto &head=work.first[q.keys[i].address];
            r.next=head==255?nullptr:work.output+head;
            head=uint8_t(i);
        }
    }
    Job<N> job{q,work.output,work.first,out.estimated,alt!=nullptr,cancel};
    if(!visit(root,q.range,N!=1 && dense?add<N,true>:add<N,false>,&job,out.report,cancel,&work.index)) return false;
    // Publish the selected statistic while retiring the private scratch cells.
    // Keep the validated float mean in its place in the alternative cache.
    const bool swap=alt && q.mode!=Statistic::mean;
    const bool average=alt || q.mode==Statistic::mean;
    if(swap) alt->mode[int(q.mode)-1]=Statistic::mean;
    for(int i=0;i<q.n;i++) {
        auto &dst=work.output[i];
        auto *row=dst.cells;
        auto *other=swap ? (q.mode==Statistic::minimum ? dst.low :
                           q.mode==Statistic::maximum ? dst.high : dst.last) : nullptr;
        float low=INFINITY,high=-INFINITY;
        for(int k=0;k<out.size;k++) {
            uint32_t count;
            if constexpr(N==1)count=read_count(row+k);
            else count=dense ? read_count(row+k)
                             : read_count(work.data[i].scratch+sizeof(uint32_t)*k);
            if(!count) {
                row[k]=NAN;
                if(alt) dst.low[k]=dst.high[k]=dst.last[k]=NAN;
                continue;
            }
            const auto &slot=work.data[i].value[k];
            const double value=N==1 && q.mode==Statistic::last ? timed(slot).reading : slot;
            float v=float(average?value/count:value);
            if(!isfinite(v)) return false;
            if(other) {
                float requested=other[k];
                other[k]=v;
                v=requested;
            }
            row[k]=v;
            out.any=true;
            if(v<low) low=v;
            if(v>high) high=v;
        }
        out.low[i]=low;out.high[i]=high;
    }
    if(out.report.epoch!=Journal::epoch()) return false;
    out.ok=true;
    return true;
}
bool read_trend(const char *root,const Query &q,Trend &out,Accumulator &work,bool (*cancel)(),StatisticBuffer *alt) {
    return read_impl(root,q,out,work,cancel,alt);
}
bool read_trend(const char *root,const Query &q,TrendStorage<1> &out,AccumulatorStorage<1> &work,bool (*cancel)()) {
    return read_impl(root,q,out,work,cancel,nullptr);
}
}
