/* Force-include only in the pinned ff.c, C11. No external SDK writes. */
#ifndef HC_HEAD_FF_H
#define HC_HEAD_FF_H
#include <stddef.h>
#include "hc_head.h"
#if defined(ESP_PLATFORM) || defined(HC_TEST_HEAD_FAULT)
#include "sd_gate.h"
#endif
#if FF_DEFINED != 80286 || !FF_FS_REENTRANT || FF_FS_EXFAT || !FF_FS_LOCK
#error Audit FatFs version, locking and allocation rules before enabling hc_export_head
#endif
static FRESULT validate(FFOBJID *, FATFS **);
static void unlock_volume(FATFS *, FRESULT);
static DWORD get_fat(FFOBJID *, DWORD);
FRESULT hc_export_head(FIL *fp)
{
    if (!fp) return FR_INVALID_OBJECT;
    FATFS *fs = NULL;
    FRESULT result = validate(&fp->obj, &fs);
    if (result != FR_OK) return result; /* validate owns all error exits */
    if (fp->err) {
        result = (FRESULT)fp->err;
    } else if (!(fp->flag & FA_READ) || (fp->flag & FA_WRITE) || !fp->obj.objsize) {
        result = FR_INVALID_PARAMETER;
    } else if (fs->fs_type != FS_FAT16 && fs->fs_type != FS_FAT32) {
        result = FR_INVALID_PARAMETER;
    } else if (fs->wflag) {
        /* move_window must never flush a dirty metadata sector on our behalf. */
        result = FR_LOCKED;
    } else {
        const DWORD head = fp->obj.sclust;
        const DWORD reserved = fs->fs_type == FS_FAT16 ? 0xfff0u : 0x0ffffff0u;
#if FF_MIN_SS == FF_MAX_SS
        const DWORD ss = FF_MAX_SS;
#else
        const DWORD ss = fs->ssize;
#endif
        if (head < 2 || head >= fs->n_fatent || head >= reserved ||
            !fs->csize || ss < FF_MIN_SS || ss > FF_MAX_SS || (ss & (ss - 1u))) {
            result = FR_INT_ERR;
        } else {
            const DWORD next = get_fat(&fp->obj, head);
            if (next == 0xffffffffu) {
                result = FR_DISK_ERR;
            } else if (fp->obj.objsize <= ss * fs->csize) {
                if (next < reserved + 8u) result = FR_INT_ERR;
            } else if (next < 2 || next == head || next >= fs->n_fatent || next >= reserved) {
                result = FR_INT_ERR;
            }
        }
    }
    /* A free or invalid head may be reallocated by the next log append.
       Latch before handing the volume back to any other writer. */
#if defined(ESP_PLATFORM) || defined(HC_TEST_HEAD_FAULT)
    if (result == FR_INT_ERR) hc_sd_abort();
#endif
    /* We own this lock even if fp->err holds an old timeout code. */
    unlock_volume(fs, FR_OK);
    return result;
}
#endif
