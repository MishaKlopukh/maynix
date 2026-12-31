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

#define MFS_MAX_INODES   512
#define MFS_BMP_SECS     2   /* 512 words * 32 bits = 16,384 blocks (4M words!) */
#define MFS_INO_LBA      3   /* inode table starts at rel LBA +3 */
#define MFS_INO_SECS     32  /* 512 inodes * 16 words / 256 = 32 sectors (+3..+34) */
#define MFS_DATA_START   35  /* first data block relative LBA */
#define MFS_DISK_BLKS    16384
#define MFS_BMP_WORDS    512
#define MFS_BMP_BASE     (SHRAM_BASE + 0x0800) /* SHRAM Bank 0: 512w bitmap (0 LRAM!) */
#define MFS_NAME_MAX     16
#define MFS_BLK_WORDS    256
#define MFS_DIRECT_BLKS  5
#define MFS_MAX_FILE_BLK (MFS_DIRECT_BLKS + MFS_BLK_WORDS + MFS_BLK_WORDS * MFS_BLK_WORDS) /* 65,797 blks! */
#define MFS_CACHE_SLOTS  207 /* 0x3000..0xFEFF; 0xFFFF is the SRAM lock */
#define MFS_INO_BASE     (SHRAM_BASE + 0x1000) /* SHRAM 0x1000..0x2FFF: 8192w */
#define MFS_DATA_CAP     1024

#define MFS_META_VALID   (1 << 28)
#define MFS_META_BYTES   (1 << 29)  /* File uses byte-based access instead of word-based */
#define MFS_PACK_META(mode, uid, gid) (MFS_META_VALID | (((gid) & 255) << 20) | (((uid) & 255) << 12) | ((mode) & 0xFFF))

#define BLK_LBA          (BLK_BASE + 0)
#define BLK_CMD          (BLK_BASE + 1)
#define BLK_STATUS       (BLK_BASE + 2)
#define BLK_BUF          (BLK_BASE + 0x100)
#define MFS3_MAGIC       0x4D465333 /* "MFS3" */

/* Exactly 16 words per inode (512 * 16 = 8192w = SHRAM 0x1000..0x2FFF) */
typedef struct {
    int used;
    int type;
    int parent;
    int size;
    int direct[MFS_DIRECT_BLKS];
    int indirect;
    int indirect2;
    int meta;
    int name_w[4];
} mfs_inode_t;

extern mfs_inode_t *g_inodes;
extern int g_cwd;
extern int g_mfs_total_blks;
extern int g_mfs_used_blks;
extern int g_mfs_disk_mode;
extern int g_mfs_ino_lba;
extern int g_mfs_data_start;
extern int g_mfs_max_inodes;
extern int g_mfs_dirty;
extern int g_mfs_unclean;

void mfs_ino_get_name(int ino, char *out);
void mfs_ino_set_name(int ino, const char *name);
int  mfs_default_mode(int ftype);
int  mfs_ino_mode(int ino);
int  mfs_ino_uid(int ino);
int  mfs_ino_gid(int ino);

int  mfs_read_at(int ino, int off, int *out, int len);
int  mfs_write_at(int ino, int off, const int *in, int len);
int  mfs_read_bytes(int ino, int off, char *out, int len);
int  mfs_write_bytes(int ino, int off, const char *in, int len);
int  mfs_truncate(int ino);
int  mfs_truncate_len(int ino, int new_size);

int  mfs_resolve(int start_dir, const char *path);
int  mfs_resolve_nofollow(int start_dir, const char *path);
int  mfs_symlink(int start_dir, const char *target, const char *linkpath);
int  mfs_readlink(int start_dir, const char *path, char *out, int cap);
int  mfs_chmod(int start_dir, const char *path, int mode);
int  mfs_chown(int start_dir, const char *path, int uid, int gid);
int  mfs_check_perm(int ino, int uid, int gid, int want);
int  mfs_mkdir(int start_dir, const char *path);
int  mfs_create(int start_dir, const char *path, int ftype);
int  mfs_write_text(int start_dir, const char *path, const char *text);
int  mfs_append_text(int ino, const char *text);
int  mfs_unlink(int start_dir, const char *path);
int  mfs_rename(int start_dir, const char *oldp, const char *newp);
void mfs_pwd_str(int dir_ino, char *out);
#define MFS_CACHE_META_SH (SHRAM_BASE + 0x1DC00) /* 640w: blk[207], dirty[207], age[207], scalars */

int  mfs_sync(void);
int  mfs_mount(void);
int  mfs_fsck(int repair, fsck_info_t *out);
void mfs_init_root(void);
void mfs_ap_attach(void);
int  mfs_used_blks_get(void);
int  mfs_is_dirty(void);
int  mfs_is_bytes_file(int ino);
void mfs_set_bytes_file(int ino, int is_bytes);

#endif
