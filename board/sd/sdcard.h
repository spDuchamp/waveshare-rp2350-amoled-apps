// TF card helpers shared by the launcher and apps (FatFs via no-OS-FatFS).
#pragma once
#include <stdbool.h>

#include "ff.h"

// Mounts the card as "0:" if it is not mounted yet. Returns false if no usable card.
bool sdcard_mount(void);
void sdcard_unmount(void);
// Creates a directory (and parents are not created). OK if it already exists.
bool sdcard_mkdir(const char *path);
