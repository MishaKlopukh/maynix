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
 *   A sector contains 256 words. The superblock, bitmap and inode table
 *   occupy the first 35 sectors. Inodes have five direct pointers, one
 *   single indirect pointer and one double indirect pointer.
 *   Compact machines use 80 cache slots, larger ones use 207. Diskless
 *   machines use the same space as a directly mapped RAM disk.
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

int  mfs_read_slot(int ino, int off, int slot_pos, int len);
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
