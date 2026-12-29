#pragma once
#include "lvgl.h"
// One byte per Unicode high byte. Each occupied page has 16 groups of
// 16 characters. A group stores its first 1-based glyph ID and occupancy.
typedef struct {
    uint16_t advance;
    uint8_t width,height;
    int8_t x,y;
} hc_metric_t;
typedef struct {
    const uint32_t *glyphs;
    const hc_metric_t *metrics;
    const uint8_t *pixels;
    uint32_t count;
} hc_a4_v5_t;

bool hc_lookup_v5(const lv_font_t *,lv_font_glyph_dsc_t *,uint32_t,uint32_t);
const void *hc_bitmap_v5(lv_font_glyph_dsc_t *,lv_draw_buf_t *);
extern const uint8_t hc_page[256];
extern const uint32_t hc_group[];

