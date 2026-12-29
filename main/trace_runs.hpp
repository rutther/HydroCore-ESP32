#pragma once
#include <math.h>
#include "time_axis.hpp"
namespace hc {
inline int trace_column(int64_t span,int64_t step,int j,int width) {
    return int(axis::center(span,step,j)*width/span);
}
inline int trace_row(double v,double lo,double hi,int height) {
    if(!isfinite(v)) return -1;
    return hi>lo?int(height*(hi-v)/(hi-lo)):height/2;
}
// For a run of consecutive valid bins in one physical pixel column, all
// internal segments are vertical. Their exact union is [min,max). Incoming
// and outgoing slopes still use the first and last values. Split at EVERY gap.
template<typename Stroke,typename Dot>
auto run_emitter(int &px,int &py,int top,int bottom,Stroke &stroke,Dot &dot) {
    return [&,top,bottom](int col,int first,int low,int high,int last,bool many,bool end) __attribute__((always_inline)) {
        auto visible=[&](int a,int b){return !(a<top && b<top) && !(a>bottom && b>bottom);};
        if(py>=0 && visible(py,first)) stroke(px,py,col,first);
        if(py<0 && visible(first,first)) dot(col,first);
        if(low<high && visible(low,high)) stroke(col,low,col,high);
        if(end && (py>=0 || many) && visible(last,last)) dot(col,last);
        px=col;py=last;
    };
}
template<typename X,typename Y,typename Stroke,typename Dot>
void trace_runs(int size,X x,Y y,int top,int bottom,Stroke stroke,Dot dot) {
    int px=0,py=-1;
    auto emit=run_emitter(px,py,top,bottom,stroke,dot);

    for(int j=0;j<size;) {
        int first=y(j);
        if(first<0) {py=-1;j-=first;continue;} // Cached gaps encode their remaining length.
        int col=x(j),low=first,high=first,last=first;
        int start=j++;
        while(j<size && x(j)==col) {
            int v=y(j);
            if(v<0) break;
            if(v<low) low=v;
            if(v>high) high=v;
            last=v;++j;
        }
        emit(col,first,low,high,last,j>start+1,j==size || y(j)<0);
    }
}
template<typename Stroke,typename Dot>
void trace_dense(int size,int width,const int16_t *ends,const int16_t *y,int top,int bottom,Stroke stroke,Dot dot) {
    int px=0,py=-1,j=0;
    auto emit=run_emitter(px,py,top,bottom,stroke,dot);
    for(int col=0;col<width;++col){
        int end=ends[col];
        if(j<end && y[j]<-1) {
            col=-2-y[j];
            j=ends[col];py=-1;
            continue;
        }
        while(j<end) {
            int first=y[j];
            if(first<0){py=-1;++j;continue;}
            int low=first,high=first,last=first,start=j++;
            while(j<end){
                int v=y[j];
                if(v<0)break;
                if(v<low)low=v;
                if(v>high)high=v;
                last=v;++j;
            }
            emit(col,first,low,high,last,j>start+1,j==size || y[j]<0);
        }
    }
}
}
