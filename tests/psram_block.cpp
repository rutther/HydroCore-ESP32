// Simulate the two possible P4 byte-heap alignments, including rejection
// and byte-copy handoff. Keep guards outside the actual request.
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "trend.hpp"
static constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
alignas(16) static unsigned char data[sizeof(hc::ChartCapture)+hc::max_lines*hc::bins*sizeof(float)+64];
static unsigned char *origin;
static size_t occupied;
static unsigned shift;
static bool reject;
static void *heap_caps_malloc(size_t n,int caps) {
    assert(!origin && caps==3 && n<sizeof(data)-32);
    if(reject)return nullptr;
    occupied=n;
    origin=data+16+shift;
    origin[-1]=0xde;
    origin[n]=0xad;
    return origin;
}
static void heap_caps_free(void *p) {
    assert(origin && p==origin && origin[-1]==0xde && origin[occupied]==0xad);
    origin=nullptr;
}
#include "psram.hpp"
using Block=hc::PsramBlock<hc::ChartCapture>;
static_assert(sizeof(Block)==sizeof(void*) && __is_trivially_copyable(Block));
int main() {
    reject=true;
    Block b=Block::allocate();
    assert(!b.get());b.release();
    reject=false;
    assert(!Block::allocate(SIZE_MAX).get() && !origin);
    for(shift=0;shift<=4;shift+=4) {
        for(unsigned n=0;n<=hc::bins*hc::max_lines;++n) {
            auto source=Block::allocate(n*sizeof(float));
            auto p=source.get();
            assert(p && uintptr_t(p)%alignof(hc::ChartCapture)==0);
            auto offset=reinterpret_cast<unsigned char *>(p)-origin;
            assert(offset>=0 && size_t(offset)+sizeof(*p)+n*sizeof(float)<=occupied);
            memset(p,0x17,sizeof(*p));
            if(n)memset(reinterpret_cast<unsigned char *>(p)+sizeof(*p)+(n-1)*sizeof(float),0x35,sizeof(float));
            Block job{};
            memcpy(&job,&source,sizeof(source));
            assert(job.get()==p);
            job.release();
            assert(!job.get() && !origin);
        }
    }
    puts("PASS: PSRAM block handoff, alignment, capacity, failure and guards");
}
