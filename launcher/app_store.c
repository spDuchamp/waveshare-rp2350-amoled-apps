#include "app_store.h"
#include "board.h"

#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <strings.h>
#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "sdcard.h"
#include "syskeys.h"
#include "hardware/flash.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"

#define LAUNCH_MAGIC 0x4C4E4348u   // "LNCH"
#define FAIL_MAGIC   0x4641494Cu   // "FAIL"
#define INFO_MAGIC   0x534C4F54u   // "SLOT"
#define ORDER_FILE   APPS_DIR "/.order"   // the user's app order, one file name per line

#define UF2_MAGIC0   0x0A324655u
#define UF2_MAGIC1   0x9E5D5157u
#define UF2_MAGIC_END 0x0AB16F30u
#define UF2_FLAG_NOT_MAIN_FLASH 0x00000001u
#define UF2_FLAG_FAMILY_ID      0x00002000u
#define FAMILY_RP2040        0xe48bff56u
#define FAMILY_ABSOLUTE      0xe48bff57u
#define FAMILY_DATA          0xe48bff58u
#define FAMILY_RP2350_ARM_S  0xe48bff59u
#define FAMILY_RP2350_RISCV  0xe48bff5au
#define FAMILY_RP2350_ARM_NS 0xe48bff5bu

typedef struct {
    uint32_t magic;
    uint32_t file_size;
    uint32_t image_size;
    uint16_t fdate, ftime;
    char file[96];
    uint32_t check;   // simple checksum of the fields above
} slot_info_t;

typedef struct {
    uint32_t magic0, magic1, flags, target_addr, payload_size, block_no, num_blocks, family_id;
    uint8_t data[476];
    uint32_t magic_end;
} uf2_block_t;

static char s_err[96];

static uint8_t s_sector[FLASH_SECTOR_SIZE] __attribute__((aligned(4)));
static uint8_t s_written[SLOT_SIZE / FLASH_SECTOR_SIZE / 8];

const char *app_store_error(void) { return s_err; }

// ---------------------------------------------------------------------------
// Boot handoff

int app_boot_if_requested(void) {
    if (watchdog_hw->scratch[0] == LAUNCH_MAGIC) {
        watchdog_hw->scratch[0] = 0;
        static uint32_t workarea[4096 / 4];
        int rc = rom_chain_image((uint8_t *)workarea, sizeof(workarea), XIP_BASE + SLOT_OFFSET, SLOT_SIZE);
        // Only get here if the bootrom refused the image.
        watchdog_hw->scratch[0] = FAIL_MAGIC;
        watchdog_hw->scratch[1] = (uint32_t)rc;
    }
    if (watchdog_hw->scratch[0] == FAIL_MAGIC) {
        watchdog_hw->scratch[0] = 0;
        int rc = (int)watchdog_hw->scratch[1];
        return rc ? rc : -1;
    }
    return 0;
}

void app_launch(void) {
    watchdog_hw->scratch[0] = LAUNCH_MAGIC;
    watchdog_reboot(0, 0, 10);
    for (;;) tight_loop_contents();
}

// ---------------------------------------------------------------------------
// SD card listing

static bool mount(void) {
    if (sdcard_mount()) return true;
    sdcard_unmount();   // start from scratch next time
    snprintf(s_err, sizeof s_err, "No TF card found");
    return false;
}

static bool ends_with_ci(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    if (n < m) return false;
    for (size_t i = 0; i < m; i++)
        if (tolower((unsigned char)s[n - m + i]) != tolower((unsigned char)suffix[i])) return false;
    return true;
}

static int cmp_name(const void *a, const void *b) {
    return strcasecmp(((const app_entry_t *)a)->name, ((const app_entry_t *)b)->name);
}

int app_scan(app_entry_t *list, int max) {
    s_err[0] = 0;
    if (!mount()) return -1;
    DIR dir;
    FILINFO fi;
    FRESULT fr = f_opendir(&dir, APPS_DIR);
    if (fr != FR_OK) {
        // Card may have been swapped: remount once and retry.
        sdcard_unmount();
        if (!mount()) return -1;
        fr = f_opendir(&dir, APPS_DIR);
        if (fr == FR_NO_PATH) {
            f_mkdir(APPS_DIR);
            snprintf(s_err, sizeof s_err, "Created /apps. Copy .uf2 files there.");
            return 0;
        }
        if (fr != FR_OK) {
            snprintf(s_err, sizeof s_err, "Cannot open /apps (error %d)", fr);
            return -1;
        }
    }
    int n = 0;
    while (n < max) {
        fr = f_readdir(&dir, &fi);
        if (fr != FR_OK) {   // card pulled out or a bad contact
            f_closedir(&dir);
            sdcard_unmount();
            snprintf(s_err, sizeof s_err, "TF card read error (%d)", fr);
            return -1;
        }
        if (!fi.fname[0]) break;
        if (fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
        if (fi.fname[0] == '.') continue;   // macOS "._foo.uf2" droppings
        bool uf2 = ends_with_ci(fi.fname, ".uf2");
        bool bin = ends_with_ci(fi.fname, ".bin");
        if (!uf2 && !bin) continue;
        if (strlen(fi.fname) >= sizeof list[n].file) continue;
        app_entry_t *a = &list[n++];
        strcpy(a->file, fi.fname);
        size_t len = strlen(fi.fname) - 4;
        if (len >= sizeof a->name) len = sizeof a->name - 1;
        memcpy(a->name, fi.fname, len);
        a->name[len] = 0;
        for (char *p = a->name; *p; p++) if (*p == '_') *p = ' ';
        a->size = (uint32_t)fi.fsize;
        a->fdate = fi.fdate;
        a->ftime = fi.ftime;
        a->is_uf2 = uf2;
    }
    f_closedir(&dir);
    qsort(list, (size_t)n, sizeof list[0], cmp_name);

    // Apply the saved order: listed apps first, in that order; new ones after,
    // alphabetically.
    FIL f;
    if (f_open(&f, ORDER_FILE, FA_READ) == FR_OK) {
        char line[sizeof list[0].file + 2];
        int pos = 0;
        while (pos < n && f_gets(line, sizeof line, &f)) {
            line[strcspn(line, "\r\n")] = 0;
            for (int j = pos; j < n; j++) {
                if (strcmp(list[j].file, line) != 0) continue;
                app_entry_t tmp = list[j];
                memmove(&list[pos + 1], &list[pos], (size_t)(j - pos) * sizeof list[0]);
                list[pos++] = tmp;
                break;
            }
        }
        f_close(&f);
    }
    return n;
}

bool app_save_order(const app_entry_t *list, int n) {
    if (!mount()) return false;
    FIL f;
    if (f_open(&f, ORDER_FILE, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    for (int i = 0; i < n; i++) {
        f_puts(list[i].file, &f);
        f_puts("\n", &f);
    }
    return f_close(&f) == FR_OK;
}

// ---------------------------------------------------------------------------
// Flash slot

static uint32_t info_check(const slot_info_t *si) {
    const uint8_t *p = (const uint8_t *)si;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(slot_info_t, check); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool slot_holds(const app_entry_t *a) {
    const slot_info_t *si = (const slot_info_t *)(XIP_BASE + SLOT_INFO_OFFSET);
    return si->magic == INFO_MAGIC && si->check == info_check(si) && si->file_size == a->size &&
           si->fdate == a->fdate && si->ftime == a->ftime && strcmp(si->file, a->file) == 0;
}

static void flash_erase(uint32_t off, uint32_t len) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(off, len);
    restore_interrupts(irq);
}

static void flash_prog(uint32_t off, const uint8_t *data, uint32_t len) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(off, data, len);
    restore_interrupts(irq);
}

// BOOT pressed while copying cancels the copy (the slot info is already
// cleared, so the app is copied again next time).
static bool cancelled(void) {
    board_feed_watchdog();
    if (!key_boot_down()) return false;
    snprintf(s_err, sizeof s_err, "Cancelled");
    return true;
}

static void write_sector(uint32_t slot_off, const uint8_t *data) {
    flash_erase(SLOT_OFFSET + slot_off, FLASH_SECTOR_SIZE);
    flash_prog(SLOT_OFFSET + slot_off, data, FLASH_SECTOR_SIZE);
    uint32_t idx = slot_off / FLASH_SECTOR_SIZE;
    s_written[idx / 8] |= (uint8_t)(1u << (idx % 8));
}

static void invalidate_info(void) {
    const slot_info_t *si = (const slot_info_t *)(XIP_BASE + SLOT_INFO_OFFSET);
    if (si->magic != 0xFFFFFFFFu) flash_erase(SLOT_INFO_OFFSET, FLASH_SECTOR_SIZE);
}

static void write_info(const app_entry_t *a, uint32_t image_size) {
    memset(s_sector, 0xFF, sizeof s_sector);
    slot_info_t *si = (slot_info_t *)s_sector;
    memset(si, 0, sizeof *si);
    si->magic = INFO_MAGIC;
    si->file_size = a->size;
    si->image_size = image_size;
    si->fdate = a->fdate;
    si->ftime = a->ftime;
    strncpy(si->file, a->file, sizeof si->file - 1);
    si->check = info_check(si);
    flash_erase(SLOT_INFO_OFFSET, FLASH_SECTOR_SIZE);
    flash_prog(SLOT_INFO_OFFSET, s_sector, FLASH_SECTOR_SIZE);
}

static bool install_bin(FIL *f, const app_entry_t *a, app_progress_fn progress, uint32_t *image_size) {
    if (a->size > SLOT_SIZE) {
        snprintf(s_err, sizeof s_err, "App too big (%lu KB)", (unsigned long)(a->size / 1024));
        return false;
    }
    uint32_t off = 0;
    int last_pct = -1;
    while (off < a->size) {
        UINT got = 0;
        memset(s_sector, 0xFF, sizeof s_sector);
        if (f_read(f, s_sector, sizeof s_sector, &got) != FR_OK) {
            snprintf(s_err, sizeof s_err, "Read error at %lu", (unsigned long)off);
            return false;
        }
        if (got == 0) break;
        if (cancelled()) return false;
        write_sector(off, s_sector);
        off += FLASH_SECTOR_SIZE;
        int pct = (int)((uint64_t)off * 100 / a->size);
        if (pct != last_pct && progress) progress(pct > 100 ? 100 : pct, "Loading");
        last_pct = pct;
    }
    *image_size = off;
    return true;
}

static bool install_uf2(FIL *f, const app_entry_t *a, app_progress_fn progress, uint32_t *image_size) {
    static uf2_block_t blk;
    int32_t cur = -1;   // slot offset of the sector held in s_sector
    uint32_t max_end = 0, blocks = 0, total = a->size / 512;
    int last_pct = -1;
    memset(s_written, 0, sizeof s_written);

    for (uint32_t i = 0; i < total; i++) {
        UINT got = 0;
        if (f_read(f, &blk, sizeof blk, &got) != FR_OK || got != sizeof blk) {
            snprintf(s_err, sizeof s_err, "Read error in block %lu", (unsigned long)i);
            return false;
        }
        if (blk.magic0 != UF2_MAGIC0 || blk.magic1 != UF2_MAGIC1 || blk.magic_end != UF2_MAGIC_END) continue;
        if (blk.flags & UF2_FLAG_NOT_MAIN_FLASH) continue;
        if (blk.flags & UF2_FLAG_FAMILY_ID) {
            uint32_t fam = blk.family_id;
            if (fam == FAMILY_ABSOLUTE || fam == FAMILY_DATA) continue;   // RP2350-E10 padding etc.
            if (fam == FAMILY_RP2040) {
                snprintf(s_err, sizeof s_err, "Built for RP2040, not RP2350");
                return false;
            }
            if (fam == FAMILY_RP2350_RISCV) {
                snprintf(s_err, sizeof s_err, "RISC-V builds are not supported");
                return false;
            }
            if (fam != FAMILY_RP2350_ARM_S && fam != FAMILY_RP2350_ARM_NS) continue;
        }
        if (blk.payload_size > 476 || blk.target_addr < XIP_BASE ||
            blk.target_addr + blk.payload_size > XIP_BASE + SLOT_SIZE) {
            snprintf(s_err, sizeof s_err, "Block outside flash: %08lx", (unsigned long)blk.target_addr);
            return false;
        }
        uint32_t off = blk.target_addr - XIP_BASE;
        uint32_t sec = off & ~(FLASH_SECTOR_SIZE - 1);
        if (((off + blk.payload_size - 1) & ~(FLASH_SECTOR_SIZE - 1)) != sec) {
            snprintf(s_err, sizeof s_err, "Unaligned UF2 block");
            return false;
        }
        if ((int32_t)sec != cur) {
            if (cancelled()) return false;
            if (cur >= 0) write_sector((uint32_t)cur, s_sector);
            uint32_t idx = sec / FLASH_SECTOR_SIZE;
            if (s_written[idx / 8] & (1u << (idx % 8)))
                memcpy(s_sector, (const void *)(XIP_BASE + SLOT_OFFSET + sec), FLASH_SECTOR_SIZE);
            else
                memset(s_sector, 0xFF, sizeof s_sector);
            cur = (int32_t)sec;
        }
        memcpy(s_sector + (off - sec), blk.data, blk.payload_size);
        if (off + blk.payload_size > max_end) max_end = off + blk.payload_size;
        blocks++;
        int pct = (int)((uint64_t)(i + 1) * 100 / total);
        if (pct != last_pct && progress) progress(pct, "Loading");
        last_pct = pct;
    }
    if (cur >= 0) write_sector((uint32_t)cur, s_sector);
    if (blocks == 0) {
        snprintf(s_err, sizeof s_err, "No RP2350 Arm code in this UF2");
        return false;
    }
    *image_size = max_end;
    return true;
}

bool app_install(const app_entry_t *a, app_progress_fn progress) {
    s_err[0] = 0;
    if (slot_holds(a)) {
        if (progress) progress(100, "Already loaded");
        return true;
    }
    if (!mount()) return false;
    char path[128];
    snprintf(path, sizeof path, "%s/%s", APPS_DIR, a->file);
    FIL f;
    FRESULT fr = f_open(&f, path, FA_READ);
    if (fr != FR_OK) {
        snprintf(s_err, sizeof s_err, "Cannot open file (error %d)", fr);
        return false;
    }
    invalidate_info();
    memset(s_written, 0, sizeof s_written);
    uint32_t image_size = 0;
    bool ok = a->is_uf2 ? install_uf2(&f, a, progress, &image_size) : install_bin(&f, a, progress, &image_size);
    f_close(&f);
    if (ok) write_info(a, image_size);
    else if (strcmp(s_err, "Cancelled") != 0) sdcard_unmount();   // re-read the card next time
    return ok;
}
