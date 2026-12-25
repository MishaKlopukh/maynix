#ifndef MAYNIX_FS_H
#define MAYNIX_FS_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/libc/string.h"

/* ============================================================================
 * MFS — MAYNIX Hierarchical Unix Filesystem + Block Disk Persistence (Tile 0x400)
 * ============================================================================ */

#define MFS_MAX_INODES 32
#define MFS_NAME_MAX   16
#define MFS_MAX_SLOTS  20
#define MFS_DATA_CAP   240

#define BLK_LBA        (BLK_BASE + 0)
#define BLK_CMD        (BLK_BASE + 1)
#define BLK_STATUS     (BLK_BASE + 2)
#define BLK_BUF        (BLK_BASE + 0x100)
#define MFS_DISK_MAGIC 0x4D465331 /* "MFS1" */

typedef struct {
    int  used;
    int  type;       /* FT_FILE, FT_DIR, FT_DEV, FT_BIN */
    int  parent;     /* parent inode index (0 = root) */
    int  size;       /* bytes for FT_FILE, words for FT_BIN, 0 for FT_DIR */
    int  slot;       /* data slot index 0..MFS_MAX_SLOTS-1, or -1 */
    char name[MFS_NAME_MAX];
} mfs_inode_t;

mfs_inode_t g_inodes[MFS_MAX_INODES];
int g_slot_used[MFS_MAX_SLOTS];
int g_slot_data[4800]; /* MFS_MAX_SLOTS * MFS_DATA_CAP (20 * 240) */
int g_cwd;

static int *mfs_slot_ptr(int slot) {
    return &g_slot_data[slot * MFS_DATA_CAP];
}

static int mfs_alloc_slot(void) {
    int i;
    for (i = 0; i < MFS_MAX_SLOTS; i++) {
        if (!g_slot_used[i]) {
            g_slot_used[i] = 1;
            return i;
        }
    }
    return -1;
}

static void mfs_free_slot(int slot) {
    if (slot >= 0 && slot < MFS_MAX_SLOTS) g_slot_used[slot] = 0;
}

static int mfs_alloc_inode(void) {
    int i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_inodes[i].used) return i;
    }
    return -1;
}

static int mfs_find_child(int dir_ino, const char *name) {
    int i;
    if (k_strcmp(name, ".") == 0) return dir_ino;
    if (k_strcmp(name, "..") == 0) return g_inodes[dir_ino].parent;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == dir_ino &&
            k_strcmp(g_inodes[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* Resolve an absolute or relative path into an inode index (-1 if not found) */
static int mfs_resolve(int start_dir, const char *path) {
    if (!path || path[0] == 0) return start_dir;
    int cur = start_dir;
    int pos = 0;
    if (path[0] == '/') {
        cur = 0;
        pos = 1;
    }
    char comp[MFS_NAME_MAX];
    while (path[pos]) {
        while (path[pos] == '/') pos++;
        if (!path[pos]) break;
        int n = 0;
        while (path[pos] && path[pos] != '/' && n < MFS_NAME_MAX - 1) {
            comp[n++] = path[pos++];
        }
        comp[n] = 0;
        while (path[pos] && path[pos] != '/') pos++;
        if (g_inodes[cur].type != FT_DIR) return -1;
        cur = mfs_find_child(cur, comp);
        if (cur < 0) return -1;
    }
    return cur;
}

/* Split path into parent directory inode and leaf name */
static int mfs_resolve_parent(int start_dir, const char *path, char *leaf_out) {
    int len = k_strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    int slash = -1;
    int i;
    for (i = len - 1; i >= 0; i--) {
        if (path[i] == '/') { slash = i; break; }
    }
    if (slash < 0) {
        int j;
        for (j = 0; j < len && j < MFS_NAME_MAX - 1; j++) leaf_out[j] = path[j];
        leaf_out[j] = 0;
        return start_dir;
    }
    int n = 0;
    for (i = slash + 1; i < len && n < MFS_NAME_MAX - 1; i++) leaf_out[n++] = path[i];
    leaf_out[n] = 0;
    if (slash == 0) return 0;
    char pbuf[64];
    int plen = slash;
    if (plen > 63) plen = 63;
    for (i = 0; i < plen; i++) pbuf[i] = path[i];
    pbuf[plen] = 0;
    return mfs_resolve(start_dir, pbuf);
}

static int mfs_mkdir(int start_dir, const char *path) {
    char leaf[MFS_NAME_MAX];
    int p = mfs_resolve_parent(start_dir, path, leaf);
    if (p < 0 || g_inodes[p].type != FT_DIR || leaf[0] == 0) return -1;
    if (mfs_find_child(p, leaf) >= 0) return -1;
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    g_inodes[ino].used = 1;
    g_inodes[ino].type = FT_DIR;
    g_inodes[ino].parent = p;
    g_inodes[ino].size = 0;
    g_inodes[ino].slot = -1;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return ino;
}

static int mfs_create(int start_dir, const char *path, int ftype) {
    char leaf[MFS_NAME_MAX];
    int p = mfs_resolve_parent(start_dir, path, leaf);
    if (p < 0 || g_inodes[p].type != FT_DIR || leaf[0] == 0) return -1;
    int existing = mfs_find_child(p, leaf);
    if (existing >= 0) {
        if (g_inodes[existing].type == FT_DIR) return -1;
        g_inodes[existing].type = ftype;
        if (ftype != FT_DEV && g_inodes[existing].slot < 0) {
            g_inodes[existing].slot = mfs_alloc_slot();
            if (g_inodes[existing].slot < 0) return -1;
        }
        g_inodes[existing].size = 0;
        return existing;
    }
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    int slot = -1;
    if (ftype != FT_DEV) {
        slot = mfs_alloc_slot();
        if (slot < 0) return -1;
    }
    g_inodes[ino].used = 1;
    g_inodes[ino].type = ftype;
    g_inodes[ino].parent = p;
    g_inodes[ino].size = 0;
    g_inodes[ino].slot = slot;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return ino;
}

static int mfs_write_text(int start_dir, const char *path, const char *text) {
    int ino = mfs_create(start_dir, path, FT_FILE);
    if (ino < 0) return -1;
    int *buf = mfs_slot_ptr(g_inodes[ino].slot);
    int i = 0;
    while (text[i] && i < MFS_DATA_CAP - 1) {
        buf[i] = text[i];
        i++;
    }
    buf[i] = 0;
    g_inodes[ino].size = i;
    return ino;
}

static int mfs_unlink(int start_dir, const char *path) {
    int ino = mfs_resolve(start_dir, path);
    if (ino <= 0) return -1;
    if (g_inodes[ino].type == FT_DIR) {
        int i;
        for (i = 1; i < MFS_MAX_INODES; i++) {
            if (g_inodes[i].used && g_inodes[i].parent == ino) return -1;
        }
    }
    if (g_inodes[ino].slot >= 0) mfs_free_slot(g_inodes[ino].slot);
    g_inodes[ino].used = 0;
    g_inodes[ino].slot = -1;
    g_inodes[ino].name[0] = 0;
    return 0;
}

static void mfs_pwd_str(int dir_ino, char *out) {
    if (dir_ino == 0) {
        out[0] = '/'; out[1] = 0;
        return;
    }
    int chain[8];
    int depth = 0;
    int cur = dir_ino;
    while (cur > 0 && depth < 8) {
        chain[depth++] = cur;
        cur = g_inodes[cur].parent;
    }
    int pos = 0;
    int d;
    for (d = depth - 1; d >= 0; d--) {
        out[pos++] = '/';
        char *nm = g_inodes[chain[d]].name;
        int j = 0;
        while (nm[j] && pos < 62) out[pos++] = nm[j++];
    }
    out[pos] = 0;
}

/* Persist entire MFS directory tree + files + MEXE binaries to Block Disk (Tile 0x400) */
static int mfs_sync(void) {
    int i, count = 0;
    mux_map(BLK_WIN, TILE_BLK, 0);
    for (i = 1; i < MFS_MAX_INODES; i++) if (g_inodes[i].used) count++;

    /* Sector 0: Superblock */
    poke(BLK_BUF + 0, MFS_DISK_MAGIC);
    poke(BLK_BUF + 1, count);
    poke(BLK_LBA, 0);
    poke(BLK_CMD, 2);
    if (peek(BLK_STATUS) != 0) return -1;

    /* Sectors 1..count: one sector per active inode (inode metadata + up to 232 words data) */
    int sec = 1;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_inodes[i].used) continue;
        poke(BLK_BUF + 0, i);
        poke(BLK_BUF + 1, g_inodes[i].type);
        poke(BLK_BUF + 2, g_inodes[i].parent);
        poke(BLK_BUF + 3, g_inodes[i].size);
        int j;
        for (j = 0; j < MFS_NAME_MAX; j++) poke(BLK_BUF + 4 + j, g_inodes[i].name[j]);
        if (g_inodes[i].slot >= 0) {
            int *data = mfs_slot_ptr(g_inodes[i].slot);
            int lim = g_inodes[i].size;
            if (lim > 235) lim = 235;
            for (j = 0; j < lim; j++) poke(BLK_BUF + 20 + j, data[j]);
            poke(BLK_BUF + 20 + lim, 0);
        }
        poke(BLK_LBA, sec++);
        poke(BLK_CMD, 2);
    }
    return count;
}

static int mfs_mount(void) {
    int i;
    mux_map(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, 0);
    poke(BLK_CMD, 1);
    if (peek(BLK_STATUS) != 0 || peek(BLK_BUF + 0) != MFS_DISK_MAGIC) return -1;
    int count = peek(BLK_BUF + 1);
    if (count < 0 || count >= MFS_MAX_INODES) return -1;

    for (i = 1; i < MFS_MAX_INODES; i++) {
        g_inodes[i].used = 0;
        g_inodes[i].slot = -1;
    }
    for (i = 0; i < MFS_MAX_SLOTS; i++) g_slot_used[i] = 0;

    for (i = 0; i < count; i++) {
        poke(BLK_LBA, i + 1);
        poke(BLK_CMD, 1);
        int ino = peek(BLK_BUF + 0);
        if (ino <= 0 || ino >= MFS_MAX_INODES) continue;
        int ftype = peek(BLK_BUF + 1);
        int parent = peek(BLK_BUF + 2);
        int sz = peek(BLK_BUF + 3);
        if (sz < 0) sz = 0;
        if (sz > 235) sz = 235;
        g_inodes[ino].used = 1;
        g_inodes[ino].type = ftype;
        g_inodes[ino].parent = parent;
        g_inodes[ino].size = sz;
        int j;
        for (j = 0; j < MFS_NAME_MAX; j++) g_inodes[ino].name[j] = peek(BLK_BUF + 4 + j);
        g_inodes[ino].name[MFS_NAME_MAX - 1] = 0;
        if (ftype == FT_FILE || ftype == FT_BIN) {
            int slot = mfs_alloc_slot();
            g_inodes[ino].slot = slot;
            if (slot >= 0) {
                int *data = mfs_slot_ptr(slot);
                for (j = 0; j < sz; j++) data[j] = peek(BLK_BUF + 20 + j);
                if (ftype == FT_FILE) data[sz] = 0;
            }
        } else {
            g_inodes[ino].slot = -1;
        }
    }
    g_cwd = 0;
    return count;
}

static void mfs_init_root(void) {
    int i;
    for (i = 0; i < MFS_MAX_INODES; i++) {
        g_inodes[i].used = 0;
        g_inodes[i].slot = -1;
    }
    for (i = 0; i < MFS_MAX_SLOTS; i++) g_slot_used[i] = 0;

    /* Inode 0: root "/" */
    g_inodes[0].used = 1;
    g_inodes[0].type = FT_DIR;
    g_inodes[0].parent = 0;
    g_inodes[0].size = 0;
    g_inodes[0].slot = -1;
    g_inodes[0].name[0] = '/';
    g_inodes[0].name[1] = 0;
    g_cwd = 0;

    /* Standard Unix hierarchy */
    mfs_mkdir(0, "/bin");
    mfs_mkdir(0, "/etc");
    mfs_mkdir(0, "/src");
    mfs_mkdir(0, "/tmp");
    mfs_mkdir(0, "/dev");
    mfs_create(0, "/dev/null", FT_DEV);
    mfs_create(0, "/dev/console", FT_DEV);

    /* System config & self-hosting sample sources */
    mfs_write_text(0, "/etc/hostname", "maynix\n");
    mfs_write_text(0, "/etc/motd", "Welcome to MAYNIX 0.1 (Unix-like OS for MAYN)\n");
    mfs_write_text(0, "/src/hello.c",
        "int main() { puts(\"Hello from MAYNIX!\\n\"); return 0; }\n");
    mfs_write_text(0, "/src/sum.c",
        "int main() { int s = 0; int i = 1; while (i <= 10) { s = s + i; i = i + 1; } putint(s); putc(10); return s; }\n");
    mfs_write_text(0, "/src/fib.c",
        "int main(){int a=0;int b=1;int i=0;while(i<10){int t=a+b;a=b;b=t;i=i+1;}putint(a);putc(10);return a;}\n");
    mfs_write_text(0, "/src/add.s",
        "main:\n  MOV RA 19\n  ADD RA 23\n  RET\n");
}

#endif
