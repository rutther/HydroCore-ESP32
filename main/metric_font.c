#include "metric_font.h"
#include <string.h>
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "A4 expansion requires little endian"
#endif
static inline uint32_t glyph_id(uint32_t cp)
{
    if(cp >= 32 && cp <= 126) return cp - 31;
    if(cp > 65535) return 0;
    unsigned page = hc_page[cp >> 8];
    if(!page) return 0;
    uint32_t group = hc_group[(page-1)*16 + ((cp >> 4)&15)];
    uint32_t bit = 1u << (cp & 15);
    if(!(group & bit)) return 0;
    // Population count of the lower occupied bits in a 16-bit word.
    unsigned n = group & (bit-1);
    n -= (n>>1) & 0x5555;
    n = (n & 0x3333) + ((n>>2) & 0x3333);
    n = (n + (n>>4)) & 0x0f0f;
    return (group>>16) + ((n + (n>>8)) & 31);
}

bool hc_lookup_v5(const lv_font_t *font,lv_font_glyph_dsc_t *out,uint32_t cp,uint32_t next)
{
    (void)next;  // All three source fonts have kerning disabled.
    const hc_a4_v5_t *f=font->dsc;
    unsigned id=glyph_id(cp=='\t' ? ' ' : cp);
    if(!id || id>f->count) return false;
    const hc_metric_t *m=f->metrics + (f->glyphs[id-1] >> 22);
    unsigned scale=cp=='\t' ? 2u : 1u;
    out->adv_w=(m->advance*scale+8) >> 4;
    out->box_w=m->width*scale;
    out->box_h=m->height;
    out->ofs_x=m->x;
    out->ofs_y=m->y;
    out->format=LV_FONT_GLYPH_FORMAT_A4;
    out->stride=0;
    out->is_placeholder=false;
    out->gid.index=id;
    return true;
}

// All entries together fit in one aligned 64-byte line.
// One uint16_t literal is two consecutive bytes, little endian.
// High 16 bits of control are consumption. Its low half masks the literal.
typedef struct {uint32_t control;uint16_t mult,add;} Rule;
_Static_assert(sizeof(Rule)==8,"size");
static const Rule rules[8] __attribute__((aligned(64)))={
    {0,0,0},{0,0,65535},{65536+255,1,0},{65536+255,256,0},
    {65536+255,1,65280},{65536+255,256,255},{65536+255,257,0},{131072+65535,1,0}
};
static inline uint32_t pixels4(unsigned x){
    x=(x|(x<<8))&0x00ff00ffu;
    x=((x>>4)|(x<<8))&0x0f0f0f0fu;
    return x|(x<<4);
}
// Only the fallback for padded scanlines. Same block order and no aliasing.
static void padded(const uint8_t *src,uint8_t *dst,unsigned w,unsigned h,unsigned stride)
{
    unsigned n=w*h,col=0,tags=0;
    for(unsigned i=0;i<n;i+=4) {
        unsigned v;
        if(n-i>=4) {
            if(!(i&31u)) {
                unsigned left=(n-i)/4;
                tags=src[0]|((unsigned)src[1]<<8)|((unsigned)src[2]<<16);
                src+=left>=8?3:(left*3+7)/8;
            }
            const Rule *r=&rules[tags&7];
            unsigned literal=src[0]|((unsigned)src[1]<<8);
            v=pixels4((literal&r->control)*r->mult+r->add);
            src+=r->control>>16;
            tags>>=3;
        } else v=pixels4(src[0]|((unsigned)src[1]<<8));
        for(unsigned j=0;j<4 && i+j<n;j++) {
            *dst++=(uint8_t)v;
            v>>=8;
            if(++col==w) {dst+=stride-w;col=0;}
        }
    }
}


// The generated stream always ends with TWO addressable sentinel bytes.
static void compact(const uint8_t *src,uint8_t *dst,unsigned w,unsigned h,unsigned stride) {
    if(stride!=w || ((uintptr_t)dst&3u)) {
        padded(src,dst,w,h,stride);
        return;
    }
    dst=__builtin_assume_aligned(dst,4);
    unsigned n=w*h,groups=n/4;
    while(groups) {
        const unsigned len=groups>8?8:groups;
        unsigned tags=src[0]|((unsigned)src[1]<<8)|((unsigned)src[2]<<16);
        src+=(len*3+7)/8;
        for(unsigned j=0;j<len;j++) {
            const Rule *rule=&rules[tags&7];
            unsigned value=src[0]|((unsigned)src[1]<<8);
            unsigned v=pixels4((value&rule->control)*rule->mult+rule->add);
            memcpy(dst+4*j,&v,4);
            src+=rule->control>>16;
            tags>>=3;
        }
        dst+=4*len;
        groups-=len;
    }
    for(unsigned i=0;i<(n&3u);i++)dst[i]=((src[i/2]>>(i&1?0:4))&15u)*17u;
}


// Bytes 0..3 carry pixels 0..3 in their low halves and 4..7 in
// their high halves. A partial final block keeps its original A4 layout.
static inline uint32_t widen4(uint32_t v)
{
    v &= 0x0f0f0f0fu;
    return v | (v << 4);
}

static void direct_a4(const uint8_t *src,uint8_t *dst,unsigned w,unsigned h,unsigned stride)
{
    unsigned n=w*h;
    if(stride!=w || ((uintptr_t)dst&3u)) {
        unsigned col=0;
        for(unsigned i=0;i<n;i++) {
            unsigned j=i&7u;
            unsigned b;
            if((i&~7u)+8<=n) {
                b=src[j&3u]>>(j>=4?4:0);
                if(j==7) src+=4;
            } else b=src[j/2]>>(j&1u?0:4);
            *dst++=(b&15u)*17u;
            if(++col==w) {dst+=stride-w;col=0;}
        }
        return;
    }
    src=__builtin_assume_aligned(src,4);
    dst=__builtin_assume_aligned(dst,4);
    while(n>=8) {
        uint32_t x;
        memcpy(&x,src,4);
        uint32_t a=widen4(x),b=widen4(x>>4);
        memcpy(dst,&a,4);
        memcpy(dst+4,&b,4);
        src+=4;
        dst+=8;
        n-=8;
    }
    for(unsigned i=0;i<n;i++) dst[i]=((src[i/2]>>(i&1u?0:4))&15u)*17u;
}


const void *hc_bitmap_v5(lv_font_glyph_dsc_t *glyph,lv_draw_buf_t *buf)
{
    const hc_a4_v5_t *f=glyph->resolved_font->dsc;
    unsigned id=glyph->gid.index;
    if(!id || id>f->count) return NULL;
    uint32_t code=f->glyphs[id-1];
    const uint8_t *src=f->pixels+(code&0x1fffffu);
    if(glyph->req_raw_bitmap || !buf) return NULL;
    const hc_metric_t *m=f->metrics+(code>>22);
    unsigned w=m->width,h=m->height;
    if(!w || !h) return NULL;
    uint32_t stride=lv_draw_buf_width_to_stride(w,LV_COLOR_FORMAT_A8);
    uint8_t *dst=buf->data;
    if(code&0x200000u) direct_a4(src,dst,w,h,stride);
    else compact(src,dst,w,h,stride);
    lv_draw_buf_flush_cache(buf,NULL);
    return buf;
}
