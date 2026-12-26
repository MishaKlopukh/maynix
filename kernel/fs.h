#ifndef MAYNIX_FS_H
#define MAYNIX_FS_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/libc/string.h"
#include "vmm.h"
#include "res.h"

/* ============================================================================
 * MFS3 — Block-Allocated Disk Filesystem with SHRAM Write-Back Block Cache
 *
 *   Disk Layout (starting at g_boot_mfs_lba, default LBA 256, 1280 blocks):
 *     +0      : Superblock ("MFS3", total_blks, bmp_lba, ino_lba, data_lba, max_ino)
 *     +1      : Block Allocation Bitmap (1 bit/block, up to 4096 blocks)
 *     +2..+7  : Inode Table (96 inodes * 16 words = 1536 words = 6 blocks)
 *     +10..   : Data Blocks (256 words/block; 6 direct + 1 indirect = 67,072w/file!)
 *
 *   SHRAM Cache: Banks 2..7 (MFS_WIN_BASE = 0x50000, 96 cached 256-word blocks).
 *   On diskless RTL, automatically operates as a 96-block (24Kw) RAM disk!
 * ============================================================================ */

#define MFS_MAX_INODES   96
#define MFS_NAME_MAX     16
#define MFS_BLK_WORDS    256
#define MFS_DIRECT_BLKS  6
#define MFS_MAX_FILE_BLK (MFS_DIRECT_BLKS + MFS_BLK_WORDS) /* 262 blocks = 67,072w! */
#define MFS_CACHE_SLOTS  96 /* 96 * 256w = 24,576w = SHRAM Banks 2..7 */
#define MFS_DATA_CAP     1024

#define BLK_LBA          (BLK_BASE + 0)
#define BLK_CMD          (BLK_BASE + 1)
#define BLK_STATUS       (BLK_BASE + 2)
#define BLK_BUF          (BLK_BASE + 0x100)
#define MFS3_MAGIC       0x4D465333 /* "MFS3" */

typedef struct {
    int  used;
    int  type;
    int  parent;
    int  size;
    int  direct[MFS_DIRECT_BLKS];
    int  indirect;
    int  entry_fn; /* non-zero for resident MEXT system binaries */
    char name[MFS_NAME_MAX];
} mfs_inode_t;

extern mfs_inode_t g_inodes[MFS_MAX_INODES];
extern int g_cwd;
extern int g_mfs_total_blks;
extern int g_mfs_used_blks;
extern int g_mfs_disk_mode;

int  mfs_read_at(int ino, int off, int *out, int len);
int  mfs_write_at(int ino, int off, const int *in, int len);
int  mfs_read_bytes(int ino, int off, char *out, int len);
int  mfs_write_bytes(int ino, int off, const char *in, int len);
int  mfs_truncate(int ino);

int  mfs_resolve(int start_dir, const char *path);
int  mfs_mkdir(int start_dir, const char *path);
int  mfs_create(int start_dir, const char *path, int ftype);
int  mfs_write_text(int start_dir, const char *path, const char *text);
int  mfs_append_text(int ino, const char *text);
int  mfs_unlink(int start_dir, const char *path);
int  mfs_install_bin(const char *name, int entry_fn);
int  mfs_rename(int start_dir, const char *oldp, const char *newp);
void mfs_pwd_str(int dir_ino, char *out);
int  mfs_sync(void);
int  mfs_mount(void);
void mfs_init_root(void);

#endif
