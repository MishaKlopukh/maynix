/* ============================================================================
 * MAYNIX On-Chip Native Toolchain Driver (toolchain/cc_onchip.c)
 *   Dispatches the FULL optimizing `maynix_cc` (self-hosted `cc_native`) and
 *   `maynix_as` (native `as_native`) on a dedicated MAYN worker core over
 *   SHRAM Banks 8..15 (`0x18000..0x1FFFF`) — zero duplicate toy compilers!
 *
 *   Two seamless modes:
 *     1. 2-Stage Disk Boot (Emulator): streams `cc_native` / `as_native` from
 *        Block Disk (`g_boot_cc_lba` / `g_boot_as_lba`) into Core (N-1) via
 *        Tile 0x380+(N-1), caching the loaded binary across repeated invocations.
 *     2. Preloaded Daemon Mode (4-Core Verilator RTL): Core 2 runs `cc_native`
 *        and Core 3 runs `as_native` in re-entrant IPC loops — zero disk load!
 * ============================================================================ */

#include "cc_api.h"
#include "../include/maynix/hw.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"
#include "../kernel/fs.h"
#include "../kernel/syscall.h"
#include "../drivers/smp.h"

#define TC_IPC_MAGIC_CC  0x43434950 /* "CCIP" */
#define TC_IPC_MAGIC_AS  0x41534950 /* "ASIP" */
#define TC_IPC_MAGIC_LD  0x4C444950 /* "LDIP" */
#define TC_IPC_BASE      (SHRAM_BASE + 0x8000)
#define TC_SRC_BASE      (SHRAM_BASE + 0x8010)
#define TC_OUT_BASE      (SHRAM_BASE + 0xA000)
#define TC_SRC_CAP       8160

static int g_tc_loaded_tool = 0; /* 0=none, 1=cc_native, 2=as_native */

static void tc_ensure_core(int tool_id, int lba, int secs) {
    if (lba <= 0 || secs <= 0) return; /* Preloaded RTL daemon cores */
    if (g_tc_loaded_tool == tool_id) return;

    int cid = hw_core_count() - 1;
    if (cid < 1) cid = 1;

    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    vmm_map_win(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);

    poke(SCRATCH_BASE + CCTRL_RST, 1);
    poke(SCRATCH_BASE + CCTRL_LOAD_ADDR, 0);

    int sec, w, dst = 0;
    for (sec = 0; sec < secs; sec++) {
        poke(BLK_LBA, lba + sec);
        poke(BLK_CMD, 1);
        for (w = 0; w < 256; w++) {
            if (dst < 0x8600) {
                poke(SCRATCH_BASE + CCTRL_LOAD_DATA, peek(BLK_BUF + w));
            }
            dst++;
        }
    }
    poke(SCRATCH_BASE + CCTRL_RST, 0);
    smp_mark_core_state(cid, SMP_CORE_TOOLCHAIN);
    g_tc_loaded_tool = tool_id;
}

static int tc_append_str(int pos, const char *s) {
    int i = 0;
    while (s[i] && pos < TC_SRC_CAP - 1) {
        poke(TC_SRC_BASE + pos, s[i]);
        pos++;
        i++;
    }
    return pos;
}

static int tc_append_uint(int pos, int v) {
    if (v == 0) {
        if (pos < TC_SRC_CAP - 1) poke(TC_SRC_BASE + pos++, '0');
        return pos;
    }
    char tmp[20];
    int n = 0;
    while (v > 0 && n < 19) { tmp[n++] = '0' + (v % 10); v = v / 10; }
    while (n > 0 && pos < TC_SRC_CAP - 1) poke(TC_SRC_BASE + pos++, tmp[--n]);
    return pos;
}

/* Copy C source into SHRAM TC_SRC_BASE, expanding `#include "path"` from MFS2 */
static int tc_stage_c_source(const char *src) {
    int pos = 0, i = 0;
    while (src[i] && pos < TC_SRC_CAP - 1) {
        int ls = i;
        while (src[i] == ' ' || src[i] == '\t') i++;
        if (src[i] == '#' && k_strncmp(&src[i + 1], "include", 7) == 0) {
            int j = i + 8;
            while (src[j] == ' ' || src[j] == '\t') j++;
            if (src[j] == '"' || src[j] == '<') {
                char endc = (src[j] == '"') ? '"' : '>';
                j++;
                char path[64];
                int k = 0;
                while (src[j] && src[j] != endc && src[j] != '\n' && k < 63) path[k++] = src[j++];
                path[k] = 0;
                while (src[i] && src[i] != '\n') i++;
                if (src[i] == '\n') i++;
                int ino = mfs_resolve(g_cwd, path);
                if (ino >= 0 && g_inodes[ino].type == FT_FILE && g_inodes[ino].slot >= 0) {
                    int *idata = mfs_slot_ptr(g_inodes[ino].slot);
                    int isz = g_inodes[ino].size;
                    int m;
                    for (m = 0; m < isz && pos < TC_SRC_CAP - 1; m++) {
                        poke(TC_SRC_BASE + pos++, idata[m]);
                    }
                    if (pos < TC_SRC_CAP - 1) poke(TC_SRC_BASE + pos++, '\n');
                }
                continue;
            }
        }
        i = ls;
        while (src[i] && src[i] != '\n' && pos < TC_SRC_CAP - 1) {
            poke(TC_SRC_BASE + pos++, src[i++]);
        }
        if (src[i] == '\n' && pos < TC_SRC_CAP - 1) {
            poke(TC_SRC_BASE + pos++, src[i++]);
        }
    }
    poke(TC_SRC_BASE + pos, 0);
    return pos;
}

static int tc_run_as_to_mexe(int src_len, int opt_lvl, int out_ino) {
    int org = (int)g_exec_buf;
    int bits = hw_is_64bit() ? 64 : 32;

    tc_ensure_core(2, g_boot_as_lba, g_boot_as_secs);

    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(TC_IPC_BASE + 1, -1);
    poke(TC_IPC_BASE + 2, bits);
    poke(TC_IPC_BASE + 3, src_len);
    poke(TC_IPC_BASE + 5, opt_lvl > 0 ? 1 : 0);
    poke(TC_IPC_BASE + 6, 0);   /* raw words, not MOBJ */
    poke(TC_IPC_BASE + 7, org); /* strip leading .org zeros */
    poke(TC_IPC_BASE + 0, TC_IPC_MAGIC_AS);

    while (peek(TC_IPC_BASE + 1) == -1) {}
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }

    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= 0 || nwords > MEXE_MAX_WORDS) return -1;

    int slot = g_inodes[out_ino].slot;
    if (slot < 0) return -1;
    int *dst = mfs_slot_ptr(slot);
    dst[0] = MEXE_MAGIC;
    dst[1] = bits;
    dst[2] = 0; /* entry_off = 0 (_mexe_entry / start of .org) */
    dst[3] = nwords;
    int i;
    for (i = 0; i < nwords; i++) dst[MEXE_HDR_WORDS + i] = peek(TC_OUT_BASE + i);
    g_inodes[out_ino].size = MEXE_HDR_WORDS + nwords;
    return nwords;
}

int maynix_cc_compile_obj(const char *src_text, int out_ino, int opt_lvl) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    int slen = tc_stage_c_source(src_text);
    int org  = (int)g_exec_buf;

    tc_ensure_core(1, g_boot_cc_lba, g_boot_cc_secs);

    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(TC_IPC_BASE + 1, -1);
    poke(TC_IPC_BASE + 2, opt_lvl);
    poke(TC_IPC_BASE + 3, slen);
    poke(TC_IPC_BASE + 5, 0);   /* not -c */
    poke(TC_IPC_BASE + 6, 1);   /* --mexe */
    poke(TC_IPC_BASE + 7, org); /* --org g_exec_buf */
    poke(TC_IPC_BASE + 0, TC_IPC_MAGIC_CC);

    while (peek(TC_IPC_BASE + 1) == -1) {}
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }

    int mlen = peek(TC_IPC_BASE + 4);
    if (mlen <= 0 || mlen >= TC_SRC_CAP) return -1;

    int i;
    for (i = 0; i < mlen; i++) poke(TC_SRC_BASE + i, peek(TC_OUT_BASE + i));
    poke(TC_SRC_BASE + mlen, 0);

    return tc_run_as_to_mexe(mlen, opt_lvl, out_ino);
}

int maynix_as_assemble_obj(const char *src_text, int out_ino) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    int pos = 0;
    pos = tc_append_str(pos, ".include \"soc.masm\"\n.org ");
    pos = tc_append_uint(pos, (int)g_exec_buf);
    pos = tc_append_str(pos, "\n");
    pos = tc_append_str(pos, src_text);
    poke(TC_SRC_BASE + pos, 0);
    return tc_run_as_to_mexe(pos, 1, out_ino);
}

static int tc_run_as_to_mobj(int src_len, int opt_lvl, int out_ino) {
    int bits = hw_is_64bit() ? 64 : 32;
    tc_ensure_core(2, g_boot_as_lba, g_boot_as_secs);
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(TC_IPC_BASE + 1, -1);
    poke(TC_IPC_BASE + 2, bits);
    poke(TC_IPC_BASE + 3, src_len);
    poke(TC_IPC_BASE + 5, opt_lvl > 0 ? 1 : 0);
    poke(TC_IPC_BASE + 6, 1); /* MOBJ v2 relocatable object */
    poke(TC_IPC_BASE + 7, 0);
    poke(TC_IPC_BASE + 0, TC_IPC_MAGIC_AS);
    while (peek(TC_IPC_BASE + 1) == -1) {}
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }
    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= 0 || nwords > MFS_DATA_CAP) return -1;
    int slot = g_inodes[out_ino].slot;
    if (slot < 0) return -1;
    int *dst = mfs_slot_ptr(slot);
    int i;
    for (i = 0; i < nwords; i++) dst[i] = peek(TC_OUT_BASE + i);
    g_inodes[out_ino].size = nwords;
    return nwords;
}

int maynix_cc_compile_mobj(const char *src_text, int out_ino, int opt_lvl) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    int slen = tc_stage_c_source(src_text);
    tc_ensure_core(1, g_boot_cc_lba, g_boot_cc_secs);
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(TC_IPC_BASE + 1, -1);
    poke(TC_IPC_BASE + 2, opt_lvl);
    poke(TC_IPC_BASE + 3, slen);
    poke(TC_IPC_BASE + 5, 1); /* -c compile-only */
    poke(TC_IPC_BASE + 6, 1); /* --mexe syscalls */
    poke(TC_IPC_BASE + 7, 0);
    poke(TC_IPC_BASE + 0, TC_IPC_MAGIC_CC);
    while (peek(TC_IPC_BASE + 1) == -1) {}
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }
    int mlen = peek(TC_IPC_BASE + 4);
    if (mlen <= 0 || mlen >= TC_SRC_CAP) return -1;
    int i;
    for (i = 0; i < mlen; i++) poke(TC_SRC_BASE + i, peek(TC_OUT_BASE + i));
    poke(TC_SRC_BASE + mlen, 0);
    return tc_run_as_to_mobj(mlen, opt_lvl, out_ino);
}

int maynix_as_assemble_mobj(const char *src_text, int out_ino) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    int pos = 0;
    pos = tc_append_str(pos, ".include \"soc.masm\"\n");
    pos = tc_append_str(pos, src_text);
    poke(TC_SRC_BASE + pos, 0);
    return tc_run_as_to_mobj(pos, 1, out_ino);
}

int maynix_ld_link_mexe(int *in_inos, int n_in, int out_ino) {
    if (n_in <= 0 || out_ino < 0) return -1;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    int pos = 0, f;
    for (f = 0; f < n_in; f++) {
        int ino = in_inos[f];
        if (ino < 0 || !g_inodes[ino].used || g_inodes[ino].slot < 0) return -1;
        int sz = g_inodes[ino].size;
        int *data = mfs_slot_ptr(g_inodes[ino].slot);
        int i;
        for (i = 0; i < sz && pos < TC_SRC_CAP; i++) poke(TC_SRC_BASE + pos++, data[i]);
    }
    tc_ensure_core(3, g_boot_ld_lba, g_boot_ld_secs);
    int bits = hw_is_64bit() ? 64 : 32;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(TC_IPC_BASE + 1, -1);
    poke(TC_IPC_BASE + 2, bits);
    poke(TC_IPC_BASE + 3, n_in);
    poke(TC_IPC_BASE + 5, 1); /* MEXE output */
    poke(TC_IPC_BASE + 6, (int)g_exec_buf);
    poke(TC_IPC_BASE + 0, TC_IPC_MAGIC_LD);
    while (peek(TC_IPC_BASE + 1) == -1) {}
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }
    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= MEXE_HDR_WORDS || nwords > MFS_DATA_CAP) return -1;
    int slot = g_inodes[out_ino].slot;
    if (slot < 0) return -1;
    int *dst = mfs_slot_ptr(slot);
    int i;
    for (i = 0; i < nwords; i++) dst[i] = peek(TC_OUT_BASE + i);
    g_inodes[out_ino].size = nwords;
    return nwords - MEXE_HDR_WORDS;
}
