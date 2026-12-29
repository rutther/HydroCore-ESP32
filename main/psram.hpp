#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace hc {
// Raw storage, trivially copied by the FreeRTOS queue. Only the owner may
// release it. Keep the original address, never free the interior pointer.
template<class T> struct PsramBlock {
    void *base=nullptr;
    static constexpr size_t pad=alignof(T)>4?alignof(T)-1:0;
    static PsramBlock allocate(size_t extra=0) {
        if(extra>SIZE_MAX-sizeof(T)-pad) return {};
        return {heap_caps_malloc(sizeof(T)+pad+extra,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)};
    }
    T *get() const {
        if(!base) return nullptr;
        // No extra gap is needed on P4 for alignments up to four.
        const size_t gap=(-reinterpret_cast<uintptr_t>(base))&(alignof(T)-1);
        return reinterpret_cast<T*>(static_cast<unsigned char*>(base)+gap);
    }
    void release() {
        if(base) heap_caps_free(base);
        base=nullptr;
    }
};
// For controller-lifetime objects only.
template<class T> void *psram_storage() {
    return PsramBlock<T>::allocate().get();
}
}

