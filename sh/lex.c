/* ============================================================================
 * maynix/sh/lex.c — POSIX-subset shell lexer with quoting sentinels & heredocs
 * ============================================================================ */

#include "sh.h"

void sb_init(sbuf_t *sb) {
    sb->data = (char *)malloc(32);
    sb->len = 0;
    sb->cap = sb->data ? 32 : 0;
    if (sb->data) sb->data[0] = 0;
}

void sb_free(sbuf_t *sb) {
    if (sb->data) free(sb->data);
    sb->data = (char *)0;
    sb->len = 0;
    sb->cap = 0;
}

void sb_reserve(sbuf_t *sb, int need) {
    if (need + 1 <= sb->cap) return;
    int nc = sb->cap ? sb->cap : 32;
    while (nc < need + 1) nc = nc * 2;
    char *nd = (char *)realloc(sb->data, nc);
    if (!nd) return;
    sb->data = nd;
    sb->cap = nc;
}

void sb_putc(sbuf_t *sb, int c) {
    sb_reserve(sb, sb->len + 1);
    if (sb->len + 1 < sb->cap) {
        sb->data[sb->len++] = (char)c;
        sb->data[sb->len] = 0;
    }
}

void sb_putn(sbuf_t *sb, const char *s, int n) {
    if (!s || n <= 0) return;
    sb_reserve(sb, sb->len + n);
    if (sb->len + n < sb->cap) {
        memcpy(sb->data + sb->len, s, n);
        sb->len += n;
        sb->data[sb->len] = 0;
    }
}

void sb_puts(sbuf_t *sb, const char *s) {
    if (s) sb_putn(sb, s, strlen(s));
}

void sb_putint(sbuf_t *sb, int v) {
    char num[24];
    itoa(v, num, 10);
    sb_puts(sb, num);
}

char *sb_take(sbuf_t *sb) {
    char *r = sb->data;
    if (!r) r = strdup("");
    sb->data = (char *)0;
    sb->len = 0;
    sb->cap = 0;
    return r;
}

void sv_init(strvec_t *sv) {
    sv->items = (char **)0;
    sv->len = 0;
    sv->cap = 0;
}

void sv_free(strvec_t *sv) {
    int i;
    for (i = 0; i < sv->len; i++) if (sv->items[i]) free(sv->items[i]);
    if (sv->items) free(sv->items);
    sv->items = (char **)0;
    sv->len = 0;
    sv->cap = 0;
}

void sv_push(strvec_t *sv, char *owned) {
    if (sv->len + 2 > sv->cap) {
        int nc = sv->cap ? sv->cap * 2 : 8;
        char **ni = (char **)realloc(sv->items, nc);
        if (!ni) { if (owned) free(owned); return; }
        sv->items = ni;
        sv->cap = nc;
    }
    sv->items[sv->len++] = owned;
    sv->items[sv->len] = (char *)0;
}

void sv_push_dup(strvec_t *sv, const char *s) {
    sv_push(sv, strdup(s ? s : ""));
}

static void tv_init(tokvec_t *tv) {
    tv->items = (tok_t *)0;
    tv->len = 0;
    tv->cap = 0;
}

void tv_free(tokvec_t *tv) {
    int i;
    for (i = 0; i < tv->len; i++) {
        if (tv->items[i].text) free(tv->items[i].text);
        if (tv->items[i].hd_body) free(tv->items[i].hd_body);
    }
    if (tv->items) free(tv->items);
    tv->items = (tok_t *)0;
    tv->len = 0;
    tv->cap = 0;
}

static void tv_push(tokvec_t *tv, int type, char *text) {
    if (tv->len + 1 > tv->cap) {
        int nc = tv->cap ? tv->cap * 2 : 16;
        tok_t *ni = (tok_t *)realloc(tv->items, nc * (int)sizeof(tok_t));
        if (!ni) { if (text) free(text); return; }
        tv->items = ni;
        tv->cap = nc;
    }
    tv->items[tv->len].type = type;
    tv->items[tv->len].text = text;
    tv->items[tv->len].hd_body = (char *)0;
    tv->items[tv->len].hd_quoted = 0;
    tv->len++;
}

static int is_op_start(int c) {
    return c == ';' || c == '&' || c == '|' || c == '(' || c == ')' ||
           c == '<' || c == '>';
}

static int is_word_break(int c) {
    return c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
           is_op_start(c);
}

/* Copy balanced $(...) or $((...)) starting at *pp (which points at '$'). */
static int scan_dollar_group(const char *s, int *pp, sbuf_t *sb) {
    int p = *pp;
    sb_putc(sb, s[p++]); /* '$' */
    if (s[p] == '{') {
        int depth = 1;
        sb_putc(sb, s[p++]);
        while (s[p] && depth > 0) {
            int c = s[p++];
            if (c == '\\' && s[p]) {
                sb_putc(sb, c);
                sb_putc(sb, s[p++]);
                continue;
            }
            if (c == '{') depth++;
            else if (c == '}') depth--;
            sb_putc(sb, c);
        }
        *pp = p;
        return (depth == 0) ? 0 : -1;
    }
    if (s[p] == '(') {
        int depth = 1;
        int in_sq = 0, in_dq = 0;
        sb_putc(sb, s[p++]);
        while (s[p] && depth > 0) {
            int c = s[p++];
            if (!in_sq && c == '\\' && s[p]) {
                sb_putc(sb, c);
                sb_putc(sb, s[p++]);
                continue;
            }
            if (!in_dq && c == '\'') in_sq = !in_sq;
            else if (!in_sq && c == '"') in_dq = !in_dq;
            else if (!in_sq && !in_dq) {
                if (c == '(') depth++;
                else if (c == ')') depth--;
            }
            sb_putc(sb, c);
        }
        *pp = p;
        return (depth == 0) ? 0 : -1;
    }
    *pp = p;
    return 0;
}

static int scan_backtick(const char *s, int *pp, sbuf_t *sb) {
    int p = *pp;
    sb_putc(sb, s[p++]); /* '`' */
    while (s[p] && s[p] != '`') {
        if (s[p] == '\\' && s[p + 1]) {
            sb_putc(sb, s[p++]);
            sb_putc(sb, s[p++]);
            continue;
        }
        sb_putc(sb, s[p++]);
    }
    if (s[p] != '`') { *pp = p; return -1; }
    sb_putc(sb, s[p++]);
    *pp = p;
    return 0;
}

static char *strip_sentinels_check_quoted(const char *raw, int *quoted_out) {
    sbuf_t sb;
    sb_init(&sb);
    int q = 0, i = 0;
    while (raw[i]) {
        if (raw[i] == Q_ESC && raw[i + 1]) {
            q = 1;
            i++;
            sb_putc(&sb, raw[i++]);
        } else if (raw[i] == Q_DQ) {
            q = 1;
            i++;
        } else {
            sb_putc(&sb, raw[i++]);
        }
    }
    if (quoted_out) *quoted_out = q;
    return sb_take(&sb);
}

#define MAX_PENDING_HD 8

int lex_tokenize(const char *src, tokvec_t *out, int interactive) {
    tv_init(out);
    int p = 0;
    int pend_tok[MAX_PENDING_HD];
    char *pend_delim[MAX_PENDING_HD];
    int pend_strip[MAX_PENDING_HD];
    int pend_quoted[MAX_PENDING_HD];
    int npend = 0;
    int prev_was_hd = 0;
    int status = LEX_OK;

    while (src[p]) {
        /* Skip horizontal whitespace & line continuations */
        while (src[p] == ' ' || src[p] == '\t' || src[p] == '\r') p++;
        if (src[p] == '\\' && src[p + 1] == '\n') { p += 2; continue; }
        if (src[p] == '\\' && src[p + 1] == 0) {
            if (interactive) { status = LEX_INCOMPLETE; goto done; }
            p++;
            break;
        }
        if (src[p] == 0) break;

        /* Comment */
        if (src[p] == '#') {
            while (src[p] && src[p] != '\n') p++;
            continue;
        }

        /* Newline + pending heredocs */
        if (src[p] == '\n') {
            p++;
            tv_push(out, TOK_NEWLINE, (char *)0);
            int h;
            for (h = 0; h < npend; h++) {
                sbuf_t body;
                sb_init(&body);
                int found_end = 0;
                const char *dl = pend_delim[h];
                int dlen = strlen(dl);
                while (src[p]) {
                    int lstart = p;
                    while (src[p] && src[p] != '\n') p++;
                    int lend = p;
                    if (src[p] == '\n') p++;
                    int check = lstart;
                    if (pend_strip[h]) {
                        while (check < lend && src[check] == '\t') check++;
                    }
                    if (lend - check == dlen && strncmp(src + check, dl, dlen) == 0) {
                        found_end = 1;
                        break;
                    }
                    if (lend > check) sb_putn(&body, src + check, lend - check);
                    sb_putc(&body, '\n');
                }
                int ti = pend_tok[h];
                out->items[ti].hd_body = sb_take(&body);
                out->items[ti].hd_quoted = pend_quoted[h];
                free(pend_delim[h]);
                pend_delim[h] = (char *)0;
                if (!found_end && interactive) {
                    status = LEX_INCOMPLETE;
                    npend = 0;
                    goto done;
                }
            }
            npend = 0;
            continue;
        }

        /* Operators */
        if (is_op_start(src[p])) {
            int c = src[p], c2 = src[p + 1], c3 = src[p + 2];
            if (c == ';' && c2 == ';') { tv_push(out, TOK_DSEMI, (char *)0); p += 2; }
            else if (c == ';')         { tv_push(out, TOK_SEMI, (char *)0); p++; }
            else if (c == '&' && c2 == '&') { tv_push(out, TOK_AND_IF, (char *)0); p += 2; }
            else if (c == '&' && c2 == '>') { tv_push(out, TOK_ANDGREAT, (char *)0); p += 2; }
            else if (c == '&')         { tv_push(out, TOK_AMP, (char *)0); p++; }
            else if (c == '|' && c2 == '|') { tv_push(out, TOK_OR_IF, (char *)0); p += 2; }
            else if (c == '|')         { tv_push(out, TOK_PIPE, (char *)0); p++; }
            else if (c == '(')         { tv_push(out, TOK_LPAREN, (char *)0); p++; }
            else if (c == ')')         { tv_push(out, TOK_RPAREN, (char *)0); p++; }
            else if (c == '<' && c2 == '<' && c3 == '<') { tv_push(out, TOK_TLESS, (char *)0); p += 3; }
            else if (c == '<' && c2 == '<' && c3 == '-') { tv_push(out, TOK_DLESSDASH, (char *)0); p += 3; prev_was_hd = 2; continue; }
            else if (c == '<' && c2 == '<') { tv_push(out, TOK_DLESS, (char *)0); p += 2; prev_was_hd = 1; continue; }
            else if (c == '<')         { tv_push(out, TOK_LESS, (char *)0); p++; }
            else if (c == '>' && c2 == '>') { tv_push(out, TOK_DGREAT, (char *)0); p += 2; }
            else if (c == '>' && c2 == '&') { tv_push(out, TOK_GREATAND, (char *)0); p += 2; }
            else if (c == '>')         { tv_push(out, TOK_GREAT, (char *)0); p++; }
            prev_was_hd = 0;
            continue;
        }

        /* Word */
        sbuf_t wb;
        sb_init(&wb);
        int all_digits = 1;
        int has_quote = 0;
        while (!is_word_break(src[p])) {
            int c = src[p];
            if (c == '\\') {
                all_digits = 0;
                has_quote = 1;
                p++;
                if (src[p] == '\n') { p++; continue; }
                if (src[p] == 0) {
                    if (interactive) { sb_free(&wb); status = LEX_INCOMPLETE; goto done; }
                    break;
                }
                sb_putc(&wb, Q_ESC);
                sb_putc(&wb, src[p++]);
            } else if (c == '\'') {
                all_digits = 0;
                has_quote = 1;
                p++;
                int inner = 0;
                while (src[p] && src[p] != '\'') {
                    sb_putc(&wb, Q_ESC);
                    sb_putc(&wb, src[p++]);
                    inner++;
                }
                if (src[p] != '\'') {
                    sb_free(&wb);
                    if (interactive) { status = LEX_INCOMPLETE; goto done; }
                    dprintf(STDERR_FILENO, "sh: unmatched single quote\n");
                    status = LEX_ERROR;
                    goto done;
                }
                if (inner == 0) { sb_putc(&wb, Q_DQ); sb_putc(&wb, Q_DQ); }
                p++;
            } else if (c == '"') {
                all_digits = 0;
                has_quote = 1;
                p++;
                sb_putc(&wb, Q_DQ);
                while (src[p] && src[p] != '"') {
                    if (src[p] == '\\') {
                        int nxt = src[p + 1];
                        if (nxt == '\n') { p += 2; continue; }
                        if (nxt == '$' || nxt == '`' || nxt == '"' || nxt == '\\') {
                            p++;
                            sb_putc(&wb, Q_ESC);
                            sb_putc(&wb, src[p++]);
                            continue;
                        }
                        sb_putc(&wb, src[p++]);
                    } else if (src[p] == '$' && (src[p + 1] == '(' || src[p + 1] == '{')) {
                        if (scan_dollar_group(src, &p, &wb) < 0) {
                            sb_free(&wb);
                            if (interactive) { status = LEX_INCOMPLETE; goto done; }
                            dprintf(STDERR_FILENO, "sh: unclosed substitution\n");
                            status = LEX_ERROR;
                            goto done;
                        }
                    } else if (src[p] == '`') {
                        if (scan_backtick(src, &p, &wb) < 0) {
                            sb_free(&wb);
                            if (interactive) { status = LEX_INCOMPLETE; goto done; }
                            dprintf(STDERR_FILENO, "sh: unclosed backtick\n");
                            status = LEX_ERROR;
                            goto done;
                        }
                    } else {
                        sb_putc(&wb, src[p++]);
                    }
                }
                if (src[p] != '"') {
                    sb_free(&wb);
                    if (interactive) { status = LEX_INCOMPLETE; goto done; }
                    dprintf(STDERR_FILENO, "sh: unmatched double quote\n");
                    status = LEX_ERROR;
                    goto done;
                }
                sb_putc(&wb, Q_DQ);
                p++;
            } else if (c == '$' && (src[p + 1] == '(' || src[p + 1] == '{')) {
                all_digits = 0;
                if (scan_dollar_group(src, &p, &wb) < 0) {
                    sb_free(&wb);
                    if (interactive) { status = LEX_INCOMPLETE; goto done; }
                    dprintf(STDERR_FILENO, "sh: unclosed substitution\n");
                    status = LEX_ERROR;
                    goto done;
                }
            } else if (c == '`') {
                all_digits = 0;
                if (scan_backtick(src, &p, &wb) < 0) {
                    sb_free(&wb);
                    if (interactive) { status = LEX_INCOMPLETE; goto done; }
                    dprintf(STDERR_FILENO, "sh: unclosed backtick\n");
                    status = LEX_ERROR;
                    goto done;
                }
            } else {
                if (c < '0' || c > '9') all_digits = 0;
                sb_putc(&wb, c);
                p++;
            }
        }

        if (prev_was_hd) {
            char *raw = sb_take(&wb);
            int qd = 0;
            char *delim = strip_sentinels_check_quoted(raw, &qd);
            free(raw);
            if (npend < MAX_PENDING_HD && out->len > 0) {
                pend_tok[npend] = out->len - 1;
                pend_delim[npend] = delim;
                pend_strip[npend] = (prev_was_hd == 2);
                pend_quoted[npend] = qd;
                npend++;
            } else {
                free(delim);
            }
            prev_was_hd = 0;
            continue;
        }

        if (all_digits && !has_quote && (src[p] == '<' || src[p] == '>')) {
            tv_push(out, TOK_IO_NUM, sb_take(&wb));
        } else {
            tv_push(out, TOK_WORD, sb_take(&wb));
        }
    }

    if (npend > 0) {
        if (interactive) status = LEX_INCOMPLETE;
        int h;
        for (h = 0; h < npend; h++) {
            int ti = pend_tok[h];
            out->items[ti].hd_body = strdup("");
            out->items[ti].hd_quoted = pend_quoted[h];
            free(pend_delim[h]);
            pend_delim[h] = (char *)0;
        }
        npend = 0;
    }

done:
    while (npend > 0) {
        npend--;
        if (pend_delim[npend]) free(pend_delim[npend]);
    }
    if (status == LEX_OK) tv_push(out, TOK_EOF, (char *)0);
    else tv_free(out);
    return status;
}
