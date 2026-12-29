#pragma once
#include <stdint.h>
#if defined(ESP_PLATFORM) || defined(HC_TEST_VOLUME)
#include "sd_gate.h"
#endif
namespace hc {
// No filesystem calls, allocation or locks. Admission must consult the
// current drive even if the caller copied a healthy display frame earlier.
inline bool isolated() {
#if defined(ESP_PLATFORM) || defined(HC_TEST_VOLUME)
    return hc_sd_failure()!=0;
#else
    return false;
#endif
}
struct Staging {
#if defined(ESP_PLATFORM) || defined(HC_TEST_VOLUME)
    static inline uint32_t active=0;
    bool writing=true;
    Staging(){
        __atomic_add_fetch(&active,1u,__ATOMIC_ACQ_REL);
#if defined(ESP_PLATFORM) || defined(HC_TEST_SD_DISPATCH)
        hc_sd_staging(true);
#endif
    }
    void finish(){
        if(!writing) return;
        writing=false;
#if defined(ESP_PLATFORM) || defined(HC_TEST_SD_DISPATCH)
        hc_sd_staging(false);
#endif
        __atomic_sub_fetch(&active,1u,__ATOMIC_ACQ_REL);
    }
    ~Staging(){finish();}
    Staging(const Staging&)=delete;
    Staging& operator=(const Staging&)=delete;
    // A pending writer may flush or unlink after an input failure.
    // Refuse that I/O before f_close or cleanup, even on a mutex timeout
    // that never reached the backend. A read-only visit can still recover.
    static bool busy(){return __atomic_load_n(&active,__ATOMIC_ACQUIRE)!=0;}
    static void unsafe_allocation(){hc_sd_abort();}
    static void failed_io(){
        if(__atomic_load_n(&active,__ATOMIC_ACQUIRE)) hc_sd_abort();
    }
#else
    void finish(){}
    static bool busy(){return false;}
    static void unsafe_allocation(){}
    static void failed_io(){}
#endif
};
}
