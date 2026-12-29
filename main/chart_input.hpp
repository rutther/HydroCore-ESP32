#pragma once
#include "trace_runs.hpp"

namespace hc::chart {
// Pixel coordinates on the fixed 1024 x 600 display. The boundary pixels
// are inclusive. The ordinate is not part of the touchable time axis.
struct Bounds {
    int x,y,right,bottom;
    static constexpr int inset=6;
    constexpr int origin() const {return x+inset;}
    constexpr int width() const {return right-x-2*inset;}
    constexpr int height() const {return bottom-y-2*inset;}
};
constexpr Bounds bounds(bool full,bool single) {
    return {(full?20:283)+(single?92:0),full?60:110,1003,full?560:496};
}
// -1 means return to the interval, -2 means reject the input.
template<class Valid>
inline int pick(int64_t span,int64_t step,int x,int width,int previous,Valid valid) {
    int k=axis::bucket(span,step,x,width);
    if(k<0 || previous < -1 || (previous>=0 && previous>(span-1)/step)) return -2;
    // A projected center at 171.96 is drawn at column 171, NOT 172.
    // Resolve that column before falling back to its left time boundary.
    // Don't reach into a neighbouring column across an actual gap.
    if(x>=0 && x<width) {
        const int end=axis::bucket(span,step,x+1,width);
        int64_t best=INT64_MAX;
        for(int j=k;j<=end;++j) {
            int64_t pos=axis::center(span,step,j)*width;
            if(pos/span!=x || !valid(j)) continue;
            int64_t offset=2*(pos-span*x)-span;
            if(offset<0) offset=-offset;
            if(offset<best) {k=j;best=offset;}
        }
    }
    if(previous>=0) {
        int delta=trace_column(span,step,k,width)-trace_column(span,step,previous,width);
        if(delta>=-12 && delta<=12) return -1;
    }
    return k;
}
inline int pick(int64_t span,int64_t step,int x,int width,int previous) {
    return pick(span,step,x,width,previous,[](int){return true;});
}
// Include every sample whose projected center shares the boundary pixel.
// At sparse zoom levels the empty space still belongs to its time bin.
inline int edge(int64_t span,int64_t step,int x,int width,bool right) {
    int i=axis::bucket(span,step,x,width);
    if(i<0 || x<0 || x>=width) return i;
    int last=axis::bucket(span,step,x+1,width);
    for(int j=i;j<=last;j++) {
        if(trace_column(span,step,j,width)!=x) continue;
        if(!right) return j;
        i=j;
    }
    return i;
}
inline int index(const int *ids,int count,int id) {
    for(int k=0;k<count;k++) if(ids[k]==id) return k;
    return -1;
}
// Only mutate the plotted series. Card values, cursor and query stay intact.
inline bool toggle(int *ids,int &count,int capacity,int id) {
    if(!ids || count<0 || count>capacity || id<0) return false;
    int k=index(ids,count,id);
    if(k<0) {
        if(count==capacity) return false;
        ids[count++]=id;
    } else {
        for(int j=k+1;j<count;j++) ids[j-1]=ids[j];
        --count;
    }
    return true;
}
}
