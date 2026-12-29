#pragma once
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif
namespace hc {
// A second, independent gate for the SD task's non-journal writes.
// Export alone may nest AllocationLock -> SegmentLock -> CardMetadata.
// Readers need neither this gate nor a wait for audit/config sync.
class AllocationLock {
#ifdef ESP_PLATFORM
    static inline SemaphoreHandle_t mutex=nullptr;
    bool held=true;
public:
    static bool initialize() {mutex=xSemaphoreCreateMutex();return mutex!=nullptr;}
    AllocationLock() {xSemaphoreTake(mutex,portMAX_DELAY);}
    void release() {if(held){held=false;xSemaphoreGive(mutex);}}
#else
public:
    AllocationLock() {}
    void release() {}
#endif
    ~AllocationLock() {release();}
    AllocationLock(const AllocationLock &)=delete;
    AllocationLock &operator=(const AllocationLock &)=delete;
};
}
