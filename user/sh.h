#ifndef MAYNIX_SH_H
#define MAYNIX_SH_H

#include "coreutils.h"
#include "wm.h"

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

static int sh_exec_single(int argc) {
    if (argc == 0) return 0;
    char *cmd = sh_arg(0);

    if (k_strcmp(cmd, "halt") == 0 || k_strcmp(cmd, "poweroff") == 0 || k_strcmp(cmd, "exit") == 0) {
        g_sh_halt = 1;
        return 0;
    }
    if (k_strcmp(cmd, "help") == 0) {
        k_puts("MAYNIX 1.0 sh: ls cat head echo pwd cd mkdir rm cp mv touch stat wc grep\n");
        k_puts("  toolchain: cc [-O0|-O2] <src> [-o <out>], as <src> [-o <out>], dis <bin>\n");
        k_puts("  system: uname dmesg uptime free df lsmem lstiles ps preempt cores smpbench hwbench gui sync mount halt\n");
        return 0;
    }
    if (k_strcmp(cmd, "uname") == 0)    return cmd_uname();
    if (k_strcmp(cmd, "dmesg") == 0)    return cmd_dmesg();
    if (k_strcmp(cmd, "uptime") == 0)   { k_puts("cycles="); k_putint(hw_cycles()); k_putc('\n'); return 0; }
    if (k_strcmp(cmd, "free") == 0)     return cmd_free();
    if (k_strcmp(cmd, "df") == 0)       return cmd_df();
    if (k_strcmp(cmd, "lsmem") == 0)    return cmd_lsmem();
    if (k_strcmp(cmd, "lstiles") == 0)  return cmd_lstiles();
    if (k_strcmp(cmd, "ps") == 0)       return cmd_ps();
    if (k_strcmp(cmd, "preempt") == 0)  return cmd_preempt();
    if (k_strcmp(cmd, "cores") == 0)    return cmd_cores();
    if (k_strcmp(cmd, "hwbench") == 0)  return cmd_hwbench();
    if (k_strcmp(cmd, "smpbench") == 0) return cmd_smpbench();
    if (k_strcmp(cmd, "gui") == 0)      return cmd_gui(argc >= 2 && k_strcmp(sh_arg(1), "-i") == 0);
    if (k_strcmp(cmd, "wm") == 0)       return cmd_wm(argc >= 2 && k_strcmp(sh_arg(1), "-i") == 0);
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
    if (k_strcmp(cmd, "ls") == 0)    return cmd_ls(argc >= 2 ? sh_arg(1) : "");
    if (k_strcmp(cmd, "cat") == 0)   return cmd_cat(argc >= 2 ? sh_arg(1) : "");
    if (k_strcmp(cmd, "head") == 0)  return cmd_head(argc >= 2 ? sh_arg(1) : "");
    if (k_strcmp(cmd, "wc") == 0)    return cmd_wc(argc >= 2 ? sh_arg(1) : "");
    if (k_strcmp(cmd, "grep") == 0)  return cmd_grep(argc >= 2 ? sh_arg(1) : "", argc >= 3 ? sh_arg(2) : "");
    if (k_strcmp(cmd, "stat") == 0)  return argc >= 2 ? cmd_stat(sh_arg(1)) : 1;
    if (k_strcmp(cmd, "dis") == 0)   return argc >= 2 ? cmd_dis(sh_arg(1)) : 1;
    if (k_strcmp(cmd, "mkdir") == 0) {
        if (argc < 2 || mfs_mkdir(g_cwd, sh_arg(1)) < 0) { k_puts("mkdir: failed\n"); return 1; }
        return 0;
    }
    if (k_strcmp(cmd, "rm") == 0) {
        if (argc < 2 || mfs_unlink(g_cwd, sh_arg(1)) < 0) { k_puts("rm: failed\n"); return 1; }
        return 0;
    }
    if (k_strcmp(cmd, "touch") == 0) {
        if (argc < 2 || mfs_create(g_cwd, sh_arg(1), FT_FILE) < 0) { k_puts("touch: failed\n"); return 1; }
        return 0;
    }
    if (k_strcmp(cmd, "cp") == 0) {
        if (argc < 3) { k_puts("usage: cp <src> <dst>\n"); return 1; }
        return cmd_cp(sh_arg(1), sh_arg(2));
    }
    if (k_strcmp(cmd, "mv") == 0) {
        if (argc < 3) { k_puts("usage: mv <src> <dst>\n"); return 1; }
        return cmd_mv(sh_arg(1), sh_arg(2));
    }
    if (k_strcmp(cmd, "echo") == 0) {
        int i;
        for (i = 1; i < argc; i++) {
            if (i > 1) k_putc(' ');
            if (k_strcmp(sh_arg(i), "$?") == 0) k_putint(g_last_rc);
            else k_puts(sh_arg(i));
        }
        k_putc('\n');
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
    if (k_strcmp(cmd, "cc") == 0) {
        int opt = 2;
        const char *srcp = "";
        const char *outp = "a.out";
        int i = 1;
        while (i < argc) {
            if (k_strcmp(sh_arg(i), "-O0") == 0) { opt = 0; i++; }
            else if (k_strcmp(sh_arg(i), "-O2") == 0) { opt = 2; i++; }
            else if (k_strcmp(sh_arg(i), "-o") == 0 && i + 1 < argc) { outp = sh_arg(i + 1); i += 2; }
            else if (srcp[0] == 0) { srcp = sh_arg(i); i++; }
            else { outp = sh_arg(i); i++; }
        }
        if (srcp[0] == 0) { k_puts("usage: cc [-O0|-O2] <src.c> [-o <out>]\n"); return 1; }
        return cmd_cc(srcp, outp, opt);
    }
    if (k_strcmp(cmd, "as") == 0) {
        if (argc < 2) { k_puts("usage: as <src.s> [-o <out>]\n"); return 1; }
        const char *outp = "a.out";
        if (argc >= 4 && k_strcmp(sh_arg(2), "-o") == 0) outp = sh_arg(3);
        else if (argc >= 3 && sh_arg(2)[0] != '-') outp = sh_arg(2);
        return cmd_as(sh_arg(1), outp);
    }

    /* Direct path or /bin/<cmd> MEXE execution */
    int ino = mfs_resolve(g_cwd, cmd);
    if (ino < 0 || g_inodes[ino].type != FT_BIN) {
        char binpath[48];
        k_strcpy(binpath, "/bin/");
        int blen = 5, i = 0;
        while (cmd[i] && blen < 47) binpath[blen++] = cmd[i++];
        binpath[blen] = 0;
        ino = mfs_resolve(0, binpath);
    }
    if (ino > 0 && g_inodes[ino].type == FT_BIN) {
        int rc = 0;
        if (mexe_exec(ino, &rc) == 0) return rc;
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

static void sh_exec_line(const char *line);

static void sh_exec_line_in_term(const char *line) {
    int prev = g_sh_in_term;
    g_sh_in_term = 1;
    g_out_mode = IO_TERM;
    sh_exec_line(line);
    g_sh_in_term = prev;
    if (!g_sh_in_term) io_reset();
}

static void sh_exec_line(const char *line) {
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

static void sh_main(void) {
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
    smp_shutdown_workers();
    k_puts("MAYNIX halted.\n");
}

#endif
