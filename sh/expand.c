/* ============================================================================
 * maynix/sh/expand.c — Parameter, command, arithmetic, tilde & glob expansion
 * ============================================================================ */

#include "sh.h"

#define Q_SPLIT_MARK 3 /* internal boundary inserted for "$@" inside double quotes */

static int has_unquoted_glob(const char *s) {
    int i = 0, dq = 0;
    while (s[i]) {
        if (s[i] == Q_ESC && s[i + 1]) { i += 2; continue; }
        if (s[i] == Q_DQ) { dq = !dq; i++; continue; }
        if (!dq && (s[i] == '*' || s[i] == '?' || s[i] == '[')) return 1;
        i++;
    }
    return 0;
}

static char *strip_quotes(const char *s) {
    sbuf_t sb;
    sb_init(&sb);
    int i = 0;
    while (s[i]) {
        if (s[i] == Q_ESC && s[i + 1]) { i++; sb_putc(&sb, s[i++]); }
        else if (s[i] == Q_DQ || s[i] == Q_SPLIT_MARK) { i++; }
        else sb_putc(&sb, s[i++]);
    }
    return sb_take(&sb);
}

static char *to_fnm_pattern(const char *s) {
    sbuf_t sb;
    sb_init(&sb);
    int i = 0, dq = 0;
    while (s[i]) {
        if (s[i] == Q_ESC && s[i + 1]) {
            i++;
            int c = s[i++];
            if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\') sb_putc(&sb, '\\');
            sb_putc(&sb, c);
        } else if (s[i] == Q_DQ) {
            dq = !dq;
            i++;
        } else if (dq) {
            int c = s[i++];
            if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\') sb_putc(&sb, '\\');
            sb_putc(&sb, c);
        } else {
            sb_putc(&sb, s[i++]);
        }
    }
    return sb_take(&sb);
}

/* ============================================================================
 * Integer Arithmetic Evaluator ($(( ... )))
 * ============================================================================ */
typedef struct {
    sh_t *sh;
    const char *s;
    int p;
    int ok;
} arith_t;

static void a_ws(arith_t *a) {
    while (a->s[a->p] == ' ' || a->s[a->p] == '\t' || a->s[a->p] == '\n' || a->s[a->p] == '\r') a->p++;
}

static int a_assign(arith_t *a);

static int a_read_ident(arith_t *a, char *buf, int cap) {
    int n = 0;
    while ((isalnum(a->s[a->p]) || a->s[a->p] == '_') && n < cap - 1) {
        buf[n++] = a->s[a->p++];
    }
    buf[n] = 0;
    return n;
}

static int a_primary(arith_t *a) {
    a_ws(a);
    int c = a->s[a->p];
    if (c == '(') {
        a->p++;
        int v = a_assign(a);
        a_ws(a);
        if (a->s[a->p] == ')') a->p++;
        else a->ok = 0;
        return v;
    }
    if (isdigit(c)) {
        int val = 0;
        if (c == '0' && (a->s[a->p + 1] == 'x' || a->s[a->p + 1] == 'X')) {
            a->p += 2;
            while (1) {
                int ch = a->s[a->p];
                int d = -1;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
                else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
                if (d < 0) break;
                val = val * 16 + d;
                a->p++;
            }
        } else if (c == '0' && isdigit(a->s[a->p + 1])) {
            while (a->s[a->p] >= '0' && a->s[a->p] <= '7') {
                val = val * 8 + (a->s[a->p] - '0');
                a->p++;
            }
        } else {
            while (isdigit(a->s[a->p])) {
                val = val * 10 + (a->s[a->p] - '0');
                a->p++;
            }
        }
        return val;
    }
    if (isalpha(c) || c == '_') {
        char id[48];
        a_read_ident(a, id, 48);
        const char *vs = sh_var_get(a->sh, id);
        int v = vs ? atoi(vs) : 0;
        a_ws(a);
        if (a->s[a->p] == '+' && a->s[a->p + 1] == '+') {
            a->p += 2;
            char nb[24]; itoa(v + 1, nb, 10);
            sh_var_set(a->sh, id, nb, -1);
        } else if (a->s[a->p] == '-' && a->s[a->p + 1] == '-') {
            a->p += 2;
            char nb[24]; itoa(v - 1, nb, 10);
            sh_var_set(a->sh, id, nb, -1);
        }
        return v;
    }
    a->ok = 0;
    return 0;
}

static int a_unary(arith_t *a) {
    a_ws(a);
    int c = a->s[a->p];
    if (c == '+' && a->s[a->p + 1] == '+') {
        a->p += 2; a_ws(a);
        char id[48];
        if (!isalpha(a->s[a->p]) && a->s[a->p] != '_') { a->ok = 0; return 0; }
        a_read_ident(a, id, 48);
        int v = (sh_var_get(a->sh, id) ? atoi(sh_var_get(a->sh, id)) : 0) + 1;
        char nb[24]; itoa(v, nb, 10); sh_var_set(a->sh, id, nb, -1);
        return v;
    }
    if (c == '-' && a->s[a->p + 1] == '-') {
        a->p += 2; a_ws(a);
        char id[48];
        if (!isalpha(a->s[a->p]) && a->s[a->p] != '_') { a->ok = 0; return 0; }
        a_read_ident(a, id, 48);
        int v = (sh_var_get(a->sh, id) ? atoi(sh_var_get(a->sh, id)) : 0) - 1;
        char nb[24]; itoa(v, nb, 10); sh_var_set(a->sh, id, nb, -1);
        return v;
    }
    if (c == '+') { a->p++; return a_unary(a); }
    if (c == '-') { a->p++; return -a_unary(a); }
    if (c == '!') { a->p++; return !a_unary(a); }
    if (c == '~') { a->p++; return ~a_unary(a); }
    return a_primary(a);
}

static int a_mul(arith_t *a) {
    int v = a_unary(a);
    while (a->ok) {
        a_ws(a);
        int c = a->s[a->p];
        if ((c == '*' || c == '/' || c == '%') && a->s[a->p + 1] != '=') {
            a->p++;
            int r = a_unary(a);
            if (c == '*') v = v * r;
            else if (r == 0) { dprintf(STDERR_FILENO, "sh: division by zero\n"); a->ok = 0; return 0; }
            else if (c == '/') v = u_sdiv(v, r);
            else v = u_smod(v, r);
        } else break;
    }
    return v;
}

static int a_add(arith_t *a) {
    int v = a_mul(a);
    while (a->ok) {
        a_ws(a);
        int c = a->s[a->p];
        if ((c == '+' || c == '-') && a->s[a->p + 1] != '=' && a->s[a->p + 1] != c) {
            a->p++;
            int r = a_mul(a);
            v = (c == '+') ? (v + r) : (v - r);
        } else break;
    }
    return v;
}

static int a_shift(arith_t *a) {
    int v = a_add(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '<' && a->s[a->p + 1] == '<') { a->p += 2; v = v << a_add(a); }
        else if (a->s[a->p] == '>' && a->s[a->p + 1] == '>') { a->p += 2; v = v >> a_add(a); }
        else break;
    }
    return v;
}

static int a_rel(arith_t *a) {
    int v = a_shift(a);
    while (a->ok) {
        a_ws(a);
        int c = a->s[a->p], c2 = a->s[a->p + 1];
        if (c == '<' && c2 == '=') { a->p += 2; v = (v <= a_shift(a)); }
        else if (c == '>' && c2 == '=') { a->p += 2; v = (v >= a_shift(a)); }
        else if (c == '<' && c2 != '<') { a->p++; v = (v < a_shift(a)); }
        else if (c == '>' && c2 != '>') { a->p++; v = (v > a_shift(a)); }
        else break;
    }
    return v;
}

static int a_eq(arith_t *a) {
    int v = a_rel(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '=' && a->s[a->p + 1] == '=') { a->p += 2; v = (v == a_rel(a)); }
        else if (a->s[a->p] == '!' && a->s[a->p + 1] == '=') { a->p += 2; v = (v != a_rel(a)); }
        else break;
    }
    return v;
}

static int a_band(arith_t *a) {
    int v = a_eq(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '&' && a->s[a->p + 1] != '&') { a->p++; v = v & a_eq(a); }
        else break;
    }
    return v;
}

static int a_bxor(arith_t *a) {
    int v = a_band(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '^') { a->p++; v = v ^ a_band(a); }
        else break;
    }
    return v;
}

static int a_bor(arith_t *a) {
    int v = a_bxor(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '|' && a->s[a->p + 1] != '|') { a->p++; v = v | a_bxor(a); }
        else break;
    }
    return v;
}

static int a_land(arith_t *a) {
    int v = a_bor(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '&' && a->s[a->p + 1] == '&') {
            a->p += 2;
            int r = a_bor(a);
            v = (v && r);
        } else break;
    }
    return v;
}

static int a_lor(arith_t *a) {
    int v = a_land(a);
    while (a->ok) {
        a_ws(a);
        if (a->s[a->p] == '|' && a->s[a->p + 1] == '|') {
            a->p += 2;
            int r = a_land(a);
            v = (v || r);
        } else break;
    }
    return v;
}

static int a_ternary(arith_t *a) {
    int v = a_lor(a);
    a_ws(a);
    if (a->s[a->p] == '?') {
        a->p++;
        int tv = a_assign(a);
        a_ws(a);
        if (a->s[a->p] == ':') a->p++;
        else a->ok = 0;
        int fv = a_ternary(a);
        return v ? tv : fv;
    }
    return v;
}

static int a_assign(arith_t *a) {
    a_ws(a);
    int save = a->p;
    if (isalpha(a->s[a->p]) || a->s[a->p] == '_') {
        char id[48];
        a_read_ident(a, id, 48);
        a_ws(a);
        int op = 0;
        if (a->s[a->p] == '=' && a->s[a->p + 1] != '=') { op = '='; a->p++; }
        else if (a->s[a->p] == '+' && a->s[a->p + 1] == '=') { op = '+'; a->p += 2; }
        else if (a->s[a->p] == '-' && a->s[a->p + 1] == '=') { op = '-'; a->p += 2; }
        else if (a->s[a->p] == '*' && a->s[a->p + 1] == '=') { op = '*'; a->p += 2; }
        else if (a->s[a->p] == '/' && a->s[a->p + 1] == '=') { op = '/'; a->p += 2; }
        else if (a->s[a->p] == '%' && a->s[a->p + 1] == '=') { op = '%'; a->p += 2; }
        if (op) {
            int rhs = a_assign(a);
            const char *cur_s = sh_var_get(a->sh, id);
            int cur = cur_s ? atoi(cur_s) : 0;
            int nv = rhs;
            if (op == '+') nv = cur + rhs;
            else if (op == '-') nv = cur - rhs;
            else if (op == '*') nv = cur * rhs;
            else if (op == '/') nv = (rhs != 0) ? u_sdiv(cur, rhs) : 0;
            else if (op == '%') nv = (rhs != 0) ? u_smod(cur, rhs) : 0;
            char nb[24]; itoa(nv, nb, 10);
            sh_var_set(a->sh, id, nb, -1);
            return nv;
        }
        a->p = save;
    }
    return a_ternary(a);
}

int sh_eval_arith(sh_t *sh, const char *expr, int *ok) {
    char *exp = sh_expand_single(sh, expr, 0);
    arith_t a;
    a.sh = sh;
    a.s = exp;
    a.p = 0;
    a.ok = 1;
    a_ws(&a);
    int v = 0;
    if (exp[a.p] != 0) {
        v = a_assign(&a);
        while (a.ok) {
            a_ws(&a);
            if (exp[a.p] == ',') { a.p++; v = a_assign(&a); }
            else break;
        }
    }
    free(exp);
    if (ok) *ok = a.ok;
    return v;
}

/* ============================================================================
 * Command Substitution $(...) / `...`
 * ============================================================================ */
char *sh_cmd_subst(sh_t *sh, const char *cmd) {
    int pfd[2];
    if (pipe(pfd) < 0) return strdup("");
    int saved_out = dup(STDOUT_FILENO);
    dup2(pfd[1], STDOUT_FILENO);
    close(pfd[1]);

    int sv_ret = sh->returning;
    int sv_rrc = sh->ret_rc;
    int sv_ex  = sh->exiting;
    int sv_erc = sh->exit_rc;
    sh->returning = 0;
    sh->exiting = 0;

    sh_run_string(sh, cmd);

    sh->returning = sv_ret;
    sh->ret_rc = sv_rrc;
    sh->exiting = sv_ex;
    sh->exit_rc = sv_erc;

    dup2(saved_out, STDOUT_FILENO);
    close(saved_out);

    sbuf_t out;
    sb_init(&out);
    char chunk[128];
    for (;;) {
        int n = read(pfd[0], chunk, 128);
        if (n <= 0) break;
        sb_putn(&out, chunk, n);
    }
    close(pfd[0]);
    while (out.len > 0 && out.data[out.len - 1] == '\n') {
        out.len--;
        out.data[out.len] = 0;
    }
    return sb_take(&out);
}

/* Emit text into sb; if escaped != 0, wrap each char in Q_ESC so it won't split/glob */
static void emit_str(sbuf_t *sb, const char *s, int quoted) {
    if (!s) return;
    int i = 0;
    while (s[i]) {
        if (quoted) sb_putc(sb, Q_ESC);
        sb_putc(sb, s[i++]);
    }
}

static char *expand_special_var(sh_t *sh, const char *name, int *is_set) {
    if (is_set) *is_set = 1;
    if (strcmp(name, "?") == 0) { char b[20]; itoa(sh->last_rc, b, 10); return strdup(b); }
    if (strcmp(name, "$") == 0) { char b[20]; itoa(getpid(), b, 10); return strdup(b); }
    if (strcmp(name, "!") == 0) { char b[20]; itoa(sh->last_bg_pid, b, 10); return strdup(b); }
    if (strcmp(name, "#") == 0) { char b[20]; itoa(sh->pos_argc, b, 10); return strdup(b); }
    if (strcmp(name, "0") == 0) return strdup(sh->argv0 ? sh->argv0 : "sh");
    if (isdigit(name[0])) {
        int idx = atoi(name);
        if (idx >= 1 && idx <= sh->pos_argc) return strdup(sh->pos_argv[idx - 1]);
        if (is_set) *is_set = 0;
        return strdup("");
    }
    if (strcmp(name, "@") == 0 || strcmp(name, "*") == 0) {
        sbuf_t sb; sb_init(&sb);
        int i;
        for (i = 0; i < sh->pos_argc; i++) {
            if (i > 0) sb_putc(&sb, ' ');
            sb_puts(&sb, sh->pos_argv[i]);
        }
        return sb_take(&sb);
    }
    const char *v = sh_var_get(sh, name);
    if (!v) { if (is_set) *is_set = 0; return strdup(""); }
    return strdup(v);
}

static char *apply_trim(const char *val, const char *pat, int from_end, int longest) {
    int len = strlen(val);
    if (!from_end) {
        int i;
        if (!longest) {
            for (i = 0; i <= len; i++) {
                char *pref = strndup(val, i);
                int m = fnmatch(pat, pref, 0);
                free(pref);
                if (m == 0) return strdup(val + i);
            }
        } else {
            for (i = len; i >= 0; i--) {
                char *pref = strndup(val, i);
                int m = fnmatch(pat, pref, 0);
                free(pref);
                if (m == 0) return strdup(val + i);
            }
        }
        return strdup(val);
    } else {
        int i;
        if (!longest) {
            for (i = len; i >= 0; i--) {
                if (fnmatch(pat, val + i, 0) == 0) return strndup(val, i);
            }
        } else {
            for (i = 0; i <= len; i++) {
                if (fnmatch(pat, val + i, 0) == 0) return strndup(val, i);
            }
        }
        return strdup(val);
    }
}

static void expand_braced(sh_t *sh, const char *inner, int in_dq, sbuf_t *out) {
    if (inner[0] == '#' && inner[1] != 0) {
        if (strcmp(inner + 1, "@") == 0 || strcmp(inner + 1, "*") == 0) {
            sb_putint(out, sh->pos_argc);
            return;
        }
        int set = 0;
        char *v = expand_special_var(sh, inner + 1, &set);
        sb_putint(out, strlen(v));
        free(v);
        return;
    }

    int p = 0;
    char name[48];
    int ni = 0;
    if (inner[0] == '?' || inner[0] == '$' || inner[0] == '!' ||
        inner[0] == '#' || inner[0] == '@' || inner[0] == '*') {
        name[ni++] = inner[p++];
    } else {
        while ((isalnum(inner[p]) || inner[p] == '_') && ni < 47) name[ni++] = inner[p++];
    }
    name[ni] = 0;

    int is_set = 0;
    char *val = expand_special_var(sh, name, &is_set);
    if (inner[p] == 0) {
        emit_str(out, val, in_dq);
        free(val);
        return;
    }

    int colon = 0;
    if (inner[p] == ':') { colon = 1; p++; }
    int op = inner[p++];
    int use_empty = colon ? (val[0] == 0) : !is_set;

    if (op == '-' || op == '=') {
        if (use_empty) {
            char *alt = sh_expand_single(sh, inner + p, 1);
            if (op == '=' && sh_is_valid_ident(name)) sh_var_set(sh, name, alt, -1);
            emit_str(out, alt, in_dq);
            free(alt);
        } else {
            emit_str(out, val, in_dq);
        }
    } else if (op == '+') {
        if (!use_empty) {
            char *alt = sh_expand_single(sh, inner + p, 1);
            emit_str(out, alt, in_dq);
            free(alt);
        }
    } else if (op == '?') {
        if (use_empty) {
            char *msg = sh_expand_single(sh, inner + p, 1);
            dprintf(STDERR_FILENO, "sh: %s: %s\n", name, msg[0] ? msg : "parameter null or not set");
            free(msg);
        } else {
            emit_str(out, val, in_dq);
        }
    } else if (op == '#' || op == '%') {
        int dbl = 0;
        if (inner[p] == op) { dbl = 1; p++; }
        char *pat = sh_expand_single(sh, inner + p, 0);
        char *res = apply_trim(val, pat, op == '%', dbl);
        emit_str(out, res, in_dq);
        free(pat);
        free(res);
    } else {
        emit_str(out, val, in_dq);
    }
    free(val);
}

static void expand_raw_to_marked(sh_t *sh, const char *word, int do_tilde, int allow_split, sbuf_t *out) {
    int i = 0, in_dq = 0;

    /* Tilde expansion at start of unquoted word */
    if (do_tilde && word[0] == '~' && (word[1] == 0 || word[1] == '/')) {
        const char *home = sh_var_get(sh, "HOME");
        if (!home) home = "/";
        emit_str(out, home, 1);
        i = 1;
    }

    while (word[i]) {
        int c = word[i];
        if (c == Q_ESC && word[i + 1]) {
            sb_putc(out, Q_ESC);
            sb_putc(out, word[i + 1]);
            i += 2;
            continue;
        }
        if (c == Q_DQ) {
            in_dq = !in_dq;
            sb_putc(out, Q_DQ);
            i++;
            continue;
        }
        if (c == '`') {
            i++;
            sbuf_t cmd; sb_init(&cmd);
            while (word[i] && word[i] != '`') {
                if (word[i] == '\\' && word[i + 1]) { i++; sb_putc(&cmd, word[i++]); }
                else sb_putc(&cmd, word[i++]);
            }
            if (word[i] == '`') i++;
            char *cs = sb_take(&cmd);
            char *res = sh_cmd_subst(sh, cs);
            free(cs);
            emit_str(out, res, in_dq);
            free(res);
            continue;
        }
        if (c == '$') {
            int nxt = word[i + 1];
            if (nxt == '(' && word[i + 2] == '(') {
                i += 3;
                int depth = 2;
                sbuf_t ex; sb_init(&ex);
                while (word[i] && depth > 0) {
                    if (word[i] == '(') depth++;
                    else if (word[i] == ')') {
                        depth--;
                        if (depth == 1 && word[i + 1] == ')') { i += 2; break; }
                    }
                    sb_putc(&ex, word[i++]);
                }
                char *es = sb_take(&ex);
                int ok = 1;
                int val = sh_eval_arith(sh, es, &ok);
                free(es);
                if (ok) sb_putint(out, val);
                continue;
            }
            if (nxt == '(') {
                i += 2;
                int depth = 1, sq = 0, dq = 0;
                sbuf_t cmd; sb_init(&cmd);
                while (word[i] && depth > 0) {
                    int ch = word[i++];
                    if (!sq && ch == '\\' && word[i]) {
                        sb_putc(&cmd, ch); sb_putc(&cmd, word[i++]); continue;
                    }
                    if (!dq && ch == '\'') sq = !sq;
                    else if (!sq && ch == '"') dq = !dq;
                    else if (!sq && !dq) {
                        if (ch == '(') depth++;
                        else if (ch == ')') { depth--; if (depth == 0) break; }
                    }
                    sb_putc(&cmd, ch);
                }
                char *cs = sb_take(&cmd);
                char *res = sh_cmd_subst(sh, cs);
                free(cs);
                emit_str(out, res, in_dq);
                free(res);
                continue;
            }
            if (nxt == '{') {
                i += 2;
                int depth = 1;
                sbuf_t br; sb_init(&br);
                while (word[i] && depth > 0) {
                    int ch = word[i++];
                    if (ch == '{') depth++;
                    else if (ch == '}') { depth--; if (depth == 0) break; }
                    sb_putc(&br, ch);
                }
                char *bs = sb_take(&br);
                expand_braced(sh, bs, in_dq, out);
                free(bs);
                continue;
            }
            if (nxt == '@' && in_dq && allow_split) {
                i += 2;
                int k;
                for (k = 0; k < sh->pos_argc; k++) {
                    if (k > 0) sb_putc(out, Q_SPLIT_MARK);
                    emit_str(out, sh->pos_argv[k], 1);
                }
                continue;
            }
            if (nxt == '?' || nxt == '$' || nxt == '!' || nxt == '#' ||
                nxt == '@' || nxt == '*' || isdigit(nxt)) {
                char nm[2]; nm[0] = (char)nxt; nm[1] = 0;
                i += 2;
                char *v = expand_special_var(sh, nm, (int *)0);
                emit_str(out, v, in_dq);
                free(v);
                continue;
            }
            if (isalpha(nxt) || nxt == '_') {
                i++;
                char nm[48]; int ni = 0;
                while ((isalnum(word[i]) || word[i] == '_') && ni < 47) nm[ni++] = word[i++];
                nm[ni] = 0;
                const char *v = sh_var_get(sh, nm);
                emit_str(out, v, in_dq);
                continue;
            }
            sb_putc(out, '$');
            i++;
            continue;
        }
        sb_putc(out, c);
        i++;
    }
}

char *sh_expand_single(sh_t *sh, const char *word, int do_tilde) {
    sbuf_t marked;
    sb_init(&marked);
    expand_raw_to_marked(sh, word, do_tilde, 0, &marked);
    char *ms = sb_take(&marked);
    char *res = strip_quotes(ms);
    free(ms);
    return res;
}

char *sh_expand_pattern(sh_t *sh, const char *word) {
    sbuf_t marked;
    sb_init(&marked);
    expand_raw_to_marked(sh, word, 0, 0, &marked);
    char *ms = sb_take(&marked);
    char *res = to_fnm_pattern(ms);
    free(ms);
    return res;
}

static void sort_strings(char **arr, int start, int count) {
    int i, j;
    for (i = start; i < start + count; i++) {
        for (j = i + 1; j < start + count; j++) {
            if (strcmp(arr[i], arr[j]) > 0) {
                char *tmp = arr[i];
                arr[i] = arr[j];
                arr[j] = tmp;
            }
        }
    }
}

static void glob_expand_one(const char *marked, strvec_t *out) {
    if (!has_unquoted_glob(marked)) {
        sv_push(out, strip_quotes(marked));
        return;
    }

    char *pat_all = to_fnm_pattern(marked);
    int slash = strrchr(pat_all, '/');
    char *dir_str;
    char *base_pat;
    char *prefix;

    if (slash >= 0) {
        if (slash == 0) {
            dir_str = strdup("/");
            prefix = strdup("/");
        } else {
            dir_str = strndup(pat_all, slash);
            prefix = (char *)malloc(slash + 2);
            memcpy(prefix, pat_all, slash);
            prefix[slash] = '/';
            prefix[slash + 1] = 0;
        }
        base_pat = strdup(pat_all + slash + 1);
    } else {
        dir_str = strdup(".");
        prefix = strdup("");
        base_pat = strdup(pat_all);
    }
    free(pat_all);

    int before = out->len;
    DIR *d = opendir(dir_str);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != (struct dirent *)0) {
            if (de->d_name[0] == '.' && base_pat[0] != '.') continue;
            if (fnmatch(base_pat, de->d_name, FNM_PERIOD) == 0) {
                sbuf_t full; sb_init(&full);
                sb_puts(&full, prefix);
                sb_puts(&full, de->d_name);
                sv_push(out, sb_take(&full));
            }
        }
        closedir(d);
    }
    free(dir_str);
    free(prefix);
    free(base_pat);

    if (out->len > before) {
        sort_strings(out->items, before, out->len - before);
    } else {
        sv_push(out, strip_quotes(marked));
    }
}

void sh_expand_words(sh_t *sh, char **words, int nwords, strvec_t *out) {
    sv_init(out);
    int wi;
    for (wi = 0; wi < nwords; wi++) {
        sbuf_t marked;
        sb_init(&marked);
        expand_raw_to_marked(sh, words[wi], 1, 1, &marked);
        char *ms = sb_take(&marked);

        /* Split on unquoted whitespace or Q_SPLIT_MARK */
        sbuf_t cur;
        sb_init(&cur);
        int i = 0, dq = 0, had_quote = 0;
        while (ms[i]) {
            int c = ms[i];
            if (c == Q_ESC && ms[i + 1]) {
                had_quote = 1;
                sb_putc(&cur, Q_ESC);
                sb_putc(&cur, ms[i + 1]);
                i += 2;
                continue;
            }
            if (c == Q_DQ) {
                had_quote = 1;
                dq = !dq;
                sb_putc(&cur, Q_DQ);
                i++;
                continue;
            }
            if (c == Q_SPLIT_MARK || (!dq && (c == ' ' || c == '\t' || c == '\n' || c == '\r'))) {
                if (cur.len > 0 || had_quote) {
                    char *tok = sb_take(&cur);
                    glob_expand_one(tok, out);
                    free(tok);
                    sb_init(&cur);
                    had_quote = 0;
                }
                i++;
                continue;
            }
            sb_putc(&cur, c);
            i++;
        }
        if (cur.len > 0 || had_quote) {
            char *tok = sb_take(&cur);
            glob_expand_one(tok, out);
            free(tok);
        } else {
            sb_free(&cur);
        }
        free(ms);
    }
}
