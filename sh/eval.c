/* ============================================================================
 * maynix/sh/eval.c — AST evaluator, redirections, pipelines, subshells & jobs
 * ============================================================================ */

#include "sh.h"

typedef struct {
    int saved[3];
    int active;
} fd_save_t;

static void fd_save_stdio(fd_save_t *fs) {
    fs->saved[0] = dup(STDIN_FILENO);
    fs->saved[1] = dup(STDOUT_FILENO);
    fs->saved[2] = dup(STDERR_FILENO);
    fs->active = 1;
}

static void fd_restore_stdio(fd_save_t *fs) {
    if (!fs->active) return;
    int i;
    for (i = 0; i < 3; i++) {
        if (fs->saved[i] >= 0) {
            dup2(fs->saved[i], i);
            close(fs->saved[i]);
            fs->saved[i] = -1;
        }
    }
    fs->active = 0;
}

static int apply_redirs(sh_t *sh, redir_t *r) {
    while (r) {
        if (r->kind == RD_IN) {
            char *p = sh_expand_single(sh, r->target, 1);
            int fd = open(p, O_RDONLY);
            if (fd < 0) { dprintf(STDERR_FILENO, "sh: %s: cannot open for reading\n", p); free(p); return -1; }
            dup2(fd, r->fd);
            close(fd);
            free(p);
        } else if (r->kind == RD_OUT || r->kind == RD_APP || r->kind == RD_BOTH) {
            char *p = sh_expand_single(sh, r->target, 1);
            int fl = O_WRONLY | O_CREAT | ((r->kind == RD_APP) ? O_APPEND : O_TRUNC);
            int fd = open(p, fl);
            if (fd < 0) { dprintf(STDERR_FILENO, "sh: %s: cannot open for writing\n", p); free(p); return -1; }
            dup2(fd, r->fd);
            if (r->kind == RD_BOTH) dup2(fd, STDERR_FILENO);
            close(fd);
            free(p);
        } else if (r->kind == RD_DUP_OUT) {
            char *t = sh_expand_single(sh, r->target, 0);
            if (strcmp(t, "-") == 0) {
                close(r->fd);
            } else {
                int dst = atoi(t);
                dup2(dst, r->fd);
            }
            free(t);
        } else if (r->kind == RD_HEREDOC || r->kind == RD_HERESTR) {
            char *body;
            if (r->kind == RD_HERESTR) {
                char *s = sh_expand_single(sh, r->target, 1);
                sbuf_t sb; sb_init(&sb); sb_puts(&sb, s); sb_putc(&sb, '\n');
                free(s);
                body = sb_take(&sb);
            } else if (r->quoted) {
                body = strdup(r->target ? r->target : "");
            } else {
                body = sh_expand_single(sh, r->target ? r->target : "", 0);
            }
            int pfd[2];
            if (pipe(pfd) < 0) { free(body); return -1; }
            int blen = strlen(body);
            if (blen > 0) write(pfd[1], body, blen);
            close(pfd[1]);
            free(body);
            dup2(pfd[0], r->fd);
            close(pfd[0]);
        }
        r = r->next;
    }
    return 0;
}

static sh_var_t *clone_vars(sh_var_t *src) {
    sh_var_t *head = (sh_var_t *)0, *tail = (sh_var_t *)0;
    while (src) {
        sh_var_t *n = (sh_var_t *)malloc((int)sizeof(sh_var_t));
        n->name = strdup(src->name);
        n->val = strdup(src->val);
        n->exported = src->exported;
        n->scope_depth = src->scope_depth;
        n->next = (sh_var_t *)0;
        if (!head) head = n;
        else tail->next = n;
        tail = n;
        src = src->next;
    }
    return head;
}

static void free_vars(sh_var_t *v) {
    while (v) {
        sh_var_t *nx = v->next;
        free(v->name);
        free(v->val);
        free(v);
        v = nx;
    }
}

static int is_shebang_script(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    char hdr[2];
    int n = read(fd, hdr, 2);
    close(fd);
    return (n == 2 && hdr[0] == '#' && hdr[1] == '!');
}

static int eval_pipeline(sh_t *sh, ast_t *node) {
    ast_t *stages[32];
    int ns = 0;
    ast_t *cur = node;
    while (cur && cur->kind == ND_PIPE && ns < 31) {
        stages[ns++] = cur->right;
        cur = cur->left;
    }
    if (cur) stages[ns++] = cur;

    /* Reverse into execution order (left -> right) */
    int i, j;
    for (i = 0, j = ns - 1; i < j; i++, j--) {
        ast_t *t = stages[i]; stages[i] = stages[j]; stages[j] = t;
    }

    int prev_rfd = -1;
    int rc = 0;
    for (i = 0; i < ns; i++) {
        int has_next = (i + 1 < ns);
        int pfd[2];
        pfd[0] = -1; pfd[1] = -1;
        if (has_next) {
            if (pipe(pfd) < 0) {
                dprintf(STDERR_FILENO, "sh: pipe failed\n");
                if (prev_rfd >= 0) close(prev_rfd);
                return 1;
            }
        }
        fd_save_t fs;
        fd_save_stdio(&fs);
        if (prev_rfd >= 0) dup2(prev_rfd, STDIN_FILENO);
        if (pfd[1] >= 0)   dup2(pfd[1], STDOUT_FILENO);
        if (prev_rfd >= 0) close(prev_rfd);
        if (pfd[1] >= 0)   close(pfd[1]);
        rc = sh_eval_ast(sh, stages[i]);
        fd_restore_stdio(&fs);
        prev_rfd = pfd[0];
    }
    if (prev_rfd >= 0) close(prev_rfd);
    return rc;
}

static int eval_cmd(sh_t *sh, ast_t *node, int in_bg) {
    /* Expand command arguments */
    strvec_t argv;
    sh_expand_words(sh, node->args, node->nargs, &argv);

    /* Alias expansion on word 0 */
    if (argv.len > 0 && sh->alias_depth < 8) {
        sh_alias_t *al = sh_alias_find(sh, argv.items[0]);
        if (al) {
            sbuf_t cmd; sb_init(&cmd);
            sb_puts(&cmd, al->val);
            int i;
            for (i = 1; i < argv.len; i++) {
                sb_putc(&cmd, ' ');
                sb_putc(&cmd, '\'');
                const char *s = argv.items[i];
                int k = 0;
                while (s[k]) {
                    if (s[k] == '\'') sb_puts(&cmd, "'\\''");
                    else sb_putc(&cmd, s[k]);
                    k++;
                }
                sb_putc(&cmd, '\'');
            }
            sv_free(&argv);
            char *cs = sb_take(&cmd);
            sh->alias_depth++;
            fd_save_t fs;
            fd_save_stdio(&fs);
            int rc = 0;
            if (apply_redirs(sh, node->redirs) == 0) rc = sh_run_string(sh, cs);
            else rc = 1;
            fd_restore_stdio(&fs);
            sh->alias_depth--;
            free(cs);
            return rc;
        }
    }

    /* Assignment-only command: persist in shell */
    if (argv.len == 0) {
        int i;
        for (i = 0; i < node->nassigns; i++) {
            const char *a = node->assigns[i];
            int eq = strchr(a, '=');
            if (eq > 0) {
                char *k = strndup(a, eq);
                char *v = sh_expand_single(sh, a + eq + 1, 1);
                sh_var_set(sh, k, v, -1);
                free(k); free(v);
            }
        }
        if (node->redirs) {
            fd_save_t fs;
            fd_save_stdio(&fs);
            int rc = (apply_redirs(sh, node->redirs) == 0) ? 0 : 1;
            fd_restore_stdio(&fs);
            sv_free(&argv);
            return rc;
        }
        sv_free(&argv);
        return sh->last_rc;
    }

    /* Trace mode (-x) */
    if (sh->opt_xtrace) {
        int i;
        dprintf(STDERR_FILENO, "+");
        for (i = 0; i < argv.len; i++) dprintf(STDERR_FILENO, " %s", argv.items[i]);
        dprintf(STDERR_FILENO, "\n");
    }

    /* Apply temporary prefix assignments for this command */
    sh_var_t *saved_vars = (sh_var_t *)0;
    if (node->nassigns > 0) {
        saved_vars = clone_vars(sh->vars);
        int i;
        for (i = 0; i < node->nassigns; i++) {
            const char *a = node->assigns[i];
            int eq = strchr(a, '=');
            if (eq > 0) {
                char *k = strndup(a, eq);
                char *v = sh_expand_single(sh, a + eq + 1, 1);
                sh_var_set(sh, k, v, 1);
                free(k); free(v);
            }
        }
    }

    fd_save_t fs;
    fd_save_stdio(&fs);
    int rc = 0;
    if (apply_redirs(sh, node->redirs) < 0) {
        rc = 1;
        goto cleanup;
    }

    const char *cmd = argv.items[0];
    if (sh_is_builtin(cmd)) {
        rc = sh_run_builtin(sh, argv.len, argv.items);
        goto cleanup;
    }

    sh_func_t *fn = sh_func_find(sh, cmd);
    if (fn) {
        int old_argc = sh->pos_argc;
        char **old_argv = sh->pos_argv;
        char *old_argv0 = sh->argv0;
        sh_scope_push(sh);
        sh->argv0 = strdup(cmd);
        sh_set_pos_args(sh, argv.len - 1, argv.items + 1);
        rc = sh_eval_ast(sh, fn->body);
        if (sh->returning) {
            rc = sh->ret_rc;
            sh->returning = 0;
        }
        sh_scope_pop(sh);
        if (sh->argv0) free(sh->argv0);
        int i;
        for (i = 0; i < sh->pos_argc; i++) if (sh->pos_argv[i]) free(sh->pos_argv[i]);
        if (sh->pos_argv) free(sh->pos_argv);
        sh->argv0 = old_argv0;
        sh->pos_argc = old_argc;
        sh->pos_argv = old_argv;
        goto cleanup;
    }

    /* Resolve external binary or #! script */
    char *resolved = sh_find_in_path(sh, cmd);
    if (!resolved) {
        dprintf(STDERR_FILENO, "sh: command not found: %s\n", cmd);
        rc = 127;
        goto cleanup;
    }

    mstat_t st;
    if (stat(resolved, &st) == 0 && st.type == FT_FILE && is_shebang_script(resolved)) {
        rc = sh_run_script(sh, resolved, argv.len - 1, argv.items + 1);
        free(resolved);
        goto cleanup;
    }

    int pid = spawn(resolved, argv.items, in_bg ? SPAWN_BG : SPAWN_FG);
    free(resolved);
    if (pid < 0) {
        dprintf(STDERR_FILENO, "sh: %s: %s\n", cmd, strerror(pid));
        rc = (pid == -ENOENT) ? 127 : 126;
        goto cleanup;
    }
    if (in_bg) {
        sh->last_bg_pid = pid;
        int jid = sh_job_add(sh, pid, cmd);
        printf("[%d] %d\n", jid, pid);
        rc = 0;
    } else {
        int status = 0;
        waitpid(pid, &status, 0);
        rc = WIFSIGNALED(status) ? (128 + WTERMSIG(status)) : WEXITSTATUS(status);
    }

cleanup:
    fd_restore_stdio(&fs);
    if (saved_vars) {
        free_vars(sh->vars);
        sh->vars = saved_vars;
        sh_var_export_all(sh);
    }
    sv_free(&argv);
    return rc;
}

static int eval_subshell(sh_t *sh, ast_t *node) {
    sh_var_t *saved_vars = clone_vars(sh->vars);
    char old_cwd[128];
    old_cwd[0] = 0;
    getcwd(old_cwd, 128);
    int sv_ex = sh->exiting, sv_erc = sh->exit_rc;
    int sv_ret = sh->returning, sv_rrc = sh->ret_rc;
    int sv_e = sh->opt_errexit, sv_x = sh->opt_xtrace;

    sh->exiting = 0;
    sh->returning = 0;

    fd_save_t fs;
    fd_save_stdio(&fs);
    int rc = 0;
    if (apply_redirs(sh, node->redirs) == 0) {
        rc = sh_eval_ast(sh, node->left);
        if (sh->exiting) rc = sh->exit_rc;
    } else {
        rc = 1;
    }
    fd_restore_stdio(&fs);

    if (old_cwd[0]) chdir(old_cwd);
    free_vars(sh->vars);
    sh->vars = saved_vars;
    sh_var_export_all(sh);
    sh->exiting = sv_ex; sh->exit_rc = sv_erc;
    sh->returning = sv_ret; sh->ret_rc = sv_rrc;
    sh->opt_errexit = sv_e; sh->opt_xtrace = sv_x;
    return rc;
}

int sh_eval_ast(sh_t *sh, ast_t *node) {
    if (!node) return sh->last_rc;
    if (sh->exiting || sh->returning || sh->break_n > 0 || sh->continue_n > 0) return sh->last_rc;

    int rc = 0;
    switch (node->kind) {
        case ND_CMD:
            rc = eval_cmd(sh, node, 0);
            sh->last_rc = rc;
            return rc;

        case ND_BG:
            if (node->left && node->left->kind == ND_CMD) {
                rc = eval_cmd(sh, node->left, 1);
            } else {
                rc = sh_eval_ast(sh, node->left);
            }
            sh->last_rc = rc;
            return rc;

        case ND_PIPE:
            rc = eval_pipeline(sh, node);
            sh->last_rc = rc;
            return rc;

        case ND_NOT: {
            int sv_e = sh->opt_errexit;
            sh->opt_errexit = 0;
            rc = sh_eval_ast(sh, node->left);
            sh->opt_errexit = sv_e;
            rc = (rc == 0) ? 1 : 0;
            sh->last_rc = rc;
            return rc;
        }

        case ND_AND: {
            int sv_e = sh->opt_errexit;
            sh->opt_errexit = 0;
            rc = sh_eval_ast(sh, node->left);
            sh->opt_errexit = sv_e;
            if (rc == 0 && !sh->exiting && !sh->returning && !sh->break_n && !sh->continue_n) {
                rc = sh_eval_ast(sh, node->right);
            }
            sh->last_rc = rc;
            return rc;
        }

        case ND_OR: {
            int sv_e = sh->opt_errexit;
            sh->opt_errexit = 0;
            rc = sh_eval_ast(sh, node->left);
            sh->opt_errexit = sv_e;
            if (rc != 0 && !sh->exiting && !sh->returning && !sh->break_n && !sh->continue_n) {
                rc = sh_eval_ast(sh, node->right);
            }
            sh->last_rc = rc;
            return rc;
        }

        case ND_SEMI:
            rc = sh_eval_ast(sh, node->left);
            if (sh->opt_errexit && rc != 0 && node->left->kind != ND_IF &&
                node->left->kind != ND_WHILE && node->left->kind != ND_UNTIL) {
                sh->exiting = 1;
                sh->exit_rc = rc;
                return rc;
            }
            if (!sh->exiting && !sh->returning && !sh->break_n && !sh->continue_n) {
                rc = sh_eval_ast(sh, node->right);
            }
            sh->last_rc = rc;
            return rc;

        case ND_GROUP: {
            fd_save_t fs;
            fd_save_stdio(&fs);
            if (apply_redirs(sh, node->redirs) == 0) rc = sh_eval_ast(sh, node->left);
            else rc = 1;
            fd_restore_stdio(&fs);
            sh->last_rc = rc;
            return rc;
        }

        case ND_SUBSHELL:
            rc = eval_subshell(sh, node);
            sh->last_rc = rc;
            return rc;

        case ND_IF: {
            fd_save_t fs;
            fd_save_stdio(&fs);
            if (apply_redirs(sh, node->redirs) < 0) { fd_restore_stdio(&fs); return 1; }
            int sv_e = sh->opt_errexit;
            sh->opt_errexit = 0;
            int cr = sh_eval_ast(sh, node->cond);
            sh->opt_errexit = sv_e;
            if (cr == 0) rc = sh_eval_ast(sh, node->then_b);
            else if (node->else_b) rc = sh_eval_ast(sh, node->else_b);
            else rc = 0;
            fd_restore_stdio(&fs);
            sh->last_rc = rc;
            return rc;
        }

        case ND_WHILE:
        case ND_UNTIL: {
            fd_save_t fs;
            fd_save_stdio(&fs);
            if (apply_redirs(sh, node->redirs) < 0) { fd_restore_stdio(&fs); return 1; }
            sh->loop_depth++;
            for (;;) {
                int sv_e = sh->opt_errexit;
                sh->opt_errexit = 0;
                int cr = sh_eval_ast(sh, node->cond);
                sh->opt_errexit = sv_e;
                if (sh->exiting || sh->returning) break;
                int go = (node->kind == ND_WHILE) ? (cr == 0) : (cr != 0);
                if (!go) break;
                rc = sh_eval_ast(sh, node->body);
                if (sh->exiting || sh->returning) break;
                if (sh->break_n > 0) { sh->break_n--; break; }
                if (sh->continue_n > 0) { sh->continue_n--; continue; }
            }
            sh->loop_depth--;
            fd_restore_stdio(&fs);
            sh->last_rc = rc;
            return rc;
        }

        case ND_FOR: {
            fd_save_t fs;
            fd_save_stdio(&fs);
            if (apply_redirs(sh, node->redirs) < 0) { fd_restore_stdio(&fs); return 1; }
            strvec_t items;
            if (node->nfor_words < 0) {
                sv_init(&items);
                int i;
                for (i = 0; i < sh->pos_argc; i++) sv_push_dup(&items, sh->pos_argv[i]);
            } else {
                sh_expand_words(sh, node->for_words, node->nfor_words, &items);
            }
            sh->loop_depth++;
            int i;
            for (i = 0; i < items.len; i++) {
                sh_var_set(sh, node->for_var, items.items[i], -1);
                rc = sh_eval_ast(sh, node->body);
                if (sh->exiting || sh->returning) break;
                if (sh->break_n > 0) { sh->break_n--; break; }
                if (sh->continue_n > 0) { sh->continue_n--; continue; }
            }
            sh->loop_depth--;
            sv_free(&items);
            fd_restore_stdio(&fs);
            sh->last_rc = rc;
            return rc;
        }

        case ND_CASE: {
            fd_save_t fs;
            fd_save_stdio(&fs);
            if (apply_redirs(sh, node->redirs) < 0) { fd_restore_stdio(&fs); return 1; }
            char *word = sh_expand_single(sh, node->case_word, 1);
            case_item_t *ci = node->cases;
            int matched = 0;
            while (ci && !matched) {
                int pi;
                for (pi = 0; pi < ci->npats; pi++) {
                    char *pat = sh_expand_pattern(sh, ci->pats[pi]);
                    int m = fnmatch(pat, word, 0);
                    free(pat);
                    if (m == 0) {
                        rc = sh_eval_ast(sh, ci->body);
                        matched = 1;
                        break;
                    }
                }
                ci = ci->next;
            }
            free(word);
            fd_restore_stdio(&fs);
            sh->last_rc = rc;
            return rc;
        }

        case ND_FUNC:
            sh_func_set(sh, node->func_name, node->body);
            sh->last_rc = 0;
            return 0;

        default:
            return 0;
    }
}

int sh_run_string(sh_t *sh, const char *src) {
    if (!src || !src[0]) return sh->last_rc;
    if (sh->eval_depth > 16) {
        dprintf(STDERR_FILENO, "sh: maximum recursion depth exceeded\n");
        return 1;
    }
    tokvec_t tv;
    int ls = lex_tokenize(src, &tv, 0);
    if (ls != LEX_OK) return 2;
    ast_t *ast = (ast_t *)0;
    int ps = parse_tokens(&tv, &ast, 0);
    tv_free(&tv);
    if (ps != PARSE_OK) return 2;
    sh->eval_depth++;
    int rc = sh_eval_ast(sh, ast);
    sh->eval_depth--;
    ast_free(ast);
    return rc;
}

int sh_run_script(sh_t *sh, const char *path, int argc, char **argv) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        dprintf(STDERR_FILENO, "sh: %s: cannot open\n", path);
        return 127;
    }
    sbuf_t src;
    sb_init(&src);
    char chunk[128];
    for (;;) {
        int n = read(fd, chunk, 128);
        if (n <= 0) break;
        sb_putn(&src, chunk, n);
    }
    close(fd);
    char *text = sb_take(&src);

    int old_argc = sh->pos_argc;
    char **old_argv = sh->pos_argv;
    char *old_argv0 = sh->argv0;
    if (argc >= 0) {
        sh->argv0 = strdup(path);
        sh_set_pos_args(sh, argc, argv);
    }
    int rc = sh_run_string(sh, text);
    free(text);
    if (argc >= 0) {
        if (sh->argv0) free(sh->argv0);
        int i;
        for (i = 0; i < sh->pos_argc; i++) if (sh->pos_argv[i]) free(sh->pos_argv[i]);
        if (sh->pos_argv) free(sh->pos_argv);
        sh->argv0 = old_argv0;
        sh->pos_argc = old_argc;
        sh->pos_argv = old_argv;
    }
    return rc;
}
