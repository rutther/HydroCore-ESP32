/* Isolated IDF 5.5.5 study. This is a stream write slot, never a DMA
 * descriptor or a pool node. Old slot ownership stays with the driver. */
#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "esp_heap_caps.h"
#include <stdint.h>
#if !CONFIG_IDF_TARGET_ESP32P4 || !SOC_SDMMC_PSRAM_DMA_CAPABLE || !CONFIG_SPIRAM || \
    CONFIG_CACHE_L2_CACHE_LINE_SIZE != 128 || !CONFIG_ESP_HOSTED_SDIO_OPTIMIZATION_RX_STREAMING_MODE || \
    !CONFIG_ESP_HOSTED_USE_MEMPOOL || CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS
#error Recheck CPU, SDIO, cache and heap assumptions.
#endif

#define HC_SPARE 8192u
#include "esp_memory_utils.h"
#if CONFIG_CACHE_L1_CACHE_LINE_SIZE != 64 || !SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE || \
    !defined(SOC_MEMSPI_ENCRYPTION_ALIGNMENT) || SOC_MEMSPI_ENCRYPTION_ALIGNMENT > 64
#error Recheck internal DMA alignment.
#endif
// retry.inc is included in the streaming branch after MEM_ALLOC.
