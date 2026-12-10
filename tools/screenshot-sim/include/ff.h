#pragma once
#include <stdint.h>
#include <stdio.h>
typedef unsigned int UINT;
typedef uint8_t BYTE; typedef uint16_t WORD; typedef uint32_t DWORD;
typedef char TCHAR;
typedef uint64_t FSIZE_t;
typedef enum { FR_OK = 0, FR_DISK_ERR, FR_INT_ERR, FR_NOT_READY, FR_NO_FILE, FR_NO_PATH, FR_INVALID_NAME,
  FR_DENIED, FR_EXIST, FR_INVALID_OBJECT, FR_WRITE_PROTECTED, FR_INVALID_DRIVE, FR_NOT_ENABLED,
  FR_NO_FILESYSTEM } FRESULT;
typedef struct { int dummy; } FATFS;
typedef struct { FILE *fp; FSIZE_t size; } FIL;
typedef struct { void *d; char path[512]; } FF_DIR;
#define DIR FF_DIR
typedef struct { FSIZE_t fsize; WORD fdate, ftime; BYTE fattrib; char fname[256]; } FILINFO;
#define FA_READ 0x01
#define FA_WRITE 0x02
#define FA_OPEN_EXISTING 0x00
#define FA_CREATE_NEW 0x04
#define FA_CREATE_ALWAYS 0x08
#define FA_OPEN_ALWAYS 0x10
#define FA_OPEN_APPEND 0x30
#define AM_RDO 0x01
#define AM_HID 0x02
#define AM_SYS 0x04
#define AM_DIR 0x10
#define AM_ARC 0x20
FRESULT f_mount(FATFS *fs, const TCHAR *path, BYTE opt);
FRESULT f_unmount(const TCHAR *path);
FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode);
FRESULT f_close(FIL *fp);
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br);
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw);
FRESULT f_lseek(FIL *fp, FSIZE_t ofs);
FRESULT f_sync(FIL *fp);
FRESULT f_opendir(DIR *dp, const TCHAR *path);
FRESULT f_closedir(DIR *dp);
FRESULT f_readdir(DIR *dp, FILINFO *fno);
FRESULT f_mkdir(const TCHAR *path);
FRESULT f_unlink(const TCHAR *path);
FRESULT f_stat(const TCHAR *path, FILINFO *fno);
FRESULT f_rename(const TCHAR *a, const TCHAR *b);
int f_puts(const TCHAR *s, FIL *fp);
int f_printf(FIL *fp, const TCHAR *fmt, ...);
TCHAR *f_gets(TCHAR *buf, int len, FIL *fp);
FSIZE_t f_tell(FIL *fp);
FSIZE_t f_size(FIL *fp);
int f_eof(FIL *fp);
