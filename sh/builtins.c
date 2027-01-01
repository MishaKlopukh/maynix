/* ============================================================================
 * maynix/sh/builtins.c — POSIX & MAYNIX shell builtins
 * ============================================================================ */

#include "sh.h"

int sh_is_builtin(const char *name) {
    if (!name) return 0;
    if (strcmp(name, "cd") == 0 || strcmp(name, "pwd") == 0 ||
        strcmp(name, "echo") == 0 || strcmp(name, "printf") == 0 ||
        strcmp(name, "export") == 0 || strcmp(name, "unset") == 0 ||
        strcmp(name, "env") == 0 || strcmp(name, "set") == 0 ||
        strcmp(name, "local") == 0 || strcmp(name, "shift") == 0 ||
        strcmp(name, "return") == 0 || strcmp(name, "break") == 0 ||
        strcmp(name, "continue") == 0 || strcmp(name, "exit") == 0 ||
        strcmp(name, "true") == 0 || strcmp(name, "false") == 0 ||
        strcmp(name, ":") == 0 || strcmp(name, "test") == 0 ||
        strcmp(name, "[") == 0 || strcmp(name, "eval") == 0 ||
        strcmp(name, "source") == 0 || strcmp(name, ".") == 0 ||
        strcmp(name, "alias") == 0 || strcmp(name, "unalias") == 0 ||
        strcmp(name, "type") == 0 || strcmp(name, "which") == 0 ||
        strcmp(name, "read") == 0 || strcmp(name, "jobs") == 0 ||
        strcmp(name, "wait") == 0 || strcmp(name, "kill") == 0 ||
        strcmp(name, "history") == 0 || strcmp(name, "help") == 0 ||
        strcmp(name, "sync") == 0 || strcmp(name, "mount") == 0 ||
        strcmp(name, "uptime") == 0 || strcmp(name, "halt") == 0 ||
        strcmp(name, "poweroff") == 0) return 1;
    return 0;
}

/* ---- test / [ recursive descent evaluator ---- */
typedef struct {
    char **av;
    int pos;
    int end;
    int err;
} tst_t;

static int tst_or(tst_t *t);

static int tst_primary(tst_t *t) {
    if (t->pos >= t->end) return 0;
    const char *a = t->av[t->pos];
    if (strcmp(a, "!") == 0) {
        t->pos++;
        return !tst_primary(t);
    }
    if (strcmp(a, "(") == 0) {
        t->pos++;
        int v = tst_or(t);
        if (t->pos < t->end && strcmp(t->av[t->pos], ")") == 0) t->pos++;
        else t->err = 1;
        return v;
    }
    /* Unary file/string operators */
    if (t->pos + 1 < t->end) {
        const char *b = t->av[t->pos + 1];
        if (strcmp(a, "-z") == 0) { t->pos += 2; return b[0] == 0; }
        if (strcmp(a, "-n") == 0) { t->pos += 2; return b[0] != 0; }
        if (strcmp(a, "-e") == 0 || strcmp(a, "-r") == 0 || strcmp(a, "-w") == 0) {
            mstat_t st; t->pos += 2; return stat(b, &st) == 0;
        }
        if (strcmp(a, "-f") == 0) {
            mstat_t st; t->pos += 2; return stat(b, &st) == 0 && st.type == FT_FILE;
        }
        if (strcmp(a, "-d") == 0) {
            mstat_t st; t->pos += 2; return stat(b, &st) == 0 && st.type == FT_DIR;
        }
        if (strcmp(a, "-x") == 0) {
            mstat_t st; t->pos += 2; return stat(b, &st) == 0 && (st.type == FT_BIN || st.type == FT_DIR);
        }
        if (strcmp(a, "-s") == 0) {
            mstat_t st; t->pos += 2; return stat(b, &st) == 0 && st.size > 0;
        }
    }
    /* Binary operators */
    if (t->pos + 2 < t->end) {
        const char *op = t->av[t->pos + 1];
        const char *rhs = t->av[t->pos + 2];
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) { t->pos += 3; return strcmp(a, rhs) == 0; }
        if (strcmp(op, "!=") == 0) { t->pos += 3; return strcmp(a, rhs) != 0; }
        if (strcmp(op, "-eq") == 0) { t->pos += 3; return atoi(a) == atoi(rhs); }
        if (strcmp(op, "-ne") == 0) { t->pos += 3; return atoi(a) != atoi(rhs); }
        if (strcmp(op, "-lt") == 0) { t->pos += 3; return atoi(a) < atoi(rhs); }
        if (strcmp(op, "-le") == 0) { t->pos += 3; return atoi(a) <= atoi(rhs); }
        if (strcmp(op, "-gt") == 0) { t->pos += 3; return atoi(a) > atoi(rhs); }
        if (strcmp(op, "-ge") == 0) { t->pos += 3; return atoi(a) >= atoi(rhs); }
    }
    t->pos++;
    return a[0] != 0;
}

static int tst_and(tst_t *t) {
    int v = tst_primary(t);
    while (t->pos < t->end && strcmp(t->av[t->pos], "-a") == 0) {
        t->pos++;
        int r = tst_primary(t);
        v = (v && r);
    }
    return v;
}

static int tst_or(tst_t *t) {
    int v = tst_and(t);
    while (t->pos < t->end && strcmp(t->av[t->pos], "-o") == 0) {
        t->pos++;
        int r = tst_and(t);
        v = (v || r);
    }
    return v;
}

static int bi_echo(int argc, char **argv) {
    int nl = 1, interp = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != 0) {
        int k = 1, ok = 1;
        while (argv[i][k]) {
            if (argv[i][k] != 'n' && argv[i][k] != 'e' && argv[i][k] != 'E') { ok = 0; break; }
            k++;
        }
        if (!ok) break;
        k = 1;
        while (argv[i][k]) {
            if (argv[i][k] == 'n') nl = 0;
            else if (argv[i][k] == 'e') interp = 1;
            else if (argv[i][k] == 'E') interp = 0;
            k++;
        }
        i++;
    }
    int first = 1;
    for (; i < argc; i++) {
        if (!first) write(STDOUT_FILENO, " ", 1);
        first = 0;
        const char *s = argv[i];
        if (!interp) {
            int n = strlen(s);
            if (n > 0) write(STDOUT_FILENO, s, n);
        } else {
            int k = 0;
            while (s[k]) {
                if (s[k] == '\\' && s[k + 1]) {
                    k++;
                    char c = s[k++];
                    if (c == 'n') c = '\n';
                    else if (c == 't') c = '\t';
                    else if (c == 'r') c = '\r';
                    else if (c == '\\') c = '\\';
                    write(STDOUT_FILENO, &c, 1);
                } else {
                    write(STDOUT_FILENO, &s[k], 1);
                    k++;
                }
            }
        }
    }
    if (nl) write(STDOUT_FILENO, "\n", 1);
    return 0;
}

static int bi_printf(int argc, char **argv) {
    if (argc < 2) { dprintf(STDERR_FILENO, "printf: usage: printf format [args...]\n"); return 1; }
    const char *fmt = argv[1];
    int ai = 2;
    do {
        int start_ai = ai;
        int fi = 0;
        while (fmt[fi]) {
            if (fmt[fi] == '\\' && fmt[fi + 1]) {
                fi++;
                char c = fmt[fi++];
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'r') c = '\r';
                else if (c == '\\') c = '\\';
                write(STDOUT_FILENO, &c, 1);
            } else if (fmt[fi] == '%' && fmt[fi + 1]) {
                fi++;
                char c = fmt[fi++];
                if (c == '%') { write(STDOUT_FILENO, "%", 1); }
                else if (c == 's') {
                    const char *s = (ai < argc) ? argv[ai++] : "";
                    int n = strlen(s);
                    if (n > 0) write(STDOUT_FILENO, s, n);
                } else if (c == 'd' || c == 'i') {
                    int v = (ai < argc) ? atoi(argv[ai++]) : 0;
                    char nb[24]; itoa(v, nb, 10);
                    write(STDOUT_FILENO, nb, strlen(nb));
                } else if (c == 'x') {
                    int v = (ai < argc) ? atoi(argv[ai++]) : 0;
                    char nb[24]; itoa(v, nb, 16);
                    write(STDOUT_FILENO, nb, strlen(nb));
                } else if (c == 'c') {
                    char ch = (ai < argc && argv[ai][0]) ? argv[ai][0] : 0;
                    if (ai < argc) ai++;
                    if (ch) write(STDOUT_FILENO, &ch, 1);
                } else {
                    write(STDOUT_FILENO, &c, 1);
                }
            } else {
                write(STDOUT_FILENO, &fmt[fi], 1);
                fi++;
            }
        }
        if (ai == start_ai) break;
    } while (ai < argc);
    return 0;
}

int sh_run_builtin(sh_t *sh, int argc, char **argv) {
    const char *cmd = argv[0];

    if (strcmp(cmd, "true") == 0 || strcmp(cmd, ":") == 0) return 0;
    if (strcmp(cmd, "false") == 0) return 1;
    if (strcmp(cmd, "echo") == 0) return bi_echo(argc, argv);
    if (strcmp(cmd, "printf") == 0) return bi_printf(argc, argv);

    if (strcmp(cmd, "pwd") == 0) {
        char buf[128];
        getcwd(buf, 128);
        dprintf(STDOUT_FILENO, "%s\n", buf);
        return 0;
    }

    if (strcmp(cmd, "cd") == 0) {
        const char *target = (argc >= 2) ? argv[1] : sh_var_get(sh, "HOME");
        if (!target || !target[0]) target = "/";
        int print_dir = 0;
        if (strcmp(target, "-") == 0) {
            target = sh_var_get(sh, "OLDPWD");
            if (!target || !target[0]) { dprintf(STDERR_FILENO, "cd: OLDPWD not set\n"); return 1; }
            print_dir = 1;
        }
        char old_cwd[128], new_cwd[128];
        getcwd(old_cwd, 128);
        if (chdir(target) < 0) {
            dprintf(STDERR_FILENO, "cd: %s: not a directory\n", target);
            return 1;
        }
        getcwd(new_cwd, 128);
        sh_var_set(sh, "OLDPWD", old_cwd, 1);
        sh_var_set(sh, "PWD", new_cwd, 1);
        if (print_dir) dprintf(STDOUT_FILENO, "%s\n", new_cwd);
        return 0;
    }

    if (strcmp(cmd, "env") == 0) {
        char buf[128];
        int ei = 0;
        while (env_at(ei, buf, 128) == 0) {
            dprintf(STDOUT_FILENO, "%s\n", buf);
            ei++;
        }
        return 0;
    }

    if (strcmp(cmd, "export") == 0) {
        if (argc < 2) {
            sh_var_t *v = sh->vars;
            while (v) {
                if (v->exported) dprintf(STDOUT_FILENO, "export %s=%s\n", v->name, v->val);
                v = v->next;
            }
            return 0;
        }
        int i;
        for (i = 1; i < argc; i++) {
            const char *s = argv[i];
            int eq = strchr(s, '=');
            if (eq > 0) {
                char *k = strndup(s, eq);
                sh_var_set(sh, k, s + eq + 1, 1);
                free(k);
            } else if (sh_is_valid_ident(s)) {
                const char *cur = sh_var_get(sh, s);
                sh_var_set(sh, s, cur ? cur : "", 1);
            } else {
                dprintf(STDERR_FILENO, "export: invalid identifier: %s\n", s);
                return 1;
            }
        }
        return 0;
    }

    if (strcmp(cmd, "local") == 0) {
        int i;
        for (i = 1; i < argc; i++) {
            const char *s = argv[i];
            int eq = strchr(s, '=');
            if (eq > 0) {
                char *k = strndup(s, eq);
                sh_var_set_local(sh, k, s + eq + 1);
                free(k);
            } else if (sh_is_valid_ident(s)) {
                sh_var_set_local(sh, s, "");
            }
        }
        return 0;
    }

    if (strcmp(cmd, "unset") == 0) {
        int i;
        for (i = 1; i < argc; i++) sh_var_unset(sh, argv[i]);
        return 0;
    }

    if (strcmp(cmd, "set") == 0) {
        if (argc < 2) {
            sh_var_t *v = sh->vars;
            while (v) {
                dprintf(STDOUT_FILENO, "%s=%s\n", v->name, v->val);
                v = v->next;
            }
            return 0;
        }
        int i = 1;
        while (i < argc) {
            if (strcmp(argv[i], "--") == 0) {
                i++;
                sh_set_pos_args(sh, argc - i, argv + i);
                return 0;
            }
            if (argv[i][0] == '-' || argv[i][0] == '+') {
                int on = (argv[i][0] == '-');
                int k = 1;
                while (argv[i][k]) {
                    if (argv[i][k] == 'e') sh->opt_errexit = on;
                    else if (argv[i][k] == 'x') sh->opt_xtrace = on;
                    k++;
                }
                i++;
            } else {
                sh_set_pos_args(sh, argc - i, argv + i);
                return 0;
            }
        }
        return 0;
    }

    if (strcmp(cmd, "shift") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        if (n < 0 || n > sh->pos_argc) return 1;
        int i;
        for (i = 0; i < n; i++) if (sh->pos_argv[i]) free(sh->pos_argv[i]);
        for (i = 0; i < sh->pos_argc - n; i++) sh->pos_argv[i] = sh->pos_argv[i + n];
        sh->pos_argc -= n;
        if (sh->pos_argv) sh->pos_argv[sh->pos_argc] = (char *)0;
        return 0;
    }

    if (strcmp(cmd, "return") == 0) {
        sh->ret_rc = (argc >= 2) ? atoi(argv[1]) : sh->last_rc;
        sh->returning = 1;
        return sh->ret_rc;
    }

    if (strcmp(cmd, "break") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (sh->loop_depth > 0) sh->break_n = (n > sh->loop_depth) ? sh->loop_depth : n;
        return 0;
    }

    if (strcmp(cmd, "continue") == 0) {
        int n = (argc >= 2) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (sh->loop_depth > 0) sh->continue_n = (n > sh->loop_depth) ? sh->loop_depth : n;
        return 0;
    }

    if (strcmp(cmd, "exit") == 0) {
        sh->exit_rc = (argc >= 2) ? atoi(argv[1]) : sh->last_rc;
        sh->exiting = 1;
        return sh->exit_rc;
    }

    if (strcmp(cmd, "halt") == 0 || strcmp(cmd, "poweroff") == 0) {
        if (sys_halt() < 0) return 1;
        sh->exiting = 1;
        sh->exit_rc = 0;
        return 0;
    }

    if (strcmp(cmd, "test") == 0 || strcmp(cmd, "[") == 0) {
        int end = argc;
        if (strcmp(cmd, "[") == 0) {
            if (argc < 2 || strcmp(argv[argc - 1], "]") != 0) {
                dprintf(STDERR_FILENO, "sh: [: missing ']'\n");
                return 2;
            }
            end = argc - 1;
        }
        tst_t t;
        t.av = argv;
        t.pos = 1;
        t.end = end;
        t.err = 0;
        if (t.pos >= t.end) return 1;
        int v = tst_or(&t);
        if (t.err) { dprintf(STDERR_FILENO, "sh: test: syntax error\n"); return 2; }
        return v ? 0 : 1;
    }

    if (strcmp(cmd, "eval") == 0) {
        if (argc < 2) return 0;
        sbuf_t sb; sb_init(&sb);
        int i;
        for (i = 1; i < argc; i++) {
            if (i > 1) sb_putc(&sb, ' ');
            sb_puts(&sb, argv[i]);
        }
        char *s = sb_take(&sb);
        int rc = sh_run_string(sh, s);
        free(s);
        return rc;
    }

    if (strcmp(cmd, "source") == 0 || strcmp(cmd, ".") == 0) {
        if (argc < 2) { dprintf(STDERR_FILENO, "source: filename required\n"); return 1; }
        return sh_run_script(sh, argv[1], -1, (char **)0);
    }

    if (strcmp(cmd, "alias") == 0) {
        if (argc < 2) {
            sh_alias_t *a = sh->aliases;
            while (a) { dprintf(STDOUT_FILENO, "alias %s='%s'\n", a->name, a->val); a = a->next; }
            return 0;
        }
        int i;
        for (i = 1; i < argc; i++) {
            int eq = strchr(argv[i], '=');
            if (eq > 0) {
                char *k = strndup(argv[i], eq);
                sh_alias_set(sh, k, argv[i] + eq + 1);
                free(k);
            } else {
                sh_alias_t *a = sh_alias_find(sh, argv[i]);
                if (!a) { dprintf(STDERR_FILENO, "alias: %s: not found\n", argv[i]); return 1; }
                dprintf(STDOUT_FILENO, "alias %s='%s'\n", a->name, a->val);
            }
        }
        return 0;
    }

    if (strcmp(cmd, "unalias") == 0) {
        if (argc < 2) { dprintf(STDERR_FILENO, "usage: unalias name...\n"); return 1; }
        int i, rc = 0;
        for (i = 1; i < argc; i++) {
            if (sh_alias_unset(sh, argv[i]) < 0) rc = 1;
        }
        return rc;
    }

    if (strcmp(cmd, "type") == 0 || strcmp(cmd, "which") == 0) {
        if (argc < 2) return 1;
        int i, rc = 0;
        for (i = 1; i < argc; i++) {
            const char *n = argv[i];
            sh_alias_t *a = sh_alias_find(sh, n);
            if (a && strcmp(cmd, "type") == 0) {
                dprintf(STDOUT_FILENO, "%s is aliased to '%s'\n", n, a->val);
            } else if (sh_is_builtin(n) && strcmp(cmd, "type") == 0) {
                dprintf(STDOUT_FILENO, "%s is a shell builtin\n", n);
            } else if (sh_func_find(sh, n) && strcmp(cmd, "type") == 0) {
                dprintf(STDOUT_FILENO, "%s is a function\n", n);
            } else {
                char *p = sh_find_in_path(sh, n);
                if (p) { dprintf(STDOUT_FILENO, "%s\n", p); free(p); }
                else { dprintf(STDERR_FILENO, "%s: not found\n", n); rc = 1; }
            }
        }
        return rc;
    }

    if (strcmp(cmd, "read") == 0) {
        int i = 1;
        const char *prompt = (const char *)0;
        while (i < argc && argv[i][0] == '-') {
            if (strcmp(argv[i], "-r") == 0) i++;
            else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) { prompt = argv[i + 1]; i += 2; }
            else break;
        }
        if (prompt && isatty(STDIN_FILENO)) write(STDOUT_FILENO, prompt, strlen(prompt));
        sbuf_t line; sb_init(&line);
        char c;
        int got_any = 0;
        while (read(STDIN_FILENO, &c, 1) > 0) {
            got_any = 1;
            if (c == '\n' || c == '\r') break;
            sb_putc(&line, c);
        }
        if (!got_any) { sb_free(&line); return 1; }
        char *ls = sb_take(&line);
        if (i >= argc) {
            sh_var_set(sh, "REPLY", ls, -1);
        } else {
            int p = 0;
            while (i < argc) {
                while (ls[p] == ' ' || ls[p] == '\t') p++;
                if (i == argc - 1) {
                    sh_var_set(sh, argv[i], ls + p, -1);
                } else {
                    int s = p;
                    while (ls[p] && ls[p] != ' ' && ls[p] != '\t') p++;
                    char *part = strndup(ls + s, p - s);
                    sh_var_set(sh, argv[i], part, -1);
                    free(part);
                }
                i++;
            }
        }
        free(ls);
        return 0;
    }

    if (strcmp(cmd, "jobs") == 0) {
        sh_reap_jobs(sh, 0);
        int i;
        for (i = 0; i < SH_MAX_JOBS; i++) {
            sh_job_t *j = &sh->jobs[i];
            if (j->state == 0) continue;
            dprintf(STDOUT_FILENO, "[%d]  %d  %s  %s\n",
                    j->id, j->pid, (j->state == 1) ? "Running" : "Done", j->cmd);
        }
        return 0;
    }

    if (strcmp(cmd, "wait") == 0) {
        int rc = 0;
        if (argc < 2) {
            int st = 0;
            while (waitpid(-1, &st, 0) > 0) rc = WIFSIGNALED(st) ? (128 + WTERMSIG(st)) : WEXITSTATUS(st);
            int i;
            for (i = 0; i < SH_MAX_JOBS; i++) {
                if (sh->jobs[i].state == 2) sh->jobs[i].state = 0;
                else if (sh->jobs[i].state == 1 && kill(sh->jobs[i].pid, 0) < 0) sh->jobs[i].state = 0;
            }
            return rc;
        }
        int i;
        for (i = 1; i < argc; i++) {
            int pid = 0;
            if (argv[i][0] == '%') {
                int jid = atoi(argv[i] + 1);
                int j;
                for (j = 0; j < SH_MAX_JOBS; j++) {
                    if (sh->jobs[j].state != 0 && sh->jobs[j].id == jid) { pid = sh->jobs[j].pid; break; }
                }
            } else {
                pid = atoi(argv[i]);
            }
            if (pid > 0) {
                int st = 0;
                if (waitpid(pid, &st, 0) > 0) rc = WIFSIGNALED(st) ? (128 + WTERMSIG(st)) : WEXITSTATUS(st);
                else rc = 127;
                int j;
                for (j = 0; j < SH_MAX_JOBS; j++) {
                    if (sh->jobs[j].pid == pid) sh->jobs[j].state = 0;
                }
            }
        }
        return rc;
    }

    if (strcmp(cmd, "kill") == 0) {
        int sig = SIGTERM, i = 1;
        if (i < argc && argv[i][0] == '-' && argv[i][1] != 0) {
            if (strcmp(argv[i], "-9") == 0 || strcmp(argv[i], "-KILL") == 0) sig = SIGKILL;
            else if (strcmp(argv[i], "-2") == 0 || strcmp(argv[i], "-INT") == 0) sig = SIGINT;
            else if (strcmp(argv[i], "-0") == 0) sig = 0;
            else if (strcmp(argv[i], "-15") == 0 || strcmp(argv[i], "-TERM") == 0) sig = SIGTERM;
            i++;
        }
        if (i >= argc) { dprintf(STDERR_FILENO, "usage: kill [-sig] pid...\n"); return 1; }
        int rc = 0;
        for (; i < argc; i++) {
            int pid = 0;
            if (argv[i][0] == '%') {
                int jid = atoi(argv[i] + 1);
                int j;
                for (j = 0; j < SH_MAX_JOBS; j++) {
                    if (sh->jobs[j].state != 0 && sh->jobs[j].id == jid) { pid = sh->jobs[j].pid; break; }
                }
            } else {
                pid = atoi(argv[i]);
            }
            if (pid <= 0 || kill(pid, sig) < 0) {
                dprintf(STDERR_FILENO, "kill: %s: no such process\n", argv[i]);
                rc = 1;
            }
        }
        return rc;
    }

    if (strcmp(cmd, "history") == 0) {
        int i;
        for (i = 0; i < sh->hist_count; i++) {
            char *h = sh_hist_get(sh, i);
            if (h) dprintf(STDOUT_FILENO, "  %d  %s\n", i + 1, h);
        }
        return 0;
    }

    if (strcmp(cmd, "sync") == 0) {
        int n = sync();
        if (n < 0) { dprintf(STDERR_FILENO, "sync: disk error\n"); return 1; }
        dprintf(STDOUT_FILENO, "sync: saved %d inodes\n", n);
        return 0;
    }

    if (strcmp(cmd, "mount") == 0) {
        int n = mount_fs();
        if (n < 0) { dprintf(STDERR_FILENO, "mount: no valid MFS3 disk\n"); return 1; }
        dprintf(STDOUT_FILENO, "mount: loaded %d inodes\n", n);
        return 0;
    }

    if (strcmp(cmd, "uptime") == 0) {
        dprintf(STDOUT_FILENO, "cycles=%d\n", u_ticks());
        return 0;
    }

    if (strcmp(cmd, "help") == 0) {
        dprintf(STDOUT_FILENO, "MAYNIX 1.0 /bin/sh (POSIX-subset userspace shell)\n");
        dprintf(STDOUT_FILENO, "  builtins: cd pwd echo printf export unset env set local shift return break continue\n");
        dprintf(STDOUT_FILENO, "            exit true false : test [ eval source . alias unalias type which read\n");
        dprintf(STDOUT_FILENO, "            jobs wait kill history sync mount uptime help halt/poweroff\n");
        dprintf(STDOUT_FILENO, "  syntax:   if/elif/else/fi for while until case/esac funcs () {} | && || ! ;\n");
        dprintf(STDOUT_FILENO, "            < > >> 2> 2>&1 &> << <<< $(...) `...` $((...)) ${VAR:-/:=/:+/#/%} * ? []\n");
        return 0;
    }

    return 127;
}
