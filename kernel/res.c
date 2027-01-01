#include "res.h"

int g_boot_stage;
int g_boot_mfs_lba;
int g_boot_kern_words;
int g_boot_cycles;
hwinfo_t g_hw;
hw_resource_t g_hw_resources[RES_MAX_DESCRIPTORS];
int g_hw_resource_count;


/* Per-core LRAM. The timer ISR also takes this non-recursive lock when
 * consuming AP wakeups, so it must never interrupt a local lock holder. */
static int res_saved_irq;

void res_lock(void) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    res_saved_irq = en;
    while (peek(SHRAM_LOCK) != 0) {}
}

void res_unlock(void) {
    poke(SHRAM_LOCK, 0);
    if (res_saved_irq) poke(MMIO_INT_ENABLE, res_saved_irq);
}

void klock_acquire(int addr) {
    if (g_hw.n_cores <= 1) return;
    while (1) {
        res_lock();
        if (peek(addr) == 0) {
            poke(addr, 1);
            res_unlock();
            return;
        }
        res_unlock();
        int w;
        for (w = 0; w < 16; w++) {}
    }
}

void klock_release(int addr) {
    if (g_hw.n_cores <= 1) return;
    res_lock();
    poke(addr, 0);
    res_unlock();
}

static void res_probe_hw(void) {
    g_hw.arch_bits   = hw_is_64bit() ? 64 : 32;
    g_hw.n_cores     = hw_core_count();
    g_hw.n_mailboxes = g_hw.n_uarts = g_hw.n_blks = 0;
    g_hw.n_divs = g_hw.n_fpus = g_hw.n_xalus = g_hw.n_bitops = 0;
    g_hw.has_dma = g_hw.has_fb = g_hw.has_ps2 = g_hw.has_eth = 0;
    g_hw.shram_words = 65536;
    g_hw.lram_words  = 65536;
    g_hw.fb_w        = 640;
    g_hw.fb_h        = 480;

    /* Enumerate through compact portal 3; each descriptor fits its 32-word aperture. */
    portal_map(3, TILE_SYSCTRL, 0);
    g_hw_resource_count = 0;
    if (peek(portal_addr(3, SYS_MAGIC)) != MSYS_MAGIC) { halt(); return; }
    {
        int n = peek(portal_addr(3, SYS_RESOURCE_COUNT));
        if (n > RES_MAX_DESCRIPTORS) n = RES_MAX_DESCRIPTORS;
        g_hw.n_cores = peek(portal_addr(3, SYS_CORE_COUNT));
        g_hw.n_mailboxes = g_hw.n_uarts = g_hw.n_blks = 0;
        g_hw.n_divs = g_hw.n_fpus = g_hw.n_xalus = g_hw.n_bitops = 0;
        g_hw.has_dma = g_hw.has_fb = g_hw.has_ps2 = g_hw.has_eth = 0;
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
            else if (d->class_id == MAYN_RES_DMA && d->instance >= 0 && d->instance < RES_MAX_UNITS) {
                g_hw.has_dma++;
            }
            else if (d->class_id == MAYN_RES_DIV) g_hw.n_divs++;
            else if (d->class_id == MAYN_RES_FPU) g_hw.n_fpus++;
            else if (d->class_id == MAYN_RES_DISPLAY) { g_hw.has_fb = 1; g_hw.fb_w = d->capacity & 0xFFFF; g_hw.fb_h = (d->capacity >> 16) & 0xFFFF; }
            else if (d->class_id == MAYN_RES_INPUT) g_hw.has_ps2 = 1;
            else if (d->class_id == MAYN_RES_XALU) g_hw.n_xalus++;
            else if (d->class_id == MAYN_RES_NET) g_hw.has_eth = 1;
            else if (d->class_id == MAYN_RES_BITOP) g_hw.n_bitops++;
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

int res_tile(int class_id, int instance) {
    int i = res_find_class(class_id, instance);
    return i < 0 ? -1 : g_hw_resources[i].tile;
}

/* DMA manifests, explicit user leases and kernel transfers share one pool. */
static int descriptor_owner_addr(int i) {
    return RES_POOL_BASE + 32 + i;
}

/* All helpers below run under res_lock. A bounded SHRAM table permits the
 * same shared descriptor to be held independently by callers on any core. */
static int shared_add(int desc, int owner) {
    int i, free_slot = -1;
    for (i = 0; i < RES_SHARED_COUNT; i++) {
        int a = RES_SHARED_BASE + i * 3;
        if (peek(a) == owner && peek(a + 1) == desc + 1) {
            poke(a + 2, peek(a + 2) + 1);
            return 0;
        }
        if (!peek(a) && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return -1;
    i = RES_SHARED_BASE + free_slot * 3;
    poke(i, owner); poke(i + 1, desc + 1); poke(i + 2, 1);
    return 0;
}

static int shared_drop(int desc, int owner) {
    int i;
    for (i = 0; i < RES_SHARED_COUNT; i++) {
        int a = RES_SHARED_BASE + i * 3;
        if (peek(a) == owner && peek(a + 1) == desc + 1) {
            int refs = peek(a + 2) - 1;
            poke(a + 2, refs);
            if (!refs) { poke(a, 0); poke(a + 1, 0); }
            return 0;
        }
    }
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
            cur_owner = peek(descriptor_owner_addr(i));
            if ((policy & MAYN_RES_EXCLUSIVE) && cur_owner != 0) continue;
            if (policy & MAYN_RES_EXCLUSIVE) {
                poke(descriptor_owner_addr(i), owner);
            } else if ((policy & (MAYN_RES_SHARED | MAYN_RES_SYSTEM)) && shared_add(i, owner) < 0) {
                failed = 1; break;
            }
            map_desc[nmap] = i;
            map_slot[nmap] = win + got;
            map_portal[nmap] = use_portal;
            nmap++;
            got++;
        }
        if (failed || got < req[r].minimum) { failed = 1; break; }
        if (use_portal) {
            if (win + got > next_portal) next_portal = win + got;
        } else if (win + got > next_auto) next_auto = win + got;
    }
    if (failed) {
        for (i = 0; i < nmap; i++) {
            int addr = descriptor_owner_addr(map_desc[i]);
            if (g_hw_resources[map_desc[i]].policy & MAYN_RES_EXCLUSIVE) {
                if (peek(addr) == owner) poke(addr, 0);
            } else shared_drop(map_desc[i], owner);
        }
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

void res_core_attach(void) {
    res_probe_hw();
}

void res_init(void) {
    int i;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    for (i = 0; i < RES_POOL_WORDS; i++) poke(RES_POOL_BASE + i, 0);
    for (i = 0; i < RES_SHARED_COUNT * 3; i++) poke(RES_SHARED_BASE + i, 0);
    for (i = 0x00E4; i <= 0x00EC; i++) poke(SHRAM_BASE + i, 0);

    if (peek(SHRAM_BASE + 0) == MXBI_MAGIC) {
        g_boot_mfs_lba    = peek(SHRAM_BASE + 4);
        g_boot_kern_words = peek(SHRAM_BASE + 5);
        g_boot_stage      = peek(SHRAM_BASE + 6);
        g_boot_cycles     = peek(SHRAM_BASE + 7);
    } else {
        g_boot_stage      = 0;
        g_boot_mfs_lba    = 0;
        g_boot_kern_words = 0;
        g_boot_cycles     = hw_cycles();
    }
    res_probe_hw();
    if (res_find_class(MAYN_RES_MEMORY, 0) < 0) halt();
}

static int kind_class(int kind) {
    if (kind == R_KIND_DIV) return MAYN_RES_DIV;
    if (kind == R_KIND_FPU) return MAYN_RES_FPU;
    if (kind == R_KIND_XALU) return MAYN_RES_XALU;
    if (kind == R_KIND_DMA) return MAYN_RES_DMA;
    if (kind == R_KIND_BITOP) return MAYN_RES_BITOP;
    return -1;
}

/* Caller holds res_lock. All leases, including manifests, use the same table. */
static int find_free(int class_id, int caps) {
    int i;
    for (i = 0; i < g_hw_resource_count; i++) {
        hw_resource_t *d = &g_hw_resources[i];
        if (d->class_id == class_id && (d->caps & caps) == caps &&
            ((d->policy & (MAYN_RES_SHARED | MAYN_RES_SYSTEM)) ||
             ((d->policy & MAYN_RES_EXCLUSIVE) && !peek(descriptor_owner_addr(i))))) return i;
    }
    return -1;
}

int res_acquire(int class_id, int caps, int owner) {
    int i, tile;
    if (owner <= 0) return -1;
    res_lock();
    i = find_free(class_id, caps);
    if (i < 0) { res_unlock(); return -1; }
    if (g_hw_resources[i].policy & MAYN_RES_EXCLUSIVE)
        poke(descriptor_owner_addr(i), owner);
    else if (shared_add(i, owner) < 0) { res_unlock(); return -1; }
    tile = g_hw_resources[i].tile;
    res_unlock();
    return tile;
}

int res_release(int tile, int owner) {
    int i, rc = -1;
    if (owner <= 0) return -1;
    res_lock();
    for (i = 0; i < g_hw_resource_count; i++) {
        if (g_hw_resources[i].tile == tile &&
            (g_hw_resources[i].policy & (MAYN_RES_SHARED | MAYN_RES_SYSTEM))) {
            if (shared_drop(i, owner) == 0) { rc = 0; break; }
        }
        if (g_hw_resources[i].tile == tile && peek(descriptor_owner_addr(i)) == owner) {
            poke(descriptor_owner_addr(i), 0);
            rc = 0;
            break;
        }
    }
    res_unlock();
    return rc;
}

/* SMP's legacy job status stores instance numbers in packed nibbles. */
int res_acquire_mask(int mask, int pid, int *out_div, int *out_fpu, int *out_xalu) {
    int classes[5], bits[5], found[5], i, j;
    classes[0] = MAYN_RES_DIV; classes[1] = MAYN_RES_FPU;
    classes[2] = MAYN_RES_XALU; classes[3] = MAYN_RES_DMA; classes[4] = MAYN_RES_BITOP;
    bits[0] = RES_DIV; bits[1] = RES_FPU; bits[2] = RES_XALU;
    bits[3] = RES_DMA; bits[4] = RES_BITOP;
    if (out_div) *out_div = -1;
    if (out_fpu) *out_fpu = -1;
    if (out_xalu) *out_xalu = -1;
    if (pid <= 0) return -1;
    res_lock();
    for (i = 0; i < 5; i++) {
        found[i] = -1;
        if (mask & bits[i]) {
            found[i] = find_free(classes[i], 0);
            if (found[i] < 0) { res_unlock(); return -1; }
        }
    }
    for (j = 0; j < 5; j++) if (found[j] >= 0) poke(descriptor_owner_addr(found[j]), pid);
    if (out_div && found[0] >= 0) *out_div = g_hw_resources[found[0]].instance;
    if (out_fpu && found[1] >= 0) *out_fpu = g_hw_resources[found[1]].instance;
    if (out_xalu && found[2] >= 0) *out_xalu = g_hw_resources[found[2]].instance;
    res_unlock();
    return 0;
}

void res_release_pid(int pid) {
    if (pid <= 0) return;
    res_lock();
    int i;
    for (i = 0; i < RES_POOL_WORDS; i++) {
        if (peek(RES_POOL_BASE + i) == pid) poke(RES_POOL_BASE + i, 0);
    }
    for (i = 0; i < RES_SHARED_COUNT; i++) {
        int a = RES_SHARED_BASE + i * 3;
        if (peek(a) == pid) { poke(a, 0); poke(a + 1, 0); poke(a + 2, 0); }
    }
    res_unlock();
}

int res_count_busy(int kind) {
    int i, cnt = 0, class_id = kind_class(kind);
    res_lock();
    for (i = 0; i < g_hw_resource_count; i++)
        if (g_hw_resources[i].class_id == class_id && peek(descriptor_owner_addr(i))) cnt++;
    res_unlock();
    return cnt;
}
