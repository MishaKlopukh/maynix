/* ============================================================================
 * maynix/sh/lineedit.c — Raw TTY line editor, history & Tab completion
 * ============================================================================ */

#include "sh.h"

void sh_hist_add(sh_t *sh, const char *line) {
    if (!line || !line[0]) return;
    if (sh->hist_count > 0) {
        char *last = sh_hist_get(sh, sh->hist_count - 1);
        if (last && strcmp(last, line) == 0) return;
    }
    int slot;
    if (sh->hist_count < SH_HIST_MAX) {
        slot = (sh->hist_start + sh->hist_count) % SH_HIST_MAX;
        sh->hist_count++;
    } else {
        slot = sh->hist_start;
        if (sh->history[slot]) free(sh->history[slot]);
        sh->hist_start = (sh->hist_start + 1) % SH_HIST_MAX;
    }
    sh->history[slot] = strdup(line);
}

char *sh_hist_get(sh_t *sh, int idx) {
    if (idx < 0 || idx >= sh->hist_count) return (char *)0;
    return sh->history[(sh->hist_start + idx) % SH_HIST_MAX];
}

static void tty_out(const char *s) {
    if (s && s[0]) write(STDOUT_FILENO, s, strlen(s));
}

static void tty_redraw(const char *prompt, sbuf_t *buf, int cur) {
    write(STDOUT_FILENO, "\r", 1);
    tty_out(prompt);
    if (buf->len > 0) write(STDOUT_FILENO, buf->data, buf->len);
    tty_out("\x1b[K");
    int back = buf->len - cur;
    if (back > 0) {
        char seq[24];
        snprintf(seq, 24, "\x1b[%dD", back);
        tty_out(seq);
    }
}

static void collect_completions(sh_t *sh, const char *prefix, int is_cmd, strvec_t *out) {
    int plen = strlen(prefix);
    if (is_cmd && strchr(prefix, '/') < 0) {
        static const char *bi[] = {
            "alias", "break", "cd", "continue", "echo", "env", "eval", "exit",
            "export", "false", "halt", "help", "history", "jobs", "kill", "local",
            "mount", "poweroff", "printf", "pwd", "read", "return", "set", "shift",
            "source", "sync", "test", "true", "type", "unalias", "unset", "uptime",
            "wait", "which", (const char *)0
        };
        int i;
        for (i = 0; bi[i]; i++) {
            if (strncmp(bi[i], prefix, plen) == 0) sv_push_dup(out, bi[i]);
        }
        sh_alias_t *al = sh->aliases;
        while (al) {
            if (strncmp(al->name, prefix, plen) == 0) sv_push_dup(out, al->name);
            al = al->next;
        }
        sh_func_t *fn = sh->funcs;
        while (fn) {
            if (strncmp(fn->name, prefix, plen) == 0) sv_push_dup(out, fn->name);
            fn = fn->next;
        }
        const char *path = sh_var_get(sh, "PATH");
        if (!path || !path[0]) path = "/bin";
        int pi = 0;
        while (path[pi]) {
            char dir[64]; int dl = 0;
            while (path[pi] && path[pi] != ':' && dl < 63) dir[dl++] = path[pi++];
            if (path[pi] == ':') pi++;
            dir[dl] = 0;
            DIR *d = opendir(dir[0] ? dir : ".");
            if (d) {
                struct dirent *de;
                while ((de = readdir(d)) != (struct dirent *)0) {
                    if (strncmp(de->d_name, prefix, plen) == 0) sv_push_dup(out, de->d_name);
                }
                closedir(d);
            }
        }
    } else {
        int sl = strrchr(prefix, '/');
        char *dir_s = (sl >= 0) ? ((sl == 0) ? strdup("/") : strndup(prefix, sl)) : strdup(".");
        const char *base = (sl >= 0) ? (prefix + sl + 1) : prefix;
        int blen = strlen(base);
        DIR *d = opendir(dir_s);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != (struct dirent *)0) {
                if (strncmp(de->d_name, base, blen) == 0) {
                    sbuf_t full; sb_init(&full);
                    if (sl >= 0) sb_putn(&full, prefix, sl + 1);
                    sb_puts(&full, de->d_name);
                    if (de->d_type == FT_DIR) sb_putc(&full, '/');
                    sv_push(out, sb_take(&full));
                }
            }
            closedir(d);
        }
        free(dir_s);
    }
}

static void handle_tab(sh_t *sh, const char *prompt, sbuf_t *buf, int *cur) {
    int ws = *cur;
    while (ws > 0 && buf->data[ws - 1] != ' ' && buf->data[ws - 1] != '\t' &&
           buf->data[ws - 1] != '|' && buf->data[ws - 1] != ';') ws--;
    int is_cmd = (ws == 0);
    if (!is_cmd) {
        int k = ws;
        while (k > 0 && (buf->data[k - 1] == ' ' || buf->data[k - 1] == '\t')) k--;
        if (k == 0 || buf->data[k - 1] == '|' || buf->data[k - 1] == ';') is_cmd = 1;
    }
    char *pref = strndup(buf->data + ws, *cur - ws);
    strvec_t matches;
    sv_init(&matches);
    collect_completions(sh, pref, is_cmd, &matches);

    if (matches.len == 1) {
        const char *m = matches.items[0];
        int mlen = strlen(m), plen = strlen(pref);
        if (mlen > plen) {
            sbuf_t next; sb_init(&next);
            sb_putn(&next, buf->data, *cur);
            sb_puts(&next, m + plen);
            if (m[mlen - 1] != '/') sb_putc(&next, ' ');
            int ncur = next.len;
            sb_putn(&next, buf->data + *cur, buf->len - *cur);
            sb_free(buf);
            *buf = next;
            *cur = ncur;
            tty_redraw(prompt, buf, *cur);
        }
    } else if (matches.len > 1) {
        int common = strlen(matches.items[0]);
        int i;
        for (i = 1; i < matches.len; i++) {
            int k = 0;
            while (k < common && matches.items[0][k] == matches.items[i][k]) k++;
            common = k;
        }
        int plen = strlen(pref);
        if (common > plen) {
            sbuf_t next; sb_init(&next);
            sb_putn(&next, buf->data, *cur);
            sb_putn(&next, matches.items[0] + plen, common - plen);
            int ncur = next.len;
            sb_putn(&next, buf->data + *cur, buf->len - *cur);
            sb_free(buf);
            *buf = next;
            *cur = ncur;
        } else {
            tty_out("\r\n");
            for (i = 0; i < matches.len; i++) {
                tty_out(matches.items[i]);
                tty_out("  ");
            }
            tty_out("\r\n");
        }
        tty_redraw(prompt, buf, *cur);
    }

    free(pref);
    sv_free(&matches);
}

static void sb_insert_at(sbuf_t *sb, int pos, int ch) {
    sb_reserve(sb, sb->len + 1);
    if (sb->len + 1 >= sb->cap) return;
    int i;
    for (i = sb->len; i > pos; i--) sb->data[i] = sb->data[i - 1];
    sb->data[pos] = (char)ch;
    sb->len++;
    sb->data[sb->len] = 0;
}

static void sb_delete_at(sbuf_t *sb, int pos) {
    if (pos < 0 || pos >= sb->len) return;
    int i;
    for (i = pos; i < sb->len - 1; i++) sb->data[i] = sb->data[i + 1];
    sb->len--;
    sb->data[sb->len] = 0;
}

char *sh_readline(sh_t *sh, const char *prompt, int *eof_out) {
    if (eof_out) *eof_out = 0;
    int use_raw = (sh->interactive && isatty(STDIN_FILENO) && (tty_ctl(0, 0) & 2));

    if (!use_raw) {
        if (sh->interactive && prompt && prompt[0]) tty_out(prompt);
        sbuf_t sb; sb_init(&sb);
        int got = 0;
        for (;;) {
            char c = 0;
            int n = read(STDIN_FILENO, &c, 1);
            if (n <= 0 || c == 0) {
                if (!got) { sb_free(&sb); if (eof_out) *eof_out = 1; return (char *)0; }
                break;
            }
            got = 1;
            if (c == '\n' || c == '\r') break;
            if (c == 8 || c == 127) { if (sb.len > 0) { sb.len--; sb.data[sb.len] = 0; } }
            else sb_putc(&sb, c);
        }
        return sb_take(&sb);
    }

    tty_ctl(1, 1);
    tty_out(prompt);
    sbuf_t buf; sb_init(&buf);
    int cur = 0;
    int hist_pos = sh->hist_count;
    char *saved_line = (char *)0;

    for (;;) {
        char ch = 0;
        if (read(STDIN_FILENO, &ch, 1) <= 0 || ch == 0) {
            if (buf.len == 0) {
                tty_ctl(1, 0);
                tty_out("\r\n");
                sb_free(&buf);
                if (saved_line) free(saved_line);
                if (eof_out) *eof_out = 1;
                return (char *)0;
            }
            break;
        }
        if (ch == '\r' || ch == '\n') {
            tty_out("\r\n");
            break;
        }
        if (ch == 3) { /* Ctrl-C */
            tty_out("^C\r\n");
            buf.len = 0; buf.data[0] = 0; cur = 0;
            tty_out(prompt);
            continue;
        }
        if (ch == 4) { /* Ctrl-D */
            if (buf.len == 0) {
                tty_ctl(1, 0);
                tty_out("\r\n");
                sb_free(&buf);
                if (saved_line) free(saved_line);
                if (eof_out) *eof_out = 1;
                return (char *)0;
            }
            sb_delete_at(&buf, cur);
            tty_redraw(prompt, &buf, cur);
            continue;
        }
        if (ch == 1) { cur = 0; tty_redraw(prompt, &buf, cur); continue; }       /* Ctrl-A */
        if (ch == 5) { cur = buf.len; tty_redraw(prompt, &buf, cur); continue; } /* Ctrl-E */
        if (ch == 11) { buf.len = cur; buf.data[cur] = 0; tty_redraw(prompt, &buf, cur); continue; } /* Ctrl-K */
        if (ch == 21) { /* Ctrl-U */
            int k;
            for (k = 0; k < buf.len - cur; k++) buf.data[k] = buf.data[cur + k];
            buf.len -= cur; buf.data[buf.len] = 0; cur = 0;
            tty_redraw(prompt, &buf, cur);
            continue;
        }
        if (ch == 23) { /* Ctrl-W */
            int end = cur;
            while (cur > 0 && buf.data[cur - 1] == ' ') cur--;
            while (cur > 0 && buf.data[cur - 1] != ' ') cur--;
            int k, del = end - cur;
            for (k = cur; k < buf.len - del; k++) buf.data[k] = buf.data[k + del];
            buf.len -= del; buf.data[buf.len] = 0;
            tty_redraw(prompt, &buf, cur);
            continue;
        }
        if (ch == 12) { tty_out("\x1b[2J\x1b[H"); tty_redraw(prompt, &buf, cur); continue; } /* Ctrl-L */
        if (ch == '\t') { handle_tab(sh, prompt, &buf, &cur); continue; }
        if (ch == 8 || ch == 127) {
            if (cur > 0) {
                sb_delete_at(&buf, --cur);
                tty_redraw(prompt, &buf, cur);
            }
            continue;
        }
        if (ch == 27) { /* ANSI escape sequence */
            char c1 = 0, c2 = 0;
            if (read(STDIN_FILENO, &c1, 1) <= 0) continue;
            if (c1 == '[' || c1 == 'O') {
                if (read(STDIN_FILENO, &c2, 1) <= 0) continue;
                if (c2 == 'D') { if (cur > 0) cur--; tty_redraw(prompt, &buf, cur); }
                else if (c2 == 'C') { if (cur < buf.len) cur++; tty_redraw(prompt, &buf, cur); }
                else if (c2 == 'H') { cur = 0; tty_redraw(prompt, &buf, cur); }
                else if (c2 == 'F') { cur = buf.len; tty_redraw(prompt, &buf, cur); }
                else if (c2 == 'A') { /* Up */
                    if (hist_pos > 0) {
                        if (hist_pos == sh->hist_count) {
                            if (saved_line) free(saved_line);
                            saved_line = strdup(buf.data);
                        }
                        hist_pos--;
                        char *h = sh_hist_get(sh, hist_pos);
                        sb_free(&buf); sb_init(&buf);
                        if (h) sb_puts(&buf, h);
                        cur = buf.len;
                        tty_redraw(prompt, &buf, cur);
                    }
                } else if (c2 == 'B') { /* Down */
                    if (hist_pos < sh->hist_count) {
                        hist_pos++;
                        sb_free(&buf); sb_init(&buf);
                        if (hist_pos == sh->hist_count) {
                            if (saved_line) sb_puts(&buf, saved_line);
                        } else {
                            char *h = sh_hist_get(sh, hist_pos);
                            if (h) sb_puts(&buf, h);
                        }
                        cur = buf.len;
                        tty_redraw(prompt, &buf, cur);
                    }
                } else if (c2 == '3') {
                    char c3 = 0; read(STDIN_FILENO, &c3, 1);
                    if (c3 == '~' && cur < buf.len) {
                        sb_delete_at(&buf, cur);
                        tty_redraw(prompt, &buf, cur);
                    }
                } else if (c2 == '1' || c2 == '4') {
                    char c3 = 0; read(STDIN_FILENO, &c3, 1);
                    cur = (c2 == '1') ? 0 : buf.len;
                    tty_redraw(prompt, &buf, cur);
                }
            }
            continue;
        }
        if (ch >= 32 && ch < 127) {
            sb_insert_at(&buf, cur++, ch);
            if (cur == buf.len) write(STDOUT_FILENO, &ch, 1);
            else tty_redraw(prompt, &buf, cur);
        }
    }

    tty_ctl(1, 0);
    if (saved_line) free(saved_line);
    return sb_take(&buf);
}
