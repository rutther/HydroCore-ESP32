#pragma once
#include "trend.hpp"
#include "trace_runs.hpp"
namespace hc {
// The raw trend remains the authority for all hit tests and statistics.
// Reuse coordinates across LVGL's strip callbacks for the same immutable result.
struct Projection {
    int w,h,size;
    // Small results store one column per bin. For larger results x[c] is
    // the exclusive end of pixel column c. Only the current mode is read.
    static constexpr int columns=1024;
    static_assert(bins<=INT16_MAX);
    int16_t x[columns],y[max_lines][bins];
    // slot[i] is one-based. A card may become a line without a new
    // history read, so the plotted series need not occupy the first ten rows.
    uint8_t slot[max_series];
    uint8_t used;
    static_assert(max_series<=16);
    // The displayed time and the cursor refer to the same point in a time bucket.
    static int64_t offset_ms(const Query &q,int j) {
        auto span=q.range.until_ms-q.range.from_ms;
        return axis::center(span,q.step,j);
    }
    static int column(const Query &q,int j,int width) {
        return trace_column(q.range.until_ms-q.range.from_ms,q.step,j,width);
    }
    static int row(const Trend &t,int i,int j,int height) {
        return trace_row(t.values[i][j],t.low[i],t.high[i],height);
    }
    void prepare(const Trend &t,int width,int height) {
        if(w==width && h==height && size==t.size) return;
        for(auto &s:slot) s=0;
        used=0;
        w=width;h=height;size=t.size;
        if(width<=0 || width>columns) return;
        if(t.size<=columns) {
            for(int j=0;j<t.size;j++) x[j]=int16_t(column(t.query,j,width));
        } else {
            int c=0;
            for(int j=0;j<t.size;++j) {
                int col=column(t.query,j,width);
                while(c<col) x[c++]=int16_t(j);
            }
            while(c<width) x[c++]=int16_t(t.size);
        }
    }
    // Mark only complete blank columns. Partial gaps inside a column
    // must still split the line. The sentinel encodes the last blank column.
    void blanks(int16_t *row) const {
        int last=w-1;
        for(int c=w-1;c>=0;--c) {
            int first=c?x[c-1]:0;
            int j=first;
            while(j<x[c] && row[j]<0) ++j;
            if(j<x[c]) last=c-1;
            else if(first<x[c]) row[first]=int16_t(-2-last);
        }
    }
    // Protect all lines in this frame before replacing a past line.
    // Otherwise a one-line change can evict the nine retained lines in turn.
    // Inline to keep the P4 draw path within its original stack frame.
    [[gnu::always_inline]] void show(const Trend &t,uint16_t keep) {
        if(w<=0 || w>columns || h<=0 || h>INT16_MAX || size!=t.size) return;
        for(int i=0;i<t.query.n;i++) {
            if(!(keep&(1u<<i)) || slot[i]) continue;
            if(used<max_lines) slot[i]=++used;
            else {
                int old=0;
                while(old<max_series && (!slot[old] || (keep&(1u<<old)))) ++old;
                if(old==max_series) return; // Missing rows use exact tracing.
                slot[i]=slot[old];slot[old]=0;
            }
            auto *dest=y[slot[i]-1];
            for(int j=0;j<t.size;j++) dest[j]=int16_t(row(t,i,j,h));
            if(t.size>columns) blanks(dest);
            else {
                // Short rows advance by bin instead of column.
                int skip=0;
                for(int j=t.size-1;j>=0;--j) {
                    if(dest[j]<0) dest[j]=int16_t(--skip);
                    else skip=0;
                }
            }
        }
    }
};
template<typename Stroke,typename Dot>
void trace_columns(const Trend &t,int series,const Projection *cache,int width,int height,
                   int top,int bottom,Stroke stroke,Dot dot) {
    auto *data=cache && cache->size==t.size && cache->w==width && cache->h==height &&
        cache->slot[series]?cache->y[cache->slot[series]-1]:nullptr;
    if(!data) {
        trace_runs(t.size,[&](int j){return Projection::column(t.query,j,width);},
            [&](int j){return Projection::row(t,series,j,height);},top,bottom,stroke,dot);
    } else if(t.size<=Projection::columns) {
        trace_runs(t.size,[&](int j){return int(cache->x[j]);},
            [&](int j){return int(data[j]);},top,bottom,stroke,dot);
    } else {
        trace_dense(t.size,width,cache->x,data,top,bottom,stroke,dot);
    }
}
}
