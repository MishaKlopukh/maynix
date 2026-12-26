#ifndef MAYNIX_FS_H
#define MAYNIX_FS_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/libc/string.h"
#include "vmm.h"
#include "res.h"

#define MFS_MAX_INODES 80
#define MFS_NAME_MAX   16
#define MFS_MAX_SLOTS  48
#define MFS_DATA_CAP   512

#define BLK_LBA        (BLK_BASE + 0)
#define BLK_CMD        (BLK_BASE + 1)
#define BLK_STATUS     (BLK_BASE + 2)
#define BLK_BUF        (BLK_BASE + 0x100)
#define MFS_DISK_MAGIC 0x4D465332 /* "MFS2" */

typedef struct {
    int  used;
    int  type;
    int  parent;
    int  size;
    int  slot;
    int  entry_fn; /* non-zero for MEXT system /bin/* executables */
    char name[MFS_NAME_MAX];
} mfs_inode_t;

extern mfs_inode_t g_inodes[MFS_MAX_INODES];
extern int g_slot_used[MFS_MAX_SLOTS];
extern int g_cwd;

int *mfs_slot_ptr(int slot);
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
