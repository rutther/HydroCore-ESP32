// Store the allocator's base in both slots. The producer and the consumer
// use this same projection. No adjusted pointer is ever passed to free.
static inline uint8_t *hc_payload(uint8_t *base)
{
    return base ? base + ((-(uintptr_t)base) & 63u) : NULL;
}

// Called only on slot growth. Keep the normal SDIO loops at -O2.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("Os")))
#endif
static __attribute__((noinline)) void *hc_grow_slot(size_t bytes)
{
    const unsigned caps=MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const unsigned local=MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    // Only full SDIO blocks are eligible for external DMA. Keep the driver
    // allocation for all other sizes. The counters never promise a fit.
    const int valid=bytes && bytes <= 65024u && !(bytes & 511u);
    if (valid && bytes >= 30720u) {
        // Only the SDIO reader grows the slots. Decide at first use, after
        // boot allocations. A later expansion must not switch to internal
        // solely because other tasks have just filled their statistics.
        enum { undecided=0, standard, prefer_external };
        if (double_buf.hc_external==undecided)
            double_buf.hc_external=heap_caps_get_free_size(caps)>=4u*1024*1024 ?
                                   prefer_external : standard;
        if (double_buf.hc_external==prefer_external) {
            void *large=heap_caps_aligned_alloc(128,bytes,caps | MALLOC_CAP_DMA);
            if (large) return large;
        }
    }
    void *primary=MEM_ALLOC(bytes);
    if (primary || !valid) return primary;
    if (heap_caps_get_largest_free_block(caps) >= bytes + HC_SPARE) {
        void *external=heap_caps_aligned_alloc(128,bytes,caps | MALLOC_CAP_DMA);
        if (external) return external;
    }
    // malloc checks the fit itself. Avoid a second full heap walk.
    uint8_t *base=heap_caps_malloc(bytes,local);
    if (!base) return NULL;
    if ((uintptr_t)base & 63u) {
        // Realloc may move the block, so request the maximum possible gap.
        uint8_t *larger=heap_caps_realloc(base,bytes+63u,local);
        if (!larger) {
            heap_caps_free(base);
            return NULL;
        }
        base=larger;
    }
    uint8_t *p=hc_payload(base);
    if (esp_ptr_dma_capable(p) && esp_ptr_dma_capable(p+bytes-1)) return base;
    heap_caps_free(base);
    return NULL;
}

