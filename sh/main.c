/* ============================================================================
 * maynix/sh/main.c — Standalone MEX2 POSIX-subset shell (/bin/sh)
 * ============================================================================ */

#include "sh.h"

static sh_t g_sh;

int sh_is_valid_ident(const char *s) {
    if (!s || (!isalpha(s[0]) && s[0] != '_')) return 0;
    int i;
    for (i = 1; s[i]; i++) {
        if (!isalnum(s[i]) && s[i] != '_') return 0;
    }
    return 1;
}

int sh_is_assign(const char *w) {
    int eq = strchr(w, '=');
    if (eq <= 0) return 0;
    int i;
    if (!isalpha(w[0]) && w[0] != '_') return 0;
    for (i = 1; i < eq; i++) {
        if (!isalnum(w[i]) && w[i] != '_') return 0;
    }
    return 1;
}

const char *sh_var_get(sh_t *sh, const char *name) {
    sh_var_t *v = sh->vars;
    while (v) {
        if (strcmp(v->name, name) == 0) return v->val;
        v = v->next;
    }
    return (const char *)0;
}

void sh_var_set(sh_t *sh, const char *name, const char *val, int export_fl) {
    if (!name || !name[0]) return;
    sh_var_t *v = sh->vars;
    while (v) {
        if (strcmp(v->name, name) == 0) {
            free(v->val);
            v->val = strdup(val ? val : "");
            if (export_fl >= 0) v->exported = export_fl;
            if (v->exported) setenv(v->name, v->val, 1);
            return;
        }
        v = v->next;
    }
    v = (sh_var_t *)malloc((int)sizeof(sh_var_t));
    v->name = strdup(name);
    v->val = strdup(val ? val : "");
    v->exported = (export_fl > 0) ? 1 : 0;
    v->scope_depth = 0;
    v->next = sh->vars;
    sh->vars = v;
    if (v->exported) setenv(v->name, v->val, 1);
}

void sh_var_set_local(sh_t *sh, const char *name, const char *val) {
    if (sh->scope_depth <= 0) { sh_var_set(sh, name, val, -1); return; }
    sh_var_t *v = sh->vars;
    while (v) {
        if (strcmp(v->name, name) == 0 && v->scope_depth == sh->scope_depth) {
            free(v->val);
            v->val = strdup(val ? val : "");
            return;
        }
        v = v->next;
    }
    v = (sh_var_t *)malloc((int)sizeof(sh_var_t));
    v->name = strdup(name);
    v->val = strdup(val ? val : "");
    v->exported = 0;
    v->scope_depth = sh->scope_depth;
    v->next = sh->vars;
    sh->vars = v;
}

void sh_var_unset(sh_t *sh, const char *name) {
    sh_var_t **pp = &sh->vars;
    while (*pp) {
        if (strcmp((*pp)->name, name) == 0) {
            sh_var_t *d = *pp;
            *pp = d->next;
            if (d->exported) unsetenv(d->name);
            free(d->name);
            free(d->val);
            free(d);
            return;
        }
        pp = &(*pp)->next;
    }
    unsetenv(name);
}

void sh_scope_push(sh_t *sh) {
    sh->scope_depth++;
}

void sh_scope_pop(sh_t *sh) {
    sh_var_t **pp = &sh->vars;
    while (*pp) {
        if ((*pp)->scope_depth == sh->scope_depth) {
            sh_var_t *d = *pp;
            *pp = d->next;
            free(d->name);
            free(d->val);
            free(d);
        } else {
            pp = &(*pp)->next;
        }
    }
    if (sh->scope_depth > 0) sh->scope_depth--;
}

void sh_var_export_all(sh_t *sh) {
    sh_var_t *v = sh->vars;
    while (v) {
        if (v->exported) setenv(v->name, v->val, 1);
        v = v->next;
    }
}

void sh_set_pos_args(sh_t *sh, int argc, char **argv) {
    if (argc < 0) argc = 0;
    char **na = (argc > 0) ? (char **)malloc(argc + 1) : (char **)0;
    int i;
    for (i = 0; i < argc; i++) na[i] = strdup(argv[i] ? argv[i] : "");
    if (na) na[argc] = (char *)0;
    sh->pos_argv = na;
    sh->pos_argc = argc;
}

sh_func_t *sh_func_find(sh_t *sh, const char *name) {
    sh_func_t *f = sh->funcs;
    while (f) {
        if (strcmp(f->name, name) == 0) return f;
        f = f->next;
    }
    return (sh_func_t *)0;
}

void sh_func_set(sh_t *sh, const char *name, ast_t *body) {
    sh_func_t *f = sh_func_find(sh, name);
    if (f) {
        ast_free(f->body);
        f->body = ast_ref(body);
        return;
    }
    f = (sh_func_t *)malloc((int)sizeof(sh_func_t));
    f->name = strdup(name);
    f->body = ast_ref(body);
    f->next = sh->funcs;
    sh->funcs = f;
}

sh_alias_t *sh_alias_find(sh_t *sh, const char *name) {
    sh_alias_t *a = sh->aliases;
    while (a) {
        if (strcmp(a->name, name) == 0) return a;
        a = a->next;
    }
    return (sh_alias_t *)0;
}

void sh_alias_set(sh_t *sh, const char *name, const char *val) {
    sh_alias_t *a = sh_alias_find(sh, name);
    if (a) { free(a->val); a->val = strdup(val ? val : ""); return; }
    a = (sh_alias_t *)malloc((int)sizeof(sh_alias_t));
    a->name = strdup(name);
    a->val = strdup(val ? val : "");
    a->next = sh->aliases;
    sh->aliases = a;
}

int sh_alias_unset(sh_t *sh, const char *name) {
    sh_alias_t **pp = &sh->aliases;
    while (*pp) {
        if (strcmp((*pp)->name, name) == 0) {
            sh_alias_t *d = *pp;
            *pp = d->next;
            free(d->name);
            free(d->val);
            free(d);
            return 0;
        }
        pp = &(*pp)->next;
    }
    return -1;
}

int sh_job_add(sh_t *sh, int pid, const char *cmd) {
    int i, slot = 0;
    for (i = 0; i < SH_MAX_JOBS; i++) {
        if (sh->jobs[i].state == 0) { slot = i; break; }
    }
    sh->next_job_id++;
    sh->jobs[slot].id = sh->next_job_id;
    sh->jobs[slot].pid = pid;
    sh->jobs[slot].state = 1;
    sh->jobs[slot].rc = 0;
    sh->jobs[slot].notified = 0;
    strncpy(sh->jobs[slot].cmd, cmd ? cmd : "", 64);
    return sh->jobs[slot].id;
}

void sh_reap_jobs(sh_t *sh, int notify) {
    int i;
    for (i = 0; i < SH_MAX_JOBS; i++) {
        sh_job_t *j = &sh->jobs[i];
        if (j->state == 1) {
            int st = 0;
            int r = waitpid(j->pid, &st, WNOHANG);
            if (r > 0) {
                j->rc = WIFSIGNALED(st) ? (128 + WTERMSIG(st)) : WEXITSTATUS(st);
                j->state = 2;
                if (notify && !j->notified) {
                    dprintf(STDERR_FILENO, "[%d]  Done (%d)  %s\n", j->id, j->rc, j->cmd);
                    j->notified = 1;
                    j->state = 0;
                }
            } else if (r < 0) {
                j->state = 0;
            }
        }
    }
}

char *sh_find_in_path(sh_t *sh, const char *cmd) {
    if (!cmd || !cmd[0]) return (char *)0;
    mstat_t st;
    if (strchr(cmd, '/') >= 0) {
        if (stat(cmd, &st) == 0 && (st.type == FT_BIN || st.type == FT_FILE)) {
            return strdup(cmd);
        }
        return (char *)0;
    }
    const char *path = sh_var_get(sh, "PATH");
    if (!path || !path[0]) path = "/bin";
    int pi = 0;
    while (path[pi]) {
        sbuf_t cand; sb_init(&cand);
        while (path[pi] && path[pi] != ':') sb_putc(&cand, path[pi++]);
        if (path[pi] == ':') pi++;
        if (cand.len > 0 && cand.data[cand.len - 1] != '/') sb_putc(&cand, '/');
        sb_puts(&cand, cmd);
        char *cs = sb_take(&cand);
        if (stat(cs, &st) == 0 && st.type == FT_BIN) return cs;
        free(cs);
    }
    return (char *)0;
}

void sh_print_prompt(sh_t *sh, char *buf, int cap) {
    const char *ps1 = sh_var_get(sh, "PS1");
    if (ps1 && ps1[0]) {
        strncpy(buf, ps1, cap);
        return;
    }
    char cwd[96];
    cwd[0] = 0;
    getcwd(cwd, 96);
    snprintf(buf, cap, "maynix:%s# ", cwd[0] ? cwd : "/");
}

static void sh_import_env(sh_t *sh) {
    char buf[128];
    int ei = 0;
    while (env_at(ei, buf, 128) == 0) {
        int eq = strchr(buf, '=');
        if (eq > 0) {
            char *k = strndup(buf, eq);
            sh_var_set(sh, k, buf + eq + 1, 1);
            free(k);
        }
        ei++;
    }
    char cwd[96];
    cwd[0] = 0;
    getcwd(cwd, 96);
    sh_var_set(sh, "PWD", cwd[0] ? cwd : "/", 1);
}

static char *expand_bang(sh_t *sh, const char *line) {
    if (strcmp(line, "!!") == 0 && sh->hist_count > 0) {
        char *h = sh_hist_get(sh, sh->hist_count - 1);
        if (h) return strdup(h);
    }
    if (line[0] == '!' && isdigit(line[1])) {
        int idx = atoi(line + 1) - 1;
        char *h = sh_hist_get(sh, idx);
        if (h) return strdup(h);
    }
    return (char *)0;
}

int main(void) {
    memset(&g_sh, 0, (int)sizeof(sh_t));
    sh_import_env(&g_sh);

    int argc = u_argc();
    int i;
    char *av0 = (argc > 0) ? u_argv(0) : "/bin/sh";
    g_sh.argv0 = strdup(av0 ? av0 : "/bin/sh");

    int mode_c = 0;
    int force_i = 0;
    char *cmd_str = (char *)0;
    int arg_i = 1;

    while (arg_i < argc) {
        char *a = u_argv(arg_i);
        if (strcmp(a, "-c") == 0 && arg_i + 1 < argc) {
            mode_c = 1;
            cmd_str = u_argv(arg_i + 1);
            arg_i += 2;
            break;
        } else if (strcmp(a, "-i") == 0) {
            force_i = 1;
            arg_i++;
        } else {
            break;
        }
    }

    if (mode_c) {
        if (arg_i < argc) {
            free(g_sh.argv0);
            g_sh.argv0 = strdup(u_argv(arg_i));
            arg_i++;
        }
        int rem = argc - arg_i;
        if (rem > 0) {
            char **pa = (char **)malloc(rem + 1);
            for (i = 0; i < rem; i++) pa[i] = u_argv(arg_i + i);
            pa[rem] = (char *)0;
            sh_set_pos_args(&g_sh, rem, pa);
            free(pa);
        }
        int rc = sh_run_string(&g_sh, cmd_str ? cmd_str : "");
        return g_sh.exiting ? g_sh.exit_rc : rc;
    }

    if (!force_i && arg_i < argc) {
        char *script = u_argv(arg_i);
        arg_i++;
        int rem = argc - arg_i;
        char **pa = (rem > 0) ? (char **)malloc(rem + 1) : (char **)0;
        for (i = 0; i < rem; i++) pa[i] = u_argv(arg_i + i);
        if (pa) pa[rem] = (char *)0;
        int rc = sh_run_script(&g_sh, script, rem, pa);
        if (pa) free(pa);
        return g_sh.exiting ? g_sh.exit_rc : rc;
    }

    /* Interactive REPL */
    g_sh.interactive = 1;
    int mfd = open("/etc/motd", O_RDONLY);
    if (mfd >= 0) {
        char mbuf[128];
        int mn;
        while ((mn = read(mfd, mbuf, 128)) > 0) write(STDOUT_FILENO, mbuf, mn);
        close(mfd);
    }
    mstat_t pst;
    if (stat("/etc/profile", &pst) == 0 && pst.type == FT_FILE) {
        sh_run_script(&g_sh, "/etc/profile", -1, (char **)0);
    }

    sbuf_t accum;
    sb_init(&accum);
    int cont = 0;
    char prompt[128];

    while (!g_sh.exiting) {
        sh_reap_jobs(&g_sh, 1);
        if (cont) strncpy(prompt, "> ", 128);
        else sh_print_prompt(&g_sh, prompt, 128);

        int eof = 0;
        char *line = sh_readline(&g_sh, prompt, &eof);
        if (eof) {
            if (cont && accum.len > 0) {
                sh_run_string(&g_sh, accum.data);
            }
            break;
        }
        if (!line) continue;

        if (!cont && line[0] == 0) { free(line); continue; }
        if (!cont) {
            char *bang = expand_bang(&g_sh, line);
            if (bang) {
                dprintf(STDOUT_FILENO, "%s\n", bang);
                free(line);
                line = bang;
            }
        }

        if (accum.len > 0) sb_putc(&accum, '\n');
        sb_puts(&accum, line);
        free(line);

        tokvec_t tv;
        int ls = lex_tokenize(accum.data, &tv, 1);
        if (ls == LEX_INCOMPLETE) { cont = 1; continue; }
        if (ls == LEX_ERROR) {
            accum.len = 0; accum.data[0] = 0; cont = 0;
            g_sh.last_rc = 2;
            continue;
        }

        ast_t *ast = (ast_t *)0;
        int ps = parse_tokens(&tv, &ast, 1);
        tv_free(&tv);
        if (ps == PARSE_INCOMPLETE) { cont = 1; continue; }

        if (accum.len > 0) sh_hist_add(&g_sh, accum.data);
        accum.len = 0; accum.data[0] = 0; cont = 0;

        if (ps == PARSE_ERROR) { g_sh.last_rc = 2; continue; }
        if (ast) {
            sh_eval_ast(&g_sh, ast);
            ast_free(ast);
        }
    }

    sb_free(&accum);
    return g_sh.exit_rc;
}
