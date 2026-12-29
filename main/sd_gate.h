#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Bound to the original SD registration for this boot. No reset API. */
bool hc_sd_bound(uint8_t p);
uint32_t hc_sd_fault(uint8_t p);
void hc_sd_stop(uint8_t p);
bool hc_sd_select(uint8_t p);
uint32_t hc_sd_failure(void);
void hc_sd_abort(void);
void hc_sd_staging(bool writing);
#ifdef __cplusplus
}
#endif
