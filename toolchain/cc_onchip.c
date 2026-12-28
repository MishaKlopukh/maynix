/* ============================================================================
 * MAYNIX On-Chip Native Toolchain Driver (toolchain/cc_onchip.c)
 *   Dispatches the FULL optimizing `maynix_cc` (self-hosted `cc_native`) and
 *   `maynix_as` (native `as_native`) on a dedicated MAYN worker core over
 *   SHRAM Banks 8..15 (`0x18000..0x1FFFF`) — zero duplicate toy compilers!
 *
 *   Two seamless modes:
 *     1. 2-Stage Disk Boot (Emulator): streams `cc_native` / `as_native` from
 *        Block Disk (`g_boot_cc_lba` / `g_boot_as_lba`) into Core (N-1) via
 *        the last core's block in shared System Control, caching the binary.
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
#ifdef __MAYN64__
#define TC_OUT_BASE      (SHRAM_BASE + 0x30000)
#define TC_SRC_CAP       131072
#else
#define TC_OUT_BASE      (SHRAM_BASE + 0xA000)
#define TC_SRC_CAP       8160
#endif

static int g_tc_loaded_tool = 0; /* 0=none, 1=cc_native, 2=as_native */

static void tc_ensure_core(int tool_id, int lba, int secs) {
    if (lba <= 0 || secs <= 0) return; /* Preloaded RTL daemon cores */
    if (g_tc_loaded_tool == tool_id) return;

    int cid = hw_core_count() - 1;
    if (cid < 1) cid = 1;

    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    vmm_map_win(SCRATCH_WIN, TILE_SYSCTRL, 0);

    poke(sys_core_reg(cid, CCTRL_RST), 1);
    poke(sys_core_reg(cid, CCTRL_LOAD_ADDR), 0);

    int sec, w, dst = 0;
    for (sec = 0; sec < secs; sec++) {
        poke(BLK_LBA, lba + sec);
        poke(BLK_CMD, 1);
        for (w = 0; w < 256; w++) {
            if (dst < 0x9000) {
                poke(sys_core_reg(cid, CCTRL_LOAD_DATA), peek(BLK_BUF + w));
            }
            dst++;
        }
    }
    poke(sys_core_reg(cid, CCTRL_RST), 0);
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

static int tc_resolve_include(const char *path, int is_angle) {
    if (!is_angle) {
        int ino = mfs_resolve(g_cwd, path);
        if (ino >= 0 && g_inodes[ino].type == FT_FILE) return ino;
    }
    const char *dirs = kenv_get("INCLUDE_DIRS");
    if (!dirs || !dirs[0]) dirs = "/include:/etc";
    int di = 0;
    while (dirs[di]) {
        char cand[80];
        int cl = 0;
        while (dirs[di] && dirs[di] != ':' && cl < 48) cand[cl++] = dirs[di++];
        if (dirs[di] == ':') di++;
        if (cl > 0 && cand[cl - 1] != '/' && cl < 78) cand[cl++] = '/';
        int k = 0;
        while (path[k] && cl < 79) cand[cl++] = path[k++];
        cand[cl] = 0;
        int ino = mfs_resolve(0, cand);
        if (ino >= 0 && g_inodes[ino].type == FT_FILE) return ino;
    }
    return mfs_resolve(g_cwd, path);
}

/* Copy C source into SHRAM TC_SRC_BASE, expanding #include via cwd + INCLUDE_DIRS */
static int tc_stage_c_source(const char *src) {
    int pos = 0, i = 0;
    while (src[i] && pos < TC_SRC_CAP - 1) {
        int ls = i;
        while (src[i] == ' ' || src[i] == '\t') i++;
        if (src[i] == '#' && k_strncmp(&src[i + 1], "include", 7) == 0) {
            int j = i + 8;
            while (src[j] == ' ' || src[j] == '\t') j++;
            if (src[j] == '"' || src[j] == '<') {
                int is_angle = (src[j] == '<');
                char endc = is_angle ? '>' : '"';
                j++;
                char path[64];
                int k = 0;
                while (src[j] && src[j] != endc && src[j] != '\n' && k < 63) path[k++] = src[j++];
                path[k] = 0;
                while (src[i] && src[i] != '\n') i++;
                if (src[i] == '\n') i++;
                int ino = tc_resolve_include(path, is_angle);
                if (ino >= 0 && g_inodes[ino].type == FT_FILE) {
                    int isz = g_inodes[ino].size;
                    int off = 0;
                    char chunk[64];
                    while (off < isz && pos < TC_SRC_CAP - 1) {
                        int got = mfs_read_bytes(ino, off, chunk, 64);
                        if (got <= 0) break;
                        int m;
                        for (m = 0; m < got && pos < TC_SRC_CAP - 1; m++) {
                            poke(TC_SRC_BASE + pos++, chunk[m]);
                        }
                        off += got;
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

    while (peek(TC_IPC_BASE + 1) == -1) { int s; for (s = 0; s < 32; s++) {} }
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }

    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= 0 || nwords > MEXE_MAX_WORDS) return -1;

    int hdr[4];
    hdr[0] = MEXE_MAGIC;
    hdr[1] = bits;
    hdr[2] = 0;
    hdr[3] = nwords;
    mfs_truncate(out_ino);
    mfs_write_at(out_ino, 0, hdr, 4);
    int off = 0, buf[64];
    while (off < nwords) {
        int chunk = (nwords - off < 64) ? (nwords - off) : 64;
        int i;
        for (i = 0; i < chunk; i++) buf[i] = peek(TC_OUT_BASE + off + i);
        mfs_write_at(out_ino, 4 + off, buf, chunk);
        off += chunk;
    }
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

    while (peek(TC_IPC_BASE + 1) == -1) { int s; for (s = 0; s < 32; s++) {} }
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
    while (peek(TC_IPC_BASE + 1) == -1) { int s; for (s = 0; s < 32; s++) {} }
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }
    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= 0 || nwords > MEXE_MAX_WORDS) return -1;
    mfs_truncate(out_ino);
    int off = 0, buf[64];
    while (off < nwords) {
        int chunk = (nwords - off < 64) ? (nwords - off) : 64;
        int i;
        for (i = 0; i < chunk; i++) buf[i] = peek(TC_OUT_BASE + off + i);
        mfs_write_at(out_ino, off, buf, chunk);
        off += chunk;
    }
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
    while (peek(TC_IPC_BASE + 1) == -1) { int s; for (s = 0; s < 32; s++) {} }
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
        if (ino < 0 || !g_inodes[ino].used) return -1;
        int sz = g_inodes[ino].size;
        int off = 0, buf[64];
        while (off < sz && pos < TC_SRC_CAP) {
            int got = mfs_read_at(ino, off, buf, 64);
            if (got <= 0) break;
            int i;
            for (i = 0; i < got && pos < TC_SRC_CAP; i++) poke(TC_SRC_BASE + pos++, buf[i]);
            off += got;
        }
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
    while (peek(TC_IPC_BASE + 1) == -1) { int s; for (s = 0; s < 32; s++) {} }
    if (peek(TC_IPC_BASE + 1) != 0) { g_tc_loaded_tool = 0; return -1; }
    int nwords = peek(TC_IPC_BASE + 4);
    if (nwords <= MEXE_HDR_WORDS || nwords > MEXE_MAX_WORDS + MEXE_HDR_WORDS) return -1;
    mfs_truncate(out_ino);
    int off = 0, buf[64];
    while (off < nwords) {
        int chunk = (nwords - off < 64) ? (nwords - off) : 64;
        int i;
        for (i = 0; i < chunk; i++) buf[i] = peek(TC_OUT_BASE + off + i);
        mfs_write_at(out_ino, off, buf, chunk);
        off += chunk;
    }
    return nwords - MEXE_HDR_WORDS;
}
