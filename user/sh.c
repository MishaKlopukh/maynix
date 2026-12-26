#include "sh.h"
#include "wm.h"
#include "coreutils.h"
#include "../include/libc/unistd.h"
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

#ifdef __MAYN64__
#define SH_MAX_ARGS 12
char g_argv_buf[384]; /* 12 * 32 */
#else
#define SH_MAX_ARGS 8
char g_argv_buf[256]; /* 8 * 32 */
#endif
static char g_sh_tmp[96];
static char g_sh_key[24];
static char g_sh_exp[SH_MAX_ARGS * 32];
static char g_sh_rc[16];
static char g_sh_cand[64];
static char g_sh_redir_out[32];
static char g_sh_redir_in[32];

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
        k_puts("MAYNIX 1.0 sh (builtins: cd pwd env export unset sync mount uptime help exit/halt)\n");
        k_puts("  /bin tools: ls cat wc grep head tail cp mv rm mkdir touch stat hexdump diff sort uniq echo vi\n");
        k_puts("  /bin toolchain: cc [-c] [-O0|-O2], as [-c], ld, dis\n");
        k_puts("  /bin system: uname dmesg free df lsmem lstiles ps preempt cores smpbench hwbench wm mde\n");
        return 0;
    }
    if (k_strcmp(cmd, "env") == 0) {
        int ei = 0;
        while (kenv_at(ei, g_sh_tmp, 96) == 0) {
            k_puts(g_sh_tmp); k_putc('\n');
            ei++;
        }
        return 0;
    }
    if (k_strcmp(cmd, "export") == 0) {
        if (argc < 2) {
            int ei = 0;
            while (kenv_at(ei, g_sh_tmp, 96) == 0) { k_puts("export "); k_puts(g_sh_tmp); k_putc('\n'); ei++; }
            return 0;
        }
        const char *spec = sh_arg(1);
        int eq = k_strchr(spec, '=');
        if (eq <= 0) { k_puts("usage: export KEY=VALUE\n"); return 1; }
        int k = 0;
        while (k < eq && k < 23) { g_sh_key[k] = spec[k]; k++; }
        g_sh_key[k] = 0;
        if (kenv_set(g_sh_key, spec + eq + 1, 1) < 0) { k_puts("export: env full\n"); return 1; }
        return 0;
    }
    if (k_strcmp(cmd, "unset") == 0) {
        if (argc < 2) { k_puts("usage: unset KEY\n"); return 1; }
        kenv_unset(sh_arg(1));
        return 0;
    }
    if (argc == 1) {
        int eq = k_strchr(cmd, '=');
        if (eq > 0 && cmd[0] != '/') {
            int k = 0;
            while (k < eq && k < 23) { g_sh_key[k] = cmd[k]; k++; }
            g_sh_key[k] = 0;
            kenv_set(g_sh_key, cmd + eq + 1, 1);
            return 0;
        }
    }
    if (k_strcmp(cmd, "uptime") == 0) { k_puts("cycles="); k_putint(hw_cycles()); k_putc('\n'); return 0; }
    if (k_strcmp(cmd, "pwd") == 0) {
        mfs_pwd_str(g_cwd, g_sh_tmp);
        k_puts(g_sh_tmp); k_putc('\n');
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

    /* Expand $? and $VAR environment variables in arguments before exec */
    char *argv_ptrs[SH_MAX_ARGS];
    sh_int_to_str(g_last_rc, g_sh_rc);
    int i;
    for (i = 0; i < argc; i++) {
        const char *src = sh_arg(i);
        char *dst = &g_sh_exp[i * 32];
        int si = 0, di = 0;
        while (src[si] && di < 31) {
            if (src[si] == '$' && src[si + 1] == '?') {
                int k = 0;
                while (g_sh_rc[k] && di < 31) dst[di++] = g_sh_rc[k++];
                si += 2;
            } else if (src[si] == '$' && (k_isalpha(src[si + 1]) || src[si + 1] == '_')) {
                si++;
                int vk = 0;
                while ((k_isalnum(src[si]) || src[si] == '_') && vk < 23) g_sh_key[vk++] = src[si++];
                g_sh_key[vk] = 0;
                const char *val = kenv_get(g_sh_key);
                if (val) {
                    int k = 0;
                    while (val[k] && di < 31) dst[di++] = val[k++];
                }
            } else {
                dst[di++] = src[si++];
            }
        }
        dst[di] = 0;
        argv_ptrs[i] = dst;
    }
    cmd = argv_ptrs[0];

    /* Resolve direct path or search colon-separated PATH environment variable */
    int ino = mfs_resolve(g_cwd, cmd);
    if (ino < 0 || g_inodes[ino].type != FT_BIN) {
        const char *path_env = kenv_get("PATH");
        if (!path_env || !path_env[0]) path_env = "/bin";
        int pi = 0;
        while (path_env[pi]) {
            int cl = 0;
            while (path_env[pi] && path_env[pi] != ':' && cl < 40) g_sh_cand[cl++] = path_env[pi++];
            if (path_env[pi] == ':') pi++;
            if (cl > 0 && g_sh_cand[cl - 1] != '/' && cl < 62) g_sh_cand[cl++] = '/';
            int k = 0;
            while (cmd[k] && cl < 63) g_sh_cand[cl++] = cmd[k++];
            g_sh_cand[cl] = 0;
            int t = mfs_resolve(0, g_sh_cand);
            if (t > 0 && g_inodes[t].type == FT_BIN) { ino = t; break; }
        }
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

static int sh_run_stage(const char *seg, int seg_len, int in_fd, int out_fd) {
    int raw_argc = sh_tokenize(seg, seg_len);
    int argc = 0;
    int redir_out_mode = 0;
    int redir_in = 0;
    g_sh_redir_out[0] = 0;
    g_sh_redir_in[0] = 0;

    int i = 0;
    while (i < raw_argc) {
        char *tok = sh_arg(i);
        if (k_strcmp(tok, ">") == 0 && i + 1 < raw_argc) {
            redir_out_mode = 1;
            k_strncpy(g_sh_redir_out, sh_arg(i + 1), 32);
            i += 2;
        } else if (k_strcmp(tok, ">>") == 0 && i + 1 < raw_argc) {
            redir_out_mode = 2;
            k_strncpy(g_sh_redir_out, sh_arg(i + 1), 32);
            i += 2;
        } else if (k_strcmp(tok, "<") == 0 && i + 1 < raw_argc) {
            redir_in = 1;
            k_strncpy(g_sh_redir_in, sh_arg(i + 1), 32);
            i += 2;
        } else {
            if (argc != i) k_strncpy(sh_arg(argc), tok, 32);
            argc++;
            i++;
        }
    }

    int saved_in  = u_dup(STDIN_FILENO);
    int saved_out = u_dup(STDOUT_FILENO);
    int tmp_in = -1, tmp_out = -1;

    if (redir_in) {
        tmp_in = u_open(g_sh_redir_in, O_RDONLY);
        if (tmp_in < 0) {
            k_puts("sh: cannot open input\n");
            u_close(saved_in); u_close(saved_out);
            return 1;
        }
        u_dup2(tmp_in, STDIN_FILENO);
    } else if (in_fd >= 0) {
        u_dup2(in_fd, STDIN_FILENO);
    }

    if (out_fd >= 0) {
        u_dup2(out_fd, STDOUT_FILENO);
    } else if (redir_out_mode) {
        int fl = O_WRONLY | O_CREAT | ((redir_out_mode == 1) ? O_TRUNC : O_APPEND);
        tmp_out = u_open(g_sh_redir_out, fl);
        if (tmp_out < 0) {
            k_puts("sh: cannot open output\n");
            if (tmp_in >= 0) u_close(tmp_in);
            u_dup2(saved_in, STDIN_FILENO);
            u_close(saved_in); u_close(saved_out);
            return 1;
        }
        u_dup2(tmp_out, STDOUT_FILENO);
    }

    int rc = sh_exec_single(argc);

    if (tmp_in >= 0)  u_close(tmp_in);
    if (tmp_out >= 0) u_close(tmp_out);
    u_dup2(saved_in, STDIN_FILENO);
    u_dup2(saved_out, STDOUT_FILENO);
    u_close(saved_in);
    u_close(saved_out);
    return rc;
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

    int prev_rfd = -1;
    int s;
    for (s = 0; s < nstages; s++) {
        int has_next = (s + 1 < nstages);
        int pfd[2];
        pfd[0] = -1; pfd[1] = -1;
        if (has_next) {
            if (u_pipe(pfd) < 0) break;
        }
        g_last_rc = sh_run_stage(line + starts[s], ends[s] - starts[s], prev_rfd, pfd[1]);
        if (prev_rfd >= 0) u_close(prev_rfd);
        if (pfd[1] >= 0)   u_close(pfd[1]);
        prev_rfd = pfd[0];
    }
    if (prev_rfd >= 0) u_close(prev_rfd);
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
