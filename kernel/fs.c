#include "fs.h"

mfs_inode_t g_inodes[MFS_MAX_INODES];
int g_slot_used[MFS_MAX_SLOTS];
int g_cwd;

int *mfs_slot_ptr(int slot) {
    int bank = 2 + (slot >> 3);
    int off  = (slot & 7) * MFS_DATA_CAP;
    vmm_map_win(MFS_WIN, TILE_SHRAM, bank * VMM_BANK_WORDS);
    return (int *)(MFS_WIN_BASE + off);
}

static int mfs_alloc_slot(void) {
    int i;
    for (i = 0; i < MFS_MAX_SLOTS; i++) {
        if (!g_slot_used[i]) { g_slot_used[i] = 1; return i; }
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
            k_strcmp(g_inodes[i].name, name) == 0) return i;
    }
    return -1;
}

int mfs_resolve(int start_dir, const char *path) {
    if (!path || path[0] == 0) return start_dir;
    int cur = start_dir;
    int pos = 0;
    if (path[0] == '/') { cur = 0; pos = 1; }
    char comp[MFS_NAME_MAX];
    while (path[pos]) {
        while (path[pos] == '/') pos++;
        if (!path[pos]) break;
        int n = 0;
        while (path[pos] && path[pos] != '/' && n < MFS_NAME_MAX - 1) comp[n++] = path[pos++];
        comp[n] = 0;
        while (path[pos] && path[pos] != '/') pos++;
        if (g_inodes[cur].type != FT_DIR) return -1;
        cur = mfs_find_child(cur, comp);
        if (cur < 0) return -1;
    }
    return cur;
}

static int mfs_resolve_parent(int start_dir, const char *path, char *leaf_out) {
    int len = k_strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    int slash = -1, i;
    for (i = len - 1; i >= 0; i--) { if (path[i] == '/') { slash = i; break; } }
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
    int plen = slash > 63 ? 63 : slash;
    for (i = 0; i < plen; i++) pbuf[i] = path[i];
    pbuf[plen] = 0;
    return mfs_resolve(start_dir, pbuf);
}

int mfs_mkdir(int start_dir, const char *path) {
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

int mfs_create(int start_dir, const char *path, int ftype) {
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
    g_inodes[ino].entry_fn = 0;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return ino;
}

int mfs_install_bin(const char *name, int entry_fn) {
    int bdir = mfs_resolve(0, "/bin");
    if (bdir < 0) return -1;
    int ino = mfs_find_child(bdir, name);
    if (ino < 0) {
        ino = mfs_alloc_inode();
        if (ino < 0) return -1;
    }
    g_inodes[ino].used     = 1;
    g_inodes[ino].type     = FT_BIN;
    g_inodes[ino].parent   = bdir;
    g_inodes[ino].size     = 4;
    g_inodes[ino].slot     = -2;
    g_inodes[ino].entry_fn = entry_fn;
    k_strncpy(g_inodes[ino].name, name, MFS_NAME_MAX);
    return ino;
}

int mfs_rename(int start_dir, const char *oldp, const char *newp) {
    int ino = mfs_resolve(start_dir, oldp);
    if (ino <= 0) return -1;
    char leaf[MFS_NAME_MAX];
    int pdir = mfs_resolve_parent(start_dir, newp, leaf);
    if (pdir < 0 || !leaf[0]) return -1;
    int ex = mfs_find_child(pdir, leaf);
    if (ex > 0 && ex != ino) mfs_unlink(pdir, leaf);
    g_inodes[ino].parent = pdir;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return 0;
}

int mfs_write_text(int start_dir, const char *path, const char *text) {
    int ino = mfs_create(start_dir, path, FT_FILE);
    if (ino < 0) return -1;
    int *buf = mfs_slot_ptr(g_inodes[ino].slot);
    int i = 0;
    while (text[i] && i < MFS_DATA_CAP - 1) { buf[i] = text[i]; i++; }
    buf[i] = 0;
    g_inodes[ino].size = i;
    return ino;
}

int mfs_append_text(int ino, const char *text) {
    if (ino <= 0 || g_inodes[ino].slot < 0) return -1;
    int *buf = mfs_slot_ptr(g_inodes[ino].slot);
    int sz = g_inodes[ino].size;
    int i = 0;
    while (text[i] && sz < MFS_DATA_CAP - 1) buf[sz++] = text[i++];
    buf[sz] = 0;
    g_inodes[ino].size = sz;
    return sz;
}

int mfs_unlink(int start_dir, const char *path) {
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

void mfs_pwd_str(int dir_ino, char *out) {
    if (dir_ino == 0) { out[0] = '/'; out[1] = 0; return; }
    int chain[8], depth = 0, cur = dir_ino;
    while (cur > 0 && depth < 8) { chain[depth++] = cur; cur = g_inodes[cur].parent; }
    int pos = 0, d;
    for (d = depth - 1; d >= 0; d--) {
        out[pos++] = '/';
        char *nm = g_inodes[chain[d]].name;
        int j = 0;
        while (nm[j] && pos < 62) out[pos++] = nm[j++];
    }
    out[pos] = 0;
}

int mfs_sync(void) {
    int i, count = 0;
    int base = g_boot_mfs_lba;
    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    for (i = 1; i < MFS_MAX_INODES; i++) if (g_inodes[i].used && g_inodes[i].slot != -2) count++;

    poke(BLK_BUF + 0, MFS_DISK_MAGIC);
    poke(BLK_BUF + 1, count);
    poke(BLK_LBA, base);
    poke(BLK_CMD, 2);
    if (peek(BLK_STATUS) != 0) return -1;

    int sec = base + 1;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_inodes[i].used || g_inodes[i].slot == -2) continue;
        int sz = g_inodes[i].size;
        if (sz > MFS_DATA_CAP) sz = MFS_DATA_CAP;
        poke(BLK_BUF + 0, i);
        poke(BLK_BUF + 1, g_inodes[i].type);
        poke(BLK_BUF + 2, g_inodes[i].parent);
        poke(BLK_BUF + 3, sz);
        int j;
        for (j = 0; j < MFS_NAME_MAX; j++) poke(BLK_BUF + 4 + j, g_inodes[i].name[j]);
        int *data = (g_inodes[i].slot >= 0) ? mfs_slot_ptr(g_inodes[i].slot) : (int *)0;
        int n0 = (sz < 236) ? sz : 236;
        for (j = 0; j < n0; j++) poke(BLK_BUF + 20 + j, data[j]);
        poke(BLK_LBA, sec++);
        poke(BLK_CMD, 2);

        if (sz > 236) {
            int n1 = sz - 236;
            if (n1 > 256) n1 = 256;
            for (j = 0; j < n1; j++) poke(BLK_BUF + j, data[236 + j]);
            poke(BLK_LBA, sec++);
            poke(BLK_CMD, 2);
            if (sz > 492) {
                int n2 = sz - 492;
                for (j = 0; j < n2; j++) poke(BLK_BUF + j, data[492 + j]);
                poke(BLK_LBA, sec++);
                poke(BLK_CMD, 2);
            }
        }
    }
    return count;
}

int mfs_mount(void) {
    int i;
    int base = g_boot_mfs_lba;
    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, base);
    poke(BLK_CMD, 1);
    if (peek(BLK_STATUS) != 0 || peek(BLK_BUF + 0) != MFS_DISK_MAGIC) return -1;
    int count = peek(BLK_BUF + 1);
    if (count < 0 || count >= MFS_MAX_INODES) return -1;

    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].slot != -2) { g_inodes[i].used = 0; g_inodes[i].slot = -1; g_inodes[i].entry_fn = 0; }
    }
    for (i = 0; i < MFS_MAX_SLOTS; i++) g_slot_used[i] = 0;

    int sec = base + 1;
    for (i = 0; i < count; i++) {
        poke(BLK_LBA, sec++);
        poke(BLK_CMD, 1);
        int ino = peek(BLK_BUF + 0), ftype = peek(BLK_BUF + 1), parent = peek(BLK_BUF + 2), sz = peek(BLK_BUF + 3);
        if (sz < 0) sz = 0;
        if (sz > MFS_DATA_CAP) sz = MFS_DATA_CAP;
        if (ino <= 0 || ino >= MFS_MAX_INODES) continue;
        if (g_inodes[ino].used && g_inodes[ino].slot == -2) {
            int k;
            for (k = 1; k < MFS_MAX_INODES; k++) if (!g_inodes[k].used) { ino = k; break; }
        }
        g_inodes[ino].used = 1; g_inodes[ino].type = ftype; g_inodes[ino].parent = parent; g_inodes[ino].size = sz; g_inodes[ino].entry_fn = 0;
        int j;
        for (j = 0; j < MFS_NAME_MAX; j++) g_inodes[ino].name[j] = peek(BLK_BUF + 4 + j);
        g_inodes[ino].name[MFS_NAME_MAX - 1] = 0;
        if (ftype == FT_FILE || ftype == FT_BIN) {
            int slot = mfs_alloc_slot();
            g_inodes[ino].slot = slot;
            if (slot >= 0) {
                int *data = mfs_slot_ptr(slot);
                int n0 = (sz < 236) ? sz : 236;
                for (j = 0; j < n0; j++) data[j] = peek(BLK_BUF + 20 + j);
                if (sz > 236) {
                    poke(BLK_LBA, sec++); poke(BLK_CMD, 1);
                    int n1 = sz - 236; if (n1 > 256) n1 = 256;
                    for (j = 0; j < n1; j++) data[236 + j] = peek(BLK_BUF + j);
                    if (sz > 492) {
                        poke(BLK_LBA, sec++); poke(BLK_CMD, 1);
                        int n2 = sz - 492;
                        for (j = 0; j < n2; j++) data[492 + j] = peek(BLK_BUF + j);
                    }
                }
                if (ftype == FT_FILE && sz < MFS_DATA_CAP) data[sz] = 0;
            }
        } else {
            g_inodes[ino].slot = -1;
        }
    }
    g_cwd = 0;
    return count;
}

void mfs_init_root(void) {
    int i;
    for (i = 0; i < MFS_MAX_INODES; i++) { g_inodes[i].used = 0; g_inodes[i].slot = -1; }
    for (i = 0; i < MFS_MAX_SLOTS; i++) g_slot_used[i] = 0;

    g_inodes[0].used = 1; g_inodes[0].type = FT_DIR; g_inodes[0].parent = 0;
    g_inodes[0].size = 0; g_inodes[0].slot = -1;
    g_inodes[0].name[0] = '/'; g_inodes[0].name[1] = 0;
    g_cwd = 0;

    mfs_mkdir(0, "/bin");
    mfs_mkdir(0, "/etc");
    mfs_mkdir(0, "/src");
    mfs_mkdir(0, "/tmp");
    mfs_mkdir(0, "/dev");
    mfs_create(0, "/dev/null", FT_DEV);
    mfs_create(0, "/dev/console", FT_DEV);

    mfs_write_text(0, "/etc/hostname", "maynix\n");
    mfs_write_text(0, "/etc/motd", "Welcome to MAYNIX 1.0 (Unix-like SMP OS for MAYN)\n");
    mfs_write_text(0, "/etc/defs.h", "#define BASE 10\n");
    int wmc = mfs_write_text(0, "/etc/wm.conf", "width=640\nheight=480\ntaskbar=22\n");
    mfs_append_text(wmc, "bg=0x101828\nbar=0x1b2a44\naccent=0x3874cb\n");

    mfs_write_text(0, "/src/hello.c", "int main(){puts(\"Hello from MAYNIX!\\n\");return 0;}\n");
    int f_ino = mfs_write_text(0, "/src/fib.c", "int fib(int n){if(n<2)return n;return fib(n-1)+fib(n-2);}\n");
    mfs_append_text(f_ino, "int main(){int r=fib(10);putint(r);putc(10);return r;}\n");

    int o_ino = mfs_write_text(0, "/src/opt.c", "#define N 8\nint g_arr[8];\nint main(){int i;int s=0;\n");
    mfs_append_text(o_ino, "for(i=0;i<N;i++){g_arr[i]=(i*4)+(2+3*2);}\n");
    mfs_append_text(o_ino, "for(i=0;i<N;i++){s+=g_arr[i];}\n");
    mfs_append_text(o_ino, "putint(s);putc(10);return s;}\n");

    int b_ino = mfs_write_text(0, "/src/bank.c", "int main(){int b=bank_alloc();int p=bank_map(0,b);int i;int s=0;\n");
    mfs_append_text(b_ino, "for(i=0;i<16;i++){poke(p+i,i*i);}\n");
    mfs_append_text(b_ino, "for(i=0;i<16;i++){s+=peek(p+i);}\n");
    mfs_append_text(b_ino, "bank_free(b);putint(s);putc(10);return s;}\n");

    mfs_write_text(0, "/src/add.s", ".const A 19\nmain:\n    A ~> RA\n    ADD #RA, 23, RA\n    RET\n");

    int fc = mfs_write_text(0, "/src/full_c.c",
        "#include \"/etc/defs.h\"\ntypedef struct{int x;int y;}pt;\nenum{K=5};\nint g[]={1,2,3};\n");
    mfs_append_text(fc, "int main(){pt p;pt *q=&p;p.x=BASE;q->y=K+sizeof(pt);\n");
    mfs_append_text(fc, "int r=0;int i=0;do{r+=g[i++];}while(i<3);\n");
    mfs_append_text(fc, "switch(r){case 6:r+=q->x+q->y;break;default:r=0;}\n");
    mfs_append_text(fc, "r=(r>20&&1)?r:0;putint(r);putc(10);return r;}\n");
}
