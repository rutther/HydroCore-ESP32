/* RGB565, 1024 x 600, zero rotation. Caller owns a detached CPU target.
 * All geometry is inclusive, as in LVGL. Scratch space depends only on
 * the number of dirty inputs, never on the number of resulting gaps. */
#ifndef HC_ROWS_COPY
#define HC_ROWS_COPY memcpy
#endif
static bool hc_rect_ok(const lv_area_t *r) {
    return 0 <= r->x1 && r->x1 <= r->x2 && r->x2 < 1024 &&
           0 <= r->y1 && r->y1 <= r->y2 && r->y2 < 600;
}
static inline void hc_row_segment(uint8_t *to, const uint8_t *from,
                                  int x, int end, int y, int stop) {
    const size_t width = (size_t)(end-x)*2;
    size_t offset = (size_t)y*2048 + (size_t)x*2;
    if (width == 2048) {
        HC_ROWS_COPY(to+offset,from+offset,width*(size_t)(stop-y));
        return;
    }
    for (; y < stop; ++y, offset+=2048)
        HC_ROWS_COPY(to+offset,from+offset,width);
}
static bool hc_repair_rows(void *destination, const void *source,
                           const lv_area_t *pending, unsigned pn,
                           const lv_area_t *fresh, unsigned fn) {
    if (!destination || !source || source==destination ||
        pn>LV_INV_BUF_SIZE || fn>LV_INV_BUF_SIZE ||
        (pn && !pending) || (fn && !fresh)) return false;
    uint8_t order[LV_INV_BUF_SIZE];
    for (unsigned i=0; i<pn; ++i) if (!hc_rect_ok(&pending[i])) return false;
    for (unsigned i=0; i<fn; ++i) {
        if (!hc_rect_ok(&fresh[i])) return false;
        unsigned at=i;
        while (at && fresh[order[at-1]].x1>fresh[i].x1) {
            order[at]=order[at-1];
            --at;
        }
        order[at]=(uint8_t)i;
    }
    for (unsigned p=0; p<pn; ++p) {
        const lv_area_t *box=&pending[p];
        const int end=box->x2+1;
        for (int y=box->y1; y<=box->y2;) {
            // Reuse identical horizontal spans until an active edge changes.
            int stop=box->y2+1;
            for (unsigned i=0;i<fn;++i) {
                const lv_area_t *r=&fresh[i];
                if (r->x2<box->x1 || r->x1>=end || r->y2<y) continue;
                int edge=r->y1>y ? r->y1 : r->y2+1;
                if (edge<stop) stop=edge;
            }
            int x=box->x1;
            for (unsigned i=0;i<fn && x<end;++i) {
                const lv_area_t *r=&fresh[order[i]];
                if (r->x1>=end) break;
                if (r->y1>y || r->y2<y || r->x2<x) continue;
                if (x<r->x1) hc_row_segment((uint8_t*)destination,(const uint8_t*)source,x,r->x1,y,stop);
                x=r->x2+1;
            }
            if (x<end) hc_row_segment((uint8_t*)destination,(const uint8_t*)source,x,end,y,stop);
            y=stop;
        }
    }
    return true;
}

