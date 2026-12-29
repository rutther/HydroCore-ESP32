#pragma once
#include "ff.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Only a read-only, nonempty, exact-length, newly published CSV.
 * Owner keeps the file alive and must still close it on every result.
 * FR_OK checks one FAT entry, not durability, ownership or a complete chain. */
FRESULT hc_export_head(FIL *fp);
#ifdef __cplusplus
}
#endif
