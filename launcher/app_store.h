#pragma once
#include <stdbool.h>
#include <stdint.h>

// Flash map (16 MB part):
//   0x000000 - 0x1FEFFF  launcher firmware (this program)
//   0x1FF000 - 0x1FFFFF  slot info: which SD file is currently in the app slot
//   0x200000 - 0xFFFFFF  app slot (14 MB). The bootrom maps it to 0x10000000
//                        when it chain-boots the app, so apps are built normally.
#define SLOT_INFO_OFFSET 0x1FF000u
#define SLOT_OFFSET      0x200000u
#define SLOT_SIZE        (0x1000000u - SLOT_OFFSET)

#define APPS_DIR   "0:/apps"
#define MAX_APPS   64

typedef struct {
    char name[64];     // display name (file name without extension)
    char file[96];     // file name inside APPS_DIR
    uint32_t size;
    uint16_t fdate, ftime;
    bool is_uf2;
} app_entry_t;

typedef void (*app_progress_fn)(int percent, const char *msg);

// Call first thing in main(). If the previous run asked to launch the app in
// the slot, this hands control to it and does not return. Returns a non-zero
// bootrom error code if a launch was attempted last boot and failed.
int app_boot_if_requested(void);

// Mounts the card if needed and lists APPS_DIR. Returns the count, or -1 if
// there is no usable card (see app_store_error()).
int app_scan(app_entry_t *list, int max);
// Saves the list order to /apps/.order so app_scan() returns it next time.
bool app_save_order(const app_entry_t *list, int n);
const char *app_store_error(void);

// Copies the app into the flash slot unless the slot already holds this exact
// file, validating UF2 family/addresses on the way. Returns true on success.
bool app_install(const app_entry_t *app, app_progress_fn progress);

// Reboots into the app slot. Does not return.
void app_launch(void);
