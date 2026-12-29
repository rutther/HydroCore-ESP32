#pragma once
#include <stdint.h>

// No graphics, OS, heap or wall-clock dependency. Durations in milliseconds.
namespace hc {
constexpr int bins=4320;
constexpr int64_t hour_ms=3600000, day_ms=24*hour_ms;
inline int64_t interval(int64_t span,int64_t requested=0) {
    if(span<=0 || span>3*366*day_ms) return 0;
    int64_t floor=span>=180*day_ms?day_ms:span>=7*day_ms?hour_ms:10000;
    if(requested<span && requested>=floor && requested<=day_ms && (span+requested-1)/requested<=bins) return requested;
    if(span>=7*day_ms) return floor;
    const int seconds[]={10,30,60,180,300,600,900,1800,3600};
    for(int step:seconds) if(span<=720000LL*step) return step*1000;
    return hour_ms;
}
namespace axis {
// Compute floor(age*width/span) with one division per plot. With age <= span
// the truncated reciprocal can undershoot by at most one pixel. The remainder
// is below twice span, so its low word suffices even when age*width wraps.
struct LiveAxis {
    int64_t span;
    int width;
    uint32_t factor;
    LiveAxis(int w,int64_t s): span(s),width(w),
        factor(w>0 && w<s && s<=INT32_MAX ? uint32_t((uint64_t(w)<<32)/uint32_t(s)) : 0) {}
    int offset(int64_t age) const {
        if(span<=0) return 0;
        if(!factor || uint64_t(age)>uint64_t(span)) return int(age*width/span);
        const uint32_t t=uint32_t(age),q=uint32_t((uint64_t(t)*factor)>>32);
        return int(q+(t*uint32_t(width)-q*uint32_t(span)>=uint32_t(span)));
    }
};
constexpr int64_t limit=1095*day_ms;
inline int64_t center(int64_t span,int64_t step,int j) {
    if(span<=0 || step<=0 || j<0 || j>(span-1)/step) return -1;
    int64_t left=j*step;
    return left+((span-left)<step ? span-left : step)/2;
}
// Half-open buckets. Clamp the last pixel to the last nonempty time slice.
inline int bucket(int64_t span,int64_t step,int x,int width) {
    if(span<=0 || span>1098*day_ms || step<=0 || width<=0 || width>1000000) return -1;
    if((span-1)/step>=bins) return -1;
    if(x<=0) return 0;
    return int((x>=width?span-1:span*x/width)/step);
}
struct Window {int64_t span,end;};
inline Window transform(Window old,int width,int anchor,int target,int before,int after) {
    if(old.span<=0 || old.span>1098*day_ms || width<=0 || width>1000000 ||
       before<=0 || before>1000000 || after<=0 || after>1000000 ||
       anchor<0 || anchor>width || target<0 || target>width ||
       old.end<0 || old.end>INT64_MAX-limit) return old;
    auto pivot=old.end-old.span*(width-anchor)/width;
    auto span=old.span*before/after;
    if(span<600000) span=((span+500)/1000)*1000;
    if(span<60000) span=60000;
    if(span>limit) span=limit;
    return {span,pivot+span*(width-target)/width};
}
}
}
