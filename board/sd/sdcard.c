#include "sdcard.h"

static FATFS s_fs;
static bool s_mounted;

bool sdcard_mount(void) {
    if (s_mounted) return true;
    s_mounted = f_mount(&s_fs, "0:", 1) == FR_OK;
    return s_mounted;
}

void sdcard_unmount(void) {
    if (s_mounted) f_unmount("0:");
    s_mounted = false;
}

bool sdcard_mkdir(const char *path) {
    FRESULT fr = f_mkdir(path);
    return fr == FR_OK || fr == FR_EXIST;
}
