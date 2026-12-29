#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include <stdint.h>
namespace hc {
// Read a task's own water mark, never a handle which may have been deleted.
// Missing observations remain distinct from an exhausted stack (zero).
class StackProbe {
    unsigned minimum=UINT32_MAX;
    int64_t next=0;  // only the periodic owner task updates this
public:
    unsigned value() const {return __atomic_load_n(&minimum,__ATOMIC_RELAXED);}
    void measure() {
        unsigned observed=uxTaskGetStackHighWaterMark(nullptr);
        unsigned prior=value();
        while(observed<prior && !__atomic_compare_exchange_n(&minimum,&prior,observed,true,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
    }
    void periodic() {
        auto now=esp_timer_get_time();
        if(now>=next) {measure();next=now+5000000;}
    }
};
struct SampleOnExit {
    StackProbe &probe;
    ~SampleOnExit(){probe.measure();}
};
struct StackProbes {
    StackProbe main,ui,store,trend,copy,network,ntp,health,live,download;
};
}
