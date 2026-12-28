#include "res.h"

int g_boot_stage;
int g_boot_tiles;
int g_boot_mfs_lba;
int g_boot_kern_words;
int g_boot_cycles;
int g_boot_cc_lba;
int g_boot_cc_secs;
int g_boot_as_lba;
int g_boot_as_secs;
int g_boot_ld_lba;
int g_boot_ld_secs;
int g_tile_owner[RES_NUM_TILES];
hwinfo_t g_hw;
hw_resource_t g_hw_resources[RES_MAX_DESCRIPTORS];
int g_hw_resource_count;

void res_lock(void) {
    while (peek(SHRAM_LOCK) != 0) {}
}

void res_unlock(void) {
    poke(SHRAM_LOCK, 0);
}

static void res_probe_hw(void) {
    g_hw.arch_bits   = hw_is_64bit() ? 64 : 32;
    g_hw.n_cores     = hw_core_count();
    g_hw.n_mailboxes = 2;
    g_hw.n_uarts     = 1;
    g_hw.n_blks      = (g_boot_tiles & 2) ? 1 : 0;
    g_hw.n_divs      = (g_boot_tiles & 8) ? 1 : 0;
    g_hw.n_fpus      = (g_boot_tiles & 16) ? 1 : 0;
    g_hw.n_xalus     = 0;
    g_hw.has_dma     = (g_boot_tiles & 4) ? 1 : 0;
    g_hw.has_fb      = (g_boot_tiles & 32) ? 1 : 0;
    g_hw.has_ps2     = (g_boot_tiles & 64) ? 1 : 0;
    g_hw.shram_words = 65536;
    g_hw.lram_words  = 65536;
    g_hw.fb_w        = 640;
    g_hw.fb_h        = 480;

    /* Enumerate through compact portal 3; each descriptor fits its 32-word aperture. */
    portal_map(3, TILE_SYSCTRL, 0);
    g_hw_resource_count = 0;
    if (peek(portal_addr(3, SYS_MAGIC)) == MSYS_MAGIC) {
        int n = peek(portal_addr(3, SYS_RESOURCE_COUNT));
        if (n > RES_MAX_DESCRIPTORS) n = RES_MAX_DESCRIPTORS;
        g_hw.n_cores = peek(portal_addr(3, SYS_CORE_COUNT));
        g_hw.n_mailboxes = g_hw.n_uarts = g_hw.n_blks = 0;
        g_hw.n_divs = g_hw.n_fpus = g_hw.n_xalus = 0;
        g_hw.has_dma = g_hw.has_fb = g_hw.has_ps2 = 0;
        int i;
        for (i = 0; i < n; i++) {
            portal_map(3, TILE_SYSCTRL, SYS_RESOURCE_BASE + i * SYS_RESOURCE_STRIDE);
            int b = portal_addr(3, 0);
            hw_resource_t *d = &g_hw_resources[g_hw_resource_count++];
            d->class_id = peek(b + 0); d->instance = peek(b + 1);
            d->tile = peek(b + 2); d->caps = peek(b + 3);
            d->capacity = peek(b + 4); d->policy = peek(b + 5);
            if (d->class_id == MAYN_RES_CORE && d->instance == 0) g_hw.lram_words = d->capacity;
            else if (d->class_id == MAYN_RES_MEMORY) g_hw.shram_words = d->capacity;
            else if (d->class_id == MAYN_RES_MBOX) g_hw.n_mailboxes++;
            else if (d->class_id == MAYN_RES_UART) g_hw.n_uarts++;
            else if (d->class_id == MAYN_RES_STORAGE) g_hw.n_blks++;
            else if (d->class_id == MAYN_RES_DMA) g_hw.has_dma = 1;
            else if (d->class_id == MAYN_RES_DIV) g_hw.n_divs++;
            else if (d->class_id == MAYN_RES_FPU) g_hw.n_fpus++;
            else if (d->class_id == MAYN_RES_DISPLAY) { g_hw.has_fb = 1; g_hw.fb_w = d->capacity & 0xFFFF; g_hw.fb_h = (d->capacity >> 16) & 0xFFFF; }
            else if (d->class_id == MAYN_RES_INPUT) g_hw.has_ps2 = 1;
            else if (d->class_id == MAYN_RES_XALU) g_hw.n_xalus++;
        }
        portal_map(3, TILE_SYSCTRL, 0);
    }
}

int res_find_class(int class_id, int instance) {
    int i;
    for (i = 0; i < g_hw_resource_count; i++)
        if (g_hw_resources[i].class_id == class_id && g_hw_resources[i].instance == instance) return i;
    return -1;
}

/* Bind a manifest atomically.  Descriptor ownership lives in SHRAM so all
 * cores see the same exclusive-resource leases.  Muxer mappings themselves
 * remain per-core and are restored by the executable loader. */
int res_bind_manifest(int owner, mexe_resource_req_t *req, int nreq,
                      int first_window, int last_window) {
    int map_desc[8], map_slot[8], map_portal[8], nmap = 0;
    int r, i, next_auto = first_window, next_portal = 0, failed = 0;
    if (owner <= 0 || nreq < 0 || nreq > MEXE_RES_MAX_REQS) return -1;
    res_lock();
    for (r = 0; r < nreq; r++) {
        int got = 0;
        int want = req[r].preferred;
        int use_portal = (req[r].flags & MEXE_RES_F_PORTAL) != 0;
        int win = req[r].first_window;
        if (want < req[r].minimum) want = req[r].minimum;
        if (want > req[r].maximum) want = req[r].maximum;
        if (win == MEXE_RES_AUTO_WIN) win = use_portal ? next_portal : next_auto;
        if (use_portal) {
            if (win < 0 || win >= PORTAL_COUNT) { failed = 1; break; }
        } else if (win < first_window || win > last_window) { failed = 1; break; }
        for (i = 0; i < g_hw_resource_count && got < want; i++) {
            hw_resource_t *d = &g_hw_resources[i];
            int policy, cur_owner;
            if (d->class_id != req[r].class_id) continue;
            if ((d->caps & req[r].capabilities) != req[r].capabilities) continue;
            if ((use_portal && win + got >= PORTAL_COUNT) ||
                (!use_portal && win + got > last_window) || nmap >= 8) break;
            policy = d->policy;
            cur_owner = peek(RES_POOL_BASE + 32 + i);
            if ((policy & MAYN_RES_EXCLUSIVE) && cur_owner != 0) continue;
            if (policy & MAYN_RES_EXCLUSIVE) {
                poke(RES_POOL_BASE + 32 + i, owner);
            }
            map_desc[nmap] = i;
            map_slot[nmap] = win + got;
            map_portal[nmap] = use_portal;
            nmap++;
            got++;
        }
        if (got < req[r].minimum) { failed = 1; break; }
        if (use_portal) {
            if (win + got > next_portal) next_portal = win + got;
        } else if (win + got > next_auto) next_auto = win + got;
    }
    if (failed) {
        for (i = 0; i < g_hw_resource_count; i++)
            if (peek(RES_POOL_BASE + 32 + i) == owner)
                poke(RES_POOL_BASE + 32 + i, 0);
        res_unlock();
        return -1;
    }
    res_unlock();
    for (i = 0; i < nmap; i++) {
        if (map_portal[i]) portal_map(map_slot[i], g_hw_resources[map_desc[i]].tile, 0);
        else vmm_map_win(map_slot[i], g_hw_resources[map_desc[i]].tile, 0);
    }
    return 0;
}

void res_init(void) {
    int i;
    for (i = 0; i < RES_NUM_TILES; i++) g_tile_owner[i] = -1;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    for (i = 0; i < 32 + RES_MAX_DESCRIPTORS; i++) poke(RES_POOL_BASE + i, 0);

    if (peek(SHRAM_BASE + 0) == MXBI_MAGIC) {
        g_boot_tiles      = peek(SHRAM_BASE + 3);
        g_boot_mfs_lba    = peek(SHRAM_BASE + 4);
        g_boot_kern_words = peek(SHRAM_BASE + 5);
        g_boot_stage      = peek(SHRAM_BASE + 6);
        g_boot_cycles     = peek(SHRAM_BASE + 7);
        g_boot_cc_lba     = peek(SHRAM_BASE + 8);
        g_boot_cc_secs    = peek(SHRAM_BASE + 9);
        g_boot_as_lba     = peek(SHRAM_BASE + 10);
        g_boot_as_secs    = peek(SHRAM_BASE + 11);
        g_boot_ld_lba     = peek(SHRAM_BASE + 12);
        g_boot_ld_secs    = peek(SHRAM_BASE + 13);
    } else {
        g_boot_stage      = 0;
        g_boot_tiles      = 255;
        g_boot_mfs_lba    = 0;
        g_boot_kern_words = 0;
        g_boot_cycles     = hw_cycles();
        g_boot_cc_lba     = 0;
        g_boot_cc_secs    = 0;
        g_boot_as_lba     = 0;
        g_boot_as_secs    = 0;
        g_boot_ld_lba     = 0;
        g_boot_ld_secs    = 0;
    }
    res_probe_hw();
}

int res_tile_claim(int tile_idx, int cid) {
    if (tile_idx < 0 || tile_idx >= RES_NUM_TILES) return -1;
    res_lock();
    if (g_tile_owner[tile_idx] != -1 && g_tile_owner[tile_idx] != cid) {
        res_unlock();
        return -1;
    }
    g_tile_owner[tile_idx] = cid;
    res_unlock();
    return 0;
}

void res_tile_release(int tile_idx) {
    if (tile_idx < 0 || tile_idx >= RES_NUM_TILES) return;
    res_lock();
    g_tile_owner[tile_idx] = -1;
    res_unlock();
}

static int res_kind_limit(int kind) {
    int n = 0;
    if (kind == R_KIND_DIV)       n = g_hw.n_divs;
    else if (kind == R_KIND_FPU)  n = g_hw.n_fpus;
    else if (kind == R_KIND_XALU) n = g_hw.n_xalus;
    else if (kind == R_KIND_DMA)  n = g_hw.has_dma ? 1 : 0;
    if (n > RES_MAX_UNITS) n = RES_MAX_UNITS;
    return n;
}

static int res_kind_base(int kind) {
    if (kind == R_KIND_DIV)  return RES_POOL_BASE + 0;
    if (kind == R_KIND_FPU)  return RES_POOL_BASE + 8;
    if (kind == R_KIND_XALU) return RES_POOL_BASE + 16;
    return RES_POOL_BASE + 24;
}

int res_acquire_unit(int kind, int pid) {
    int lim = res_kind_limit(kind);
    if (lim <= 0 || pid <= 0) return -1;
    int base = res_kind_base(kind);
    res_lock();
    int i;
    for (i = 0; i < lim; i++) {
        if (peek(base + i) == 0) {
            poke(base + i, pid);
            res_unlock();
            return i;
        }
    }
    res_unlock();
    return -1;
}

void res_release_unit(int kind, int unit_idx, int pid) {
    int lim = res_kind_limit(kind);
    if (unit_idx < 0 || unit_idx >= lim) return;
    int base = res_kind_base(kind);
    res_lock();
    if (pid <= 0 || peek(base + unit_idx) == pid) poke(base + unit_idx, 0);
    res_unlock();
}

/* Atomic all-or-nothing multi-resource acquisition (prevents deadlock!) */
int res_acquire_mask(int mask, int pid, int *out_div, int *out_fpu, int *out_xalu) {
    if (out_div)  *out_div  = -1;
    if (out_fpu)  *out_fpu  = -1;
    if (out_xalu) *out_xalu = -1;
    if (mask == 0) return 0;

    res_lock();
    int d = -1, f = -1, x = -1, dm = 0, i;
    if (mask & RES_DIV) {
        int lim = res_kind_limit(R_KIND_DIV);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + i) == 0) { d = i; break; }
        if (d < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_FPU) {
        int lim = res_kind_limit(R_KIND_FPU);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + 8 + i) == 0) { f = i; break; }
        if (f < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_XALU) {
        int lim = res_kind_limit(R_KIND_XALU);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + 16 + i) == 0) { x = i; break; }
        if (x < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_DMA) {
        if (!g_hw.has_dma || peek(RES_POOL_BASE + 24) != 0) { res_unlock(); return -1; }
        dm = 1;
    }
    if (d >= 0) poke(RES_POOL_BASE + d, pid);
    if (f >= 0) poke(RES_POOL_BASE + 8 + f, pid);
    if (x >= 0) poke(RES_POOL_BASE + 16 + x, pid);
    if (dm)     poke(RES_POOL_BASE + 24, pid);
    res_unlock();

    if (out_div)  *out_div  = d;
    if (out_fpu)  *out_fpu  = f;
    if (out_xalu) *out_xalu = x;
    return 0;
}

void res_release_pid(int pid) {
    if (pid <= 0) return;
    res_lock();
    int i;
    for (i = 0; i < 32 + RES_MAX_DESCRIPTORS; i++) {
        if (peek(RES_POOL_BASE + i) == pid) poke(RES_POOL_BASE + i, 0);
    }
    res_unlock();
}

int res_count_busy(int kind) {
    int lim = res_kind_limit(kind);
    int base = res_kind_base(kind);
    int i, cnt = 0;
    for (i = 0; i < lim; i++) if (peek(base + i) != 0) cnt++;
    return cnt;
}
