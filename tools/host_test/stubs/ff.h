/* Minimal FatFs API for host tests: the types and prototypes aci.c uses. The functions are defined by the
 * test (sd_test.c), which implements a small in-memory SD card. */
#pragma once
#include <stdint.h>
typedef unsigned int UINT; typedef int FRESULT; typedef uint32_t FSIZE_t; typedef char TCHAR; typedef uint8_t BYTE;
enum { FR_OK = 0, FR_DISK_ERR, FR_NOT_READY, FR_NO_FILE, FR_NO_PATH, FR_EXIST };
enum { FA_READ = 1, FA_WRITE = 2, FA_OPEN_EXISTING = 0, FA_CREATE_NEW = 4, FA_CREATE_ALWAYS = 8, FA_OPEN_ALWAYS = 16 };
#define AM_RDO 0x01
#define AM_HID 0x02
#define AM_SYS 0x04
#define AM_DIR 0x10
typedef struct { int dummy; } FATFS;
typedef struct { int idx; unsigned pos; } FIL;
typedef struct { char prefix[160]; int next; } DIR;
typedef struct { char fname[64]; uint32_t fsize; uint8_t fattrib; } FILINFO;
FRESULT f_mount(FATFS *fs, const TCHAR *path, BYTE opt);
FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode);
FRESULT f_close(FIL *fp);
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br);
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw);
FRESULT f_mkdir(const TCHAR *path);
FRESULT f_unlink(const TCHAR *path);
FRESULT f_opendir(DIR *dp, const TCHAR *path);
FRESULT f_readdir(DIR *dp, FILINFO *fno);
FRESULT f_closedir(DIR *dp);
