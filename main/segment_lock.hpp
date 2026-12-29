#pragma once
// No storage lock may be held while invoking a consumer or waiting on a network socket.
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif
namespace hc {
class SegmentLock {
public:
#ifdef ESP_PLATFORM
    static SemaphoreHandle_t mutex;
    static bool initialize() {mutex=xSemaphoreCreateMutex();return mutex!=nullptr;}
    SegmentLock() {xSemaphoreTake(mutex,portMAX_DELAY);}
    ~SegmentLock() {xSemaphoreGive(mutex);}
#else
    // Native tests & preview run all consumers synchronously.
    static bool initialize() {return true;}
    SegmentLock() {}
    ~SegmentLock() {}
#endif
    SegmentLock(const SegmentLock &)=delete;
    SegmentLock &operator=(const SegmentLock &)=delete;
};
}
