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
 *   Disk Layout (starting at g_boot_mfs_lba, default LBA 256, 3072 blocks = 768Kw):
 *     +0       : Superblock ("MFS3", total_blks, bmp_lba=1, ino_lba=2, data_lba=18, max_ino=256)
 *     +1       : Block Allocation Bitmap (1 bit/block, 192 words = 3072 blocks)
 *     +2..+17  : Inode Table (256 inodes * 16 words = 4096 words = 16 blocks)
 *     +18..    : Data Blocks (256w/blk; 5 direct + 2 indirect = 517 blks = 132,352w/file!)
 *
 *   SHRAM Layout:
 *     Bank 1 (0x11000..0x11FFF): Live 256-inode table (4096w — zero kernel LRAM!)
 *     Banks 2..7 (MFS_WIN_BASE = 0x50000): 96-slot Write-Back LRU Block Cache (24Kw)
 *   On diskless RTL, automatically operates as a 96-block (24Kw) RAM disk!
 * ============================================================================ */

#define MFS_MAX_INODES   256
#define MFS_BMP_SECS     2   /* 512 words * 32 bits = 16,384 blocks (4M words!) */
#define MFS_INO_LBA      3   /* inode table starts at rel LBA +3 */
#define MFS_INO_SECS     16  /* 256 inodes * 16 words / 256 = 16 sectors (+3..+18) */
#define MFS_DATA_START   19  /* first data block relative LBA */
#define MFS_DISK_BLKS    16384
#define MFS_BMP_WORDS    512
#define MFS_BMP_BASE     (SHRAM_BASE + 0x0800) /* SHRAM Bank 0: 512w bitmap (0 LRAM!) */
#define MFS_NAME_MAX     16
#define MFS_BLK_WORDS    256
#define MFS_DIRECT_BLKS  5
#define MFS_MAX_FILE_BLK (MFS_DIRECT_BLKS + MFS_BLK_WORDS + MFS_BLK_WORDS * MFS_BLK_WORDS) /* 65,797 blks! */
#define MFS_CACHE_SLOTS  256 /* 256 * 256w = 65,536w (0x2000..0x12000 in SHRAM) */
#define MFS_INO_BASE     (SHRAM_BASE + 0x1000) /* SHRAM Bank 1: 4096w */
#define MFS_DATA_CAP     1024

#define BLK_LBA          (BLK_BASE + 0)
#define BLK_CMD          (BLK_BASE + 1)
#define BLK_STATUS       (BLK_BASE + 2)
#define BLK_BUF          (BLK_BASE + 0x100)
#define MFS3_MAGIC       0x4D465333 /* "MFS3" */

/* Exactly 16 words per inode (256 * 16 = 4096w = SHRAM Bank 1) */
typedef struct {
    int used;
    int type;
    int parent;
    int size;
    int direct[MFS_DIRECT_BLKS];
    int indirect;
    int indirect2;
    int entry_fn; /* non-zero for resident MEXT system binaries */
    int name_w[4];
} mfs_inode_t;

extern mfs_inode_t *g_inodes;
extern int g_cwd;
extern int g_mfs_total_blks;
extern int g_mfs_used_blks;
extern int g_mfs_disk_mode;

void mfs_ino_get_name(int ino, char *out);
void mfs_ino_set_name(int ino, const char *name);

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
