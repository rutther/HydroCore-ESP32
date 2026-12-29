#pragma once
// Force-included for LVGL 9.5's lv_event.c only. The display collects temporary
// label listeners during layout. Preserve its pointer vector between layouts,
// never the listeners. Normal one-handler widgets still have just one slot.
// LVGL tears the vector down itself when the last listener is removed.
#include "src/misc/lv_event_private.h"
#include "src/stdlib/lv_mem.h"

static inline lv_result_t hc_event_append(lv_array_t *array, const void *item)
{
    // lv_event_add passes &dsc. The display may already have refresh and
    // adapter listeners. Try once at the start of each group of labels.
    const uint32_t layout=LV_EVENT_UPDATE_LAYOUT_COMPLETED;
    if(array->inner_alloc && lv_array_capacity(array)<128 && lv_array_size(array)>0 &&
       item && (*(lv_event_dsc_t *const *)item)->filter==layout &&
       (*(lv_event_dsc_t *const *)lv_array_back(array))->filter!=layout) {
        // lv_array_resize asserts on allocation failure even for an optional
        // reserve. Leave the original buffer intact for ordinary +4 growth.
        uint8_t *data=lv_realloc(array->data,128 * sizeof(lv_event_dsc_t *));
        if(data) {
            array->data=data;
            array->capacity=128;
        }
    }
    return lv_array_push_back(array, item);
}

static inline bool hc_event_compact(lv_array_t *array, uint32_t kept)
{
    // cleanup_event_list_core already freed removed descriptors and moved
    // survivors to [0,kept). A failed shrink must never expose stale entries.
    if(kept && kept <= lv_array_size(array)) {
        array->size = kept;
        return true;
    }
    return lv_array_resize(array, kept);
}

#define lv_array_push_back hc_event_append
#define lv_array_resize hc_event_compact
