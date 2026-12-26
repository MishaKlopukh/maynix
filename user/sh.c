#include "sh.h"
#include "wm.h"
#include "coreutils.h"
#include "wm.h"
#include "../include/libc/string.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/proc.h"
#include "../kernel/syscall.h"
#include "../drivers/smp.h"
#include "../toolchain/dis.h"

/* ============================================================================
 * MAYNIX Unix Shell (`sh`)
 *   Supports pipelines (`|`), redirection (`>`, `>>`, `<`), quotes, `$?`,
 *   `/bin` PATH lookup, optimizing `cc [-O0|-O2]` / `as` / `dis`, and `wm`.
 * ============================================================================ */

int g_last_rc;
int g_sh_halt;
int g_sh_in_term;

#define SH_MAX_ARGS 12
char g_argv_buf[384]; /* 12 * 32 */

static char *sh_arg(int i) {
    return &g_argv_buf[i * 32];
}

static int sh_tokenize(const char *s, int len) {
    int argc = 0;
    int pos = 0;
    while (pos < len && argc < SH_MAX_ARGS) {
        while (pos < len && k_isspace(s[pos])) pos++;
        if (pos >= len) break;
        char *dst = sh_arg(argc);
        int n = 0;
        if (s[pos] == '"') {
            pos++;
            while (pos < len && s[pos] != '"') {
                if (n < 31) dst[n++] = s[pos];
                pos++;
            }
            if (pos < len && s[pos] == '"') pos++;
        } else {
            while (pos < len && !k_isspace(s[pos])) {
                if (n < 31) dst[n++] = s[pos];
                pos++;
            }
        }
        dst[n] = 0;
        argc++;
    }
    return argc;
}

static void sh_int_to_str(int v, char *out) {
    int p = 0;
    if (v == 0) { out[0] = '0'; out[1] = 0; return; }
    if (v < 0) { out[p++] = '-'; v = -v; }
    char tmp[16]; int n = 0;
    while (v > 0 && n < 15) { tmp[n++] = '0' + (v % 10); v = v / 10; }
    while (n > 0) out[p++] = tmp[--n];
    out[p] = 0;
}

static int sh_exec_single(int argc) {
    if (argc == 0) return 0;
    char *cmd = sh_arg(0);

    /* True POSIX shell builtins */
    if (k_strcmp(cmd, "halt") == 0 || k_strcmp(cmd, "poweroff") == 0 || k_strcmp(cmd, "exit") == 0) {
        g_sh_halt = 1;
        return 0;
    }
    if (k_strcmp(cmd, "help") == 0) {
        k_puts("MAYNIX 1.0 sh (builtins: cd pwd sync mount uptime help exit/halt)\n");
        k_puts("  /bin tools: ls cat wc grep head tail cp mv rm mkdir touch stat hexdump diff sort uniq echo vi\n");
        k_puts("  /bin toolchain: cc [-c] [-O0|-O2], as [-c], ld, dis\n");
        k_puts("  /bin system: uname dmesg free df lsmem lstiles ps preempt cores smpbench hwbench wm gui\n");
        return 0;
    }
    if (k_strcmp(cmd, "uptime") == 0) { k_puts("cycles="); k_putint(hw_cycles()); k_putc('\n'); return 0; }
    if (k_strcmp(cmd, "pwd") == 0) {
        char p[64];
        mfs_pwd_str(g_cwd, p);
        k_puts(p); k_putc('\n');
        return 0;
    }
    if (k_strcmp(cmd, "cd") == 0) {
        const char *p = (argc >= 2) ? sh_arg(1) : "/";
        int ino = mfs_resolve(g_cwd, p);
        if (ino < 0 || g_inodes[ino].type != FT_DIR) { k_puts("cd: not a directory\n"); return 1; }
        g_cwd = ino;
        return 0;
    }
    if (k_strcmp(cmd, "sync") == 0) {
        int n = mfs_sync();
        if (n < 0) { k_puts("sync: disk error\n"); return 1; }
        k_puts("sync: saved "); k_putint(n); k_puts(" inodes\n");
        return 0;
    }
    if (k_strcmp(cmd, "mount") == 0) {
        int n = mfs_mount();
        if (n < 0) { k_puts("mount: no valid MFS2 disk\n"); return 1; }
        k_puts("mount: loaded "); k_putint(n); k_puts(" inodes\n");
        return 0;
    }

    if (k_strcmp(cmd, "wait") == 0) {
        smp_wait_all();
        return 0;
    }

    /* Check for trailing '&' -> spawn MEXE binary on an SMP AP core in parallel! */
    int bg = 0;
    if (argc >= 2 && k_strcmp(sh_arg(argc - 1), "&") == 0) {
        bg = 1;
        argc--;
    }

    /* Expand $? in arguments before exec */
    char *argv_ptrs[SH_MAX_ARGS];
    char rc_str[16];
    sh_int_to_str(g_last_rc, rc_str);
    int i;
    for (i = 0; i < argc; i++) {
        if (k_strcmp(sh_arg(i), "$?") == 0) argv_ptrs[i] = rc_str;
        else argv_ptrs[i] = sh_arg(i);
    }

    /* Resolve direct path or /bin/<cmd> executable on MFS2 */
    int ino = mfs_resolve(g_cwd, cmd);
    if (ino < 0 || g_inodes[ino].type != FT_BIN) {
        char binpath[48];
        k_strcpy(binpath, "/bin/");
        int blen = 5, k = 0;
        while (cmd[k] && blen < 47) binpath[blen++] = cmd[k++];
        binpath[blen] = 0;
        ino = mfs_resolve(0, binpath);
    }
    if (ino > 0 && g_inodes[ino].type == FT_BIN) {
        if (bg) {
            if (k_strcmp(cmd, "wm") == 0 || k_strcmp(cmd, "gui") == 0) {
                /* Run WM event-driven on Core 0 alongside UART console (no wasted AP core!) */
                return wm_start_bg();
            }
            int slot = -1;
            if (g_inodes[ino].entry_fn == 0) {
                slot = smp_spawn_mexe(ino, g_inodes[ino].size, cmd);
            } else {
                slot = smp_spawn_fn_ex(g_inodes[ino].entry_fn, 0, 0, 1, 0, cmd);
            }
            if (slot >= 0) {
                k_puts("[smp bg pid="); k_putint(peek(SMP_RQ_BASE + slot * 16 + 1)); k_puts("]\n");
                return 0;
            }
        }
        int rc = 0;
        if (mexe_exec_argv(ino, argc, argv_ptrs, &rc) == 0) return rc;
        return 1;
    }

    k_puts("sh: command not found: "); k_puts(cmd); k_putc('\n');
    return 127;
}

static int sh_run_stage(const char *seg, int seg_len, int pipe_in, int pipe_out) {
    int raw_argc = sh_tokenize(seg, seg_len);
    int argc = 0;
    int redir_out_mode = 0;
    char redir_out_path[32];
    int redir_in = 0;
    char redir_in_path[32];
    redir_out_path[0] = 0;
    redir_in_path[0] = 0;

    int i = 0;
    while (i < raw_argc) {
        char *tok = sh_arg(i);
        if (k_strcmp(tok, ">") == 0 && i + 1 < raw_argc) {
            redir_out_mode = 1;
            k_strncpy(redir_out_path, sh_arg(i + 1), 32);
            i += 2;
        } else if (k_strcmp(tok, ">>") == 0 && i + 1 < raw_argc) {
            redir_out_mode = 2;
            k_strncpy(redir_out_path, sh_arg(i + 1), 32);
            i += 2;
        } else if (k_strcmp(tok, "<") == 0 && i + 1 < raw_argc) {
            redir_in = 1;
            k_strncpy(redir_in_path, sh_arg(i + 1), 32);
            i += 2;
        } else {
            if (argc != i) k_strncpy(sh_arg(argc), tok, 32);
            argc++;
            i++;
        }
    }

    if (redir_in) {
        int ino = mfs_resolve(g_cwd, redir_in_path);
        if (ino < 0) { io_reset(); k_puts("sh: cannot open input\n"); return 1; }
        g_in_mode = IO_FILE;
        g_in_ino = ino;
        g_in_pos = 0;
    } else if (pipe_in) {
        g_in_mode = IO_PIPE;
        g_in_pos = 0;
    } else {
        g_in_mode = IO_CONSOLE;
    }

    if (pipe_out) {
        g_out_mode = IO_PIPE;
        g_pipe_b_len = 0;
        g_pipe_b[0] = 0;
    } else if (redir_out_mode) {
        if (k_strcmp(redir_out_path, "/dev/null") == 0) {
            g_out_mode = IO_NULL;
        } else {
            int ino = mfs_resolve(g_cwd, redir_out_path);
            if (ino < 0 || redir_out_mode == 1) {
                ino = mfs_create(g_cwd, redir_out_path, FT_FILE);
            }
            if (ino < 0) { io_reset(); k_puts("sh: cannot open output\n"); return 1; }
            g_out_mode = IO_FILE;
            g_out_ino = ino;
        }
    } else {
        g_out_mode = g_sh_in_term ? IO_TERM : IO_CONSOLE;
    }

    int rc = sh_exec_single(argc);
    io_reset();
    if (g_sh_in_term) g_out_mode = IO_TERM;
    return rc;
}

void sh_exec_line(const char *line);

void sh_exec_line_in_term(const char *line) {
    int prev = g_sh_in_term;
    g_sh_in_term = 1;
    g_out_mode = IO_TERM;
    sh_exec_line(line);
    g_sh_in_term = prev;
    if (!g_sh_in_term) io_reset();
}

void sh_exec_line(const char *line) {
    int len = k_strlen(line);
    int starts[6];
    int ends[6];
    int nstages = 0;
    int in_q = 0;
    int seg_start = 0;
    int i;
    for (i = 0; i <= len; i++) {
        char c = (i < len) ? line[i] : '|';
        if (c == '"') in_q = !in_q;
        if (c == '|' && !in_q) {
            if (nstages < 6) {
                starts[nstages] = seg_start;
                ends[nstages] = i;
                nstages++;
            }
            seg_start = i + 1;
        }
    }

    int s;
    for (s = 0; s < nstages; s++) {
        int has_in = (s > 0);
        int has_out = (s + 1 < nstages);
        g_last_rc = sh_run_stage(line + starts[s], ends[s] - starts[s], has_in, has_out);
        if (has_out) {
            int j;
            for (j = 0; j < g_pipe_b_len; j++) g_pipe_a[j] = g_pipe_b[j];
            g_pipe_a[g_pipe_b_len] = 0;
            g_pipe_a_len = g_pipe_b_len;
        }
    }
}

void sh_main(void) {
    char line[160];
    g_last_rc = 0;
    g_sh_halt = 0;
    while (!g_sh_halt) {
        char cwd_s[64];
        mfs_pwd_str(g_cwd, cwd_s);
        k_puts("maynix:"); k_puts(cwd_s); k_puts("# ");
        k_readline_console(line, 160);
        if (line[0] == 0) continue;
        sh_exec_line(line);
    }
    smp_shutdown_all();
    k_puts("MAYNIX halted.\n");
}
