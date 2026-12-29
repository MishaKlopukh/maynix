/* ============================================================================
 * MAYNIX make (/bin/make, user/make.c)
 *   POSIX-style make utility for MAYNIX using include/libc/* syscalls.
 *   Supports:
 *     - -f <makefile>, -C <dir>, -n (dry-run), -B (always-make), -s (silent), -k
 *     - VAR=VAL CLI overrides, = / := / ?= / += assignments
 *     - $(VAR), ${VAR}, $$, $@, $<, $^, $*
 *     - Explicit rules, pattern rules (%.ext: %.src), .PHONY, @ and - prefixes
 *     - Line continuations (\) and # comments
 * ============================================================================ */

#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <ctype.h>

static char *my_strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return c == '\0' ? (char *)s : NULL;
}
#define strchr my_strchr

#define MAX_VARS      32
#define MAX_RULES     32
#define MAX_DEPS      16
#define MAX_CMDS      16
#define MAX_LINE      256
#define MAX_NAME      64
#define MAX_VAL       256

typedef struct {
    char name[MAX_NAME];
    char val[MAX_VAL];
    int  from_cli;
} make_var_t;

typedef struct {
    char target[MAX_NAME];
    char deps[MAX_DEPS][MAX_NAME];
    int  ndeps;
    char cmds[MAX_CMDS][MAX_LINE];
    int  ncmds;
    int  is_phony;
    int  is_pattern;
    int  state; /* 0=unvisited, 1=visiting, 2=done */
    int  rebuilt;
} make_rule_t;

static make_var_t  *g_vars = NULL;
static int         g_nvars = 0;

static make_rule_t *g_rules = NULL;
static int         g_nrules = 0;

static char        g_default_target[MAX_NAME];
static int         g_opt_dry_run = 0;
static int         g_opt_always  = 0;
static int         g_opt_silent  = 0;
static int         g_opt_keep    = 0;

static char *skip_ws(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void rtrim(char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\n' || s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
}

static int file_exists(const char *path) {
    mstat_t st;
    return stat(path, &st) == 0;
}

static make_var_t *find_var(const char *name) {
    for (int i = 0; i < g_nvars; i++) {
        if (strcmp(g_vars[i].name, name) == 0) return &g_vars[i];
    }
    return NULL;
}

static void set_var(const char *name, const char *val, int from_cli, int append) {
    make_var_t *v = find_var(name);
    if (v) {
        if (v->from_cli && !from_cli) return;
        if (append && v->val[0] != '\0') {
            int cur = (int)strlen(v->val);
            if (cur + 1 + (int)strlen(val) < MAX_VAL) {
                v->val[cur] = ' ';
                strcpy(v->val + cur + 1, val);
            }
        } else {
            strncpy(v->val, val, MAX_VAL - 1);
            v->val[MAX_VAL - 1] = '\0';
        }
        if (from_cli) v->from_cli = 1;
        return;
    }
    if (g_nvars >= MAX_VARS) return;
    v = &g_vars[g_nvars++];
    strncpy(v->name, name, MAX_NAME - 1);
    v->name[MAX_NAME - 1] = '\0';
    strncpy(v->val, val, MAX_VAL - 1);
    v->val[MAX_VAL - 1] = '\0';
    v->from_cli = from_cli;
}

static void expand_str(const char *src, char *dst, int cap,
                       const char *at, const char *lt,
                       const char *hat, const char *star) {
    int di = 0;
    for (int si = 0; src[si] != '\0' && di < cap - 1; ) {
        if (src[si] != '$') {
            dst[di++] = src[si++];
            continue;
        }
        si++;
        if (src[si] == '\0') break;
        if (src[si] == '$') {
            dst[di++] = '$';
            si++;
            continue;
        }
        const char *rep = NULL;
        char vname[MAX_NAME];
        if (src[si] == '@') {
            rep = at ? at : "";
            si++;
        } else if (src[si] == '<') {
            rep = lt ? lt : "";
            si++;
        } else if (src[si] == '^') {
            rep = hat ? hat : "";
            si++;
        } else if (src[si] == '*') {
            rep = star ? star : "";
            si++;
        } else if (src[si] == '(' || src[si] == '{') {
            char close = (src[si] == '(') ? ')' : '}';
            si++;
            int vi = 0;
            while (src[si] != '\0' && src[si] != close && vi < MAX_NAME - 1) {
                vname[vi++] = src[si++];
            }
            vname[vi] = '\0';
            if (src[si] == close) si++;
            if (strcmp(vname, "@") == 0) rep = at ? at : "";
            else if (strcmp(vname, "<") == 0) rep = lt ? lt : "";
            else if (strcmp(vname, "^") == 0) rep = hat ? hat : "";
            else if (strcmp(vname, "*") == 0) rep = star ? star : "";
            else {
                make_var_t *v = find_var(vname);
                rep = v ? v->val : "";
            }
        } else {
            vname[0] = src[si++];
            vname[1] = '\0';
            make_var_t *v = find_var(vname);
            rep = v ? v->val : "";
        }
        if (rep) {
            char exp_rep[MAX_VAL];
            /* Recursively expand if it's a variable value (not already expanded) */
            if (strchr(rep, '$') != NULL && rep != at && rep != lt && rep != hat && rep != star) {
                expand_str(rep, exp_rep, sizeof(exp_rep), at, lt, hat, star);
                rep = exp_rep;
            }
            int rlen = (int)strlen(rep);
            for (int k = 0; k < rlen && di < cap - 1; k++) {
                dst[di++] = rep[k];
            }
        }
    }
    dst[di] = '\0';
}

static make_rule_t *find_rule(const char *target) {
    for (int i = 0; i < g_nrules; i++) {
        if (!g_rules[i].is_pattern && strcmp(g_rules[i].target, target) == 0) {
            return &g_rules[i];
        }
    }
    return NULL;
}

static make_rule_t *get_or_create_rule(const char *target, int is_pattern) {
    for (int i = 0; i < g_nrules; i++) {
        if (g_rules[i].is_pattern == is_pattern && strcmp(g_rules[i].target, target) == 0) {
            return &g_rules[i];
        }
    }
    if (g_nrules >= MAX_RULES) return NULL;
    make_rule_t *r = &g_rules[g_nrules++];
    memset(r, 0, sizeof(*r));
    strncpy(r->target, target, MAX_NAME - 1);
    r->is_pattern = is_pattern;
    return r;
}

static void add_dep(make_rule_t *r, const char *dep) {
    for (int i = 0; i < r->ndeps; i++) {
        if (strcmp(r->deps[i], dep) == 0) return;
    }
    if (r->ndeps < MAX_DEPS) {
        strncpy(r->deps[r->ndeps++], dep, MAX_NAME - 1);
    }
}

static void add_cmd(make_rule_t *r, const char *cmd) {
    if (r->ncmds < MAX_CMDS) {
        strncpy(r->cmds[r->ncmds++], cmd, MAX_LINE - 1);
    }
}

static void strip_comment(char *s) {
    int in_sq = 0, in_dq = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] == '\'' && !in_dq) in_sq = !in_sq;
        else if (s[i] == '"' && !in_sq) in_dq = !in_dq;
        else if (s[i] == '#' && !in_sq && !in_dq) {
            s[i] = '\0';
            break;
        }
    }
}

typedef struct {
    int  fd;
    char buf[512];
    int  pos;
    int  len;
} fd_reader_t;

static int fd_getc(fd_reader_t *r) {
    if (r->pos >= r->len) {
        r->len = read(r->fd, r->buf, sizeof(r->buf));
        r->pos = 0;
        if (r->len <= 0) return -1;
    }
    return (unsigned char)r->buf[r->pos++];
}

static int fd_gets(fd_reader_t *r, char *out, int cap) {
    int i = 0;
    while (i < cap - 1) {
        int c = fd_getc(r);
        if (c < 0) break;
        out[i++] = (char)c;
        if (c == '\n') break;
    }
    out[i] = '\0';
    return i > 0;
}

static int read_logical_line(fd_reader_t *r, char *buf, int cap) {
    int len = 0;
    char raw[MAX_LINE];
    while (fd_gets(r, raw, sizeof(raw))) {
        int rlen = (int)strlen(raw);
        while (rlen > 0 && (raw[rlen - 1] == '\n' || raw[rlen - 1] == '\r')) {
            raw[--rlen] = '\0';
        }
        int cont = 0;
        if (rlen > 0 && raw[rlen - 1] == '\\') {
            cont = 1;
            raw[--rlen] = '\0';
        }
        if (len + rlen + 2 < cap) {
            if (len > 0) buf[len++] = ' ';
            strcpy(buf + len, raw);
            len += rlen;
        }
        if (!cont) return 1;
    }
    return len > 0 ? 1 : 0;
}

static int parse_makefile(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;

    fd_reader_t rdr;
    rdr.fd = fd;
    rdr.pos = 0;
    rdr.len = 0;

    char line[MAX_LINE];
    make_rule_t *cur_rules[8];
    int ncur = 0;

    while (read_logical_line(&rdr, line, sizeof(line))) {
        if (line[0] == '\t') {
            char *cmd = skip_ws(line + 1);
            rtrim(cmd);
            if (cmd[0] != '\0' && ncur > 0) {
                for (int i = 0; i < ncur; i++) {
                    add_cmd(cur_rules[i], cmd);
                }
            }
            continue;
        }

        strip_comment(line);
        rtrim(line);
        char *p = skip_ws(line);
        if (*p == '\0') continue;

        ncur = 0;

        /* Check for variable assignment before rule colon */
        char *eq = strchr(p, '=');
        char *colon = strchr(p, ':');
        if (eq && (!colon || eq < colon || (colon == eq + 1))) {
            int is_imm = 0, is_cond = 0, is_app = 0;
            char *name_end = eq;
            if (eq > p && *(eq - 1) == ':') { is_imm = 1; name_end = eq - 1; }
            else if (eq > p && *(eq - 1) == '?') { is_cond = 1; name_end = eq - 1; }
            else if (eq > p && *(eq - 1) == '+') { is_app = 1; name_end = eq - 1; }

            char vname[MAX_NAME];
            int nlen = (int)(name_end - p);
            if (nlen >= MAX_NAME) nlen = MAX_NAME - 1;
            memcpy(vname, p, nlen);
            vname[nlen] = '\0';
            rtrim(vname);

            char *vval = skip_ws(eq + 1);
            if (is_cond && find_var(vname) != NULL) continue;
            if (is_imm) {
                char exp[MAX_VAL];
                expand_str(vval, exp, sizeof(exp), NULL, NULL, NULL, NULL);
                set_var(vname, exp, 0, 0);
            } else {
                set_var(vname, vval, 0, is_app);
            }
            continue;
        }

        if (!colon) {
            printf("make: syntax error: %s\n", p);
            close(fd);
            return -1;
        }

        *colon = '\0';
        char *lhs_raw = p;
        char *rhs_raw = colon + 1;

        char *inline_cmd = strchr(rhs_raw, ';');
        if (inline_cmd) {
            *inline_cmd = '\0';
            inline_cmd = skip_ws(inline_cmd + 1);
        }

        char lhs_exp[MAX_VAL];
        char rhs_exp[MAX_VAL];
        expand_str(lhs_raw, lhs_exp, sizeof(lhs_exp), NULL, NULL, NULL, NULL);
        expand_str(rhs_raw, rhs_exp, sizeof(rhs_exp), NULL, NULL, NULL, NULL);

        /* Handle .PHONY */
        char *ltok = skip_ws(lhs_exp);
        if (strcmp(ltok, ".PHONY") == 0) {
            char *rp = skip_ws(rhs_exp);
            while (*rp) {
                char *sp = rp;
                while (*sp && *sp != ' ' && *sp != '\t') sp++;
                if (*sp) *sp++ = '\0';
                make_rule_t *pr = get_or_create_rule(rp, 0);
                if (pr) pr->is_phony = 1;
                rp = skip_ws(sp);
            }
            continue;
        }

        /* Parse targets on LHS */
        char *tp = skip_ws(lhs_exp);
        while (*tp && ncur < 8) {
            char *sp = tp;
            while (*sp && *sp != ' ' && *sp != '\t') sp++;
            if (*sp) *sp++ = '\0';
            int is_pat = (strchr(tp, '%') != NULL);
            make_rule_t *r = get_or_create_rule(tp, is_pat);
            if (r) {
                cur_rules[ncur++] = r;
                if (g_default_target[0] == '\0' && !is_pat && tp[0] != '.') {
                    strncpy(g_default_target, tp, MAX_NAME - 1);
                }
            }
            tp = skip_ws(sp);
        }

        /* Parse prerequisites on RHS */
        char *dp = skip_ws(rhs_exp);
        while (*dp) {
            char *sp = dp;
            while (*sp && *sp != ' ' && *sp != '\t') sp++;
            if (*sp) *sp++ = '\0';
            for (int i = 0; i < ncur; i++) {
                add_dep(cur_rules[i], dp);
            }
            dp = skip_ws(sp);
        }

        if (inline_cmd && inline_cmd[0] != '\0') {
            for (int i = 0; i < ncur; i++) {
                add_cmd(cur_rules[i], inline_cmd);
            }
        }
    }

    close(fd);
    return 0;
}

static int match_pattern(const char *pat, const char *target, char *stem, int stem_cap) {
    const char *pct = strchr(pat, '%');
    if (!pct) return 0;
    int pre_len = (int)(pct - pat);
    const char *suf = pct + 1;
    int suf_len = (int)strlen(suf);
    int tlen = (int)strlen(target);
    if (tlen < pre_len + suf_len) return 0;
    if (strncmp(target, pat, pre_len) != 0) return 0;
    if (strcmp(target + tlen - suf_len, suf) != 0) return 0;
    int slen = tlen - pre_len - suf_len;
    if (slen >= stem_cap) slen = stem_cap - 1;
    memcpy(stem, target + pre_len, slen);
    stem[slen] = '\0';
    return 1;
}

static void subst_pattern(const char *pat, const char *stem, char *out, int cap) {
    const char *pct = strchr(pat, '%');
    if (!pct) {
        strncpy(out, pat, cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    int pre_len = (int)(pct - pat);
    int slen = (int)strlen(stem);
    int suf_len = (int)strlen(pct + 1);
    int pos = 0;
    for (int i = 0; i < pre_len && pos < cap - 1; i++) out[pos++] = pat[i];
    for (int i = 0; i < slen && pos < cap - 1; i++) out[pos++] = stem[i];
    for (int i = 0; i < suf_len && pos < cap - 1; i++) out[pos++] = pct[1 + i];
    out[pos] = '\0';
}

static int run_shell_cmd(const char *cmd) {
    char *argv[4];
    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = (char *)cmd;
    argv[3] = NULL;
    int pid = spawn("/bin/sh", argv, SPAWN_FG);
    if (pid < 0) {
        printf("make: failed to spawn /bin/sh\n");
        return 1;
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}

static int build_target(const char *target, int *did_rebuild) {
    make_rule_t *r = find_rule(target);
    char stem[MAX_NAME];
    stem[0] = '\0';

    if (!r) {
        /* Try pattern rules */
        for (int i = 0; i < g_nrules; i++) {
            if (g_rules[i].is_pattern && match_pattern(g_rules[i].target, target, stem, sizeof(stem))) {
                r = &g_rules[i];
                break;
            }
        }
    }

    if (!r) {
        if (file_exists(target)) {
            *did_rebuild = 0;
            return 0;
        }
        printf("make: *** No rule to make target '%s'.  Stop.\n", target);
        return 1;
    }

    if (!r->is_pattern) {
        if (r->state == 1) {
            printf("make: Circular %s <- %s dependency dropped.\n", target, target);
            return 0;
        }
        if (r->state == 2) {
            *did_rebuild = r->rebuilt;
            return 0;
        }
        r->state = 1;
    }

    int any_dep_rebuilt = 0;
    int err = 0;
    char hat[MAX_VAL];
    char first_dep[MAX_NAME];
    hat[0] = '\0';
    first_dep[0] = '\0';

    for (int i = 0; i < r->ndeps; i++) {
        char dep_name[MAX_NAME];
        if (r->is_pattern && strchr(r->deps[i], '%') != NULL) {
            subst_pattern(r->deps[i], stem, dep_name, sizeof(dep_name));
        } else {
            strncpy(dep_name, r->deps[i], MAX_NAME - 1);
            dep_name[MAX_NAME - 1] = '\0';
        }
        if (i == 0) strcpy(first_dep, dep_name);
        if (hat[0] != '\0') strcat(hat, " ");
        if (strlen(hat) + strlen(dep_name) + 2 < MAX_VAL) strcat(hat, dep_name);

        int dep_rebuilt = 0;
        int rc = build_target(dep_name, &dep_rebuilt);
        if (rc != 0) {
            err = rc;
            if (!g_opt_keep) {
                if (!r->is_pattern) r->state = 2;
                return err;
            }
        }
        if (dep_rebuilt) any_dep_rebuilt = 1;
    }

    if (err != 0) {
        if (!r->is_pattern) r->state = 2;
        return err;
    }

    int need_build = g_opt_always || r->is_phony || !file_exists(target) || any_dep_rebuilt;

    if (need_build && r->ncmds > 0) {
        for (int i = 0; i < r->ncmds; i++) {
            char exp[MAX_LINE];
            expand_str(r->cmds[i], exp, sizeof(exp), target, first_dep, hat, stem);
            char *cmd = exp;
            int silent = g_opt_silent;
            int ignore_err = 0;
            while (*cmd == '@' || *cmd == '-') {
                if (*cmd == '@') silent = 1;
                if (*cmd == '-') ignore_err = 1;
                cmd++;
            }
            cmd = skip_ws(cmd);
            if (*cmd == '\0') continue;

            if (!silent || g_opt_dry_run) {
                printf("%s\n", cmd);
            }
            if (!g_opt_dry_run) {
                int rc = run_shell_cmd(cmd);
                if (rc != 0 && !ignore_err) {
                    printf("make: *** [%s] Error %d\n", target, rc);
                    if (!r->is_pattern) r->state = 2;
                    return rc;
                }
            }
        }
        *did_rebuild = 1;
        if (!r->is_pattern) r->rebuilt = 1;
    } else if (need_build && r->is_phony) {
        *did_rebuild = 1;
        if (!r->is_pattern) r->rebuilt = 1;
    } else {
        *did_rebuild = any_dep_rebuilt;
    }

    if (!r->is_pattern) r->state = 2;
    return 0;
}

static void print_usage(void) {
    printf("Usage: make [options] [VAR=VAL ...] [target ...]\n");
    printf("  -f <file>   Use <file> as makefile\n");
    printf("  -C <dir>    Change to <dir> before reading makefile\n");
    printf("  -n          Dry-run (print commands without executing)\n");
    printf("  -B          Unconditionally make all targets\n");
    printf("  -s          Silent mode (do not echo commands)\n");
    printf("  -k          Keep going on errors\n");
    printf("  -h          Show this help\n");
}

int main(int argc, char **argv) {
    g_vars = (make_var_t *)malloc(sizeof(make_var_t) * MAX_VARS);
    g_rules = (make_rule_t *)malloc(sizeof(make_rule_t) * MAX_RULES);
    if (!g_vars || !g_rules) {
        printf("make: out of memory\n");
        return 1;
    }
    memset(g_vars, 0, sizeof(make_var_t) * MAX_VARS);
    memset(g_rules, 0, sizeof(make_rule_t) * MAX_RULES);

    const char *makefile = NULL;
    const char *chdir_to = NULL;
    char *targets[16];
    int ntargets = 0;

    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            print_usage();
            return 0;
        } else if (strcmp(a, "-n") == 0) {
            g_opt_dry_run = 1;
        } else if (strcmp(a, "-B") == 0) {
            g_opt_always = 1;
        } else if (strcmp(a, "-s") == 0) {
            g_opt_silent = 1;
        } else if (strcmp(a, "-k") == 0) {
            g_opt_keep = 1;
        } else if (strcmp(a, "-f") == 0 && i + 1 < argc) {
            makefile = argv[++i];
        } else if (strcmp(a, "-C") == 0 && i + 1 < argc) {
            chdir_to = argv[++i];
        } else if (strchr(a, '=') != NULL && a[0] != '-') {
            char *eq = strchr(a, '=');
            char vname[MAX_NAME];
            int nlen = (int)(eq - a);
            if (nlen >= MAX_NAME) nlen = MAX_NAME - 1;
            memcpy(vname, a, nlen);
            vname[nlen] = '\0';
            set_var(vname, eq + 1, 1, 0);
        } else if (a[0] == '-') {
            printf("make: unknown option '%s'\n", a);
            return 2;
        } else if (ntargets < 16) {
            targets[ntargets++] = a;
        }
    }

    if (chdir_to) {
        if (chdir(chdir_to) != 0) {
            printf("make: *** %s: No such directory.  Stop.\n", chdir_to);
            return 2;
        }
    }

    if (makefile) {
        if (parse_makefile(makefile) != 0) {
            printf("make: *** %s: No such file.  Stop.\n", makefile);
            return 2;
        }
    } else {
        if (parse_makefile("Makefile") != 0 && parse_makefile("makefile") != 0) {
            printf("make: *** No targets specified and no makefile found.  Stop.\n");
            return 2;
        }
    }

    if (ntargets == 0) {
        if (g_default_target[0] == '\0') {
            printf("make: *** No targets.  Stop.\n");
            return 2;
        }
        targets[ntargets++] = g_default_target;
    }

    int final_rc = 0;
    for (int i = 0; i < ntargets; i++) {
        int rebuilt = 0;
        int rc = build_target(targets[i], &rebuilt);
        if (rc != 0) {
            final_rc = rc;
            if (!g_opt_keep) break;
        } else if (!rebuilt) {
            printf("make: '%s' is up to date.\n", targets[i]);
        }
    }

    return final_rc;
}
