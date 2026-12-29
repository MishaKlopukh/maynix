/* ============================================================================
 * maynix/sh/parse.c — Recursive-descent POSIX-subset shell parser
 * ============================================================================ */

#include "sh.h"

typedef struct {
    tokvec_t *tv;
    int pos;
    int interactive;
    int status; /* PARSE_OK / PARSE_INCOMPLETE / PARSE_ERROR */
} parser_t;

static ast_t *ast_new(int kind) {
    ast_t *n = (ast_t *)calloc(1, (int)sizeof(ast_t));
    if (!n) return (ast_t *)0;
    n->kind = kind;
    n->refcnt = 1;
    return n;
}

ast_t *ast_ref(ast_t *n) {
    if (n) n->refcnt++;
    return n;
}

static void redir_free(redir_t *r) {
    while (r) {
        redir_t *nx = r->next;
        if (r->target) free(r->target);
        free(r);
        r = nx;
    }
}

void ast_free(ast_t *n) {
    if (!n) return;
    n->refcnt--;
    if (n->refcnt > 0) return;
    redir_free(n->redirs);
    int i;
    for (i = 0; i < n->nassigns; i++) if (n->assigns[i]) free(n->assigns[i]);
    if (n->assigns) free(n->assigns);
    for (i = 0; i < n->nargs; i++) if (n->args[i]) free(n->args[i]);
    if (n->args) free(n->args);
    ast_free(n->left);
    ast_free(n->right);
    ast_free(n->cond);
    ast_free(n->then_b);
    ast_free(n->else_b);
    if (n->for_var) free(n->for_var);
    for (i = 0; i < n->nfor_words; i++) if (n->for_words[i]) free(n->for_words[i]);
    if (n->for_words) free(n->for_words);
    ast_free(n->body);
    if (n->case_word) free(n->case_word);
    case_item_t *ci = n->cases;
    while (ci) {
        case_item_t *nx = ci->next;
        for (i = 0; i < ci->npats; i++) if (ci->pats[i]) free(ci->pats[i]);
        if (ci->pats) free(ci->pats);
        ast_free(ci->body);
        free(ci);
        ci = nx;
    }
    if (n->func_name) free(n->func_name);
    free(n);
}

static tok_t *peek_tok(parser_t *ps) {
    if (ps->pos >= ps->tv->len) return &ps->tv->items[ps->tv->len - 1];
    return &ps->tv->items[ps->pos];
}

static tok_t *peek_tok_n(parser_t *ps, int off) {
    int i = ps->pos + off;
    if (i >= ps->tv->len) return &ps->tv->items[ps->tv->len - 1];
    return &ps->tv->items[i];
}

static void skip_nl(parser_t *ps) {
    while (peek_tok(ps)->type == TOK_NEWLINE) ps->pos++;
}

static int is_word(tok_t *t, const char *kw) {
    return t->type == TOK_WORD && t->text && strcmp(t->text, kw) == 0;
}

static int is_list_end(tok_t *t) {
    if (t->type == TOK_EOF || t->type == TOK_RPAREN || t->type == TOK_DSEMI) return 1;
    if (t->type == TOK_WORD && t->text) {
        const char *w = t->text;
        if (strcmp(w, "then") == 0 || strcmp(w, "elif") == 0 ||
            strcmp(w, "else") == 0 || strcmp(w, "fi") == 0 ||
            strcmp(w, "do") == 0   || strcmp(w, "done") == 0 ||
            strcmp(w, "esac") == 0 || strcmp(w, "}") == 0) return 1;
    }
    return 0;
}

static int is_redir_tok(int t) {
    return t == TOK_IO_NUM || t == TOK_LESS || t == TOK_GREAT ||
           t == TOK_DGREAT || t == TOK_DLESS || t == TOK_DLESSDASH ||
           t == TOK_TLESS || t == TOK_GREATAND || t == TOK_ANDGREAT;
}

static void parse_fail(parser_t *ps, const char *msg, int allow_inc) {
    if (ps->status != PARSE_OK) return;
    if (allow_inc && ps->interactive && peek_tok(ps)->type == TOK_EOF) {
        ps->status = PARSE_INCOMPLETE;
        return;
    }
    dprintf(STDERR_FILENO, "sh: syntax error: %s\n", msg);
    ps->status = PARSE_ERROR;
}

static redir_t *parse_redir(parser_t *ps) {
    tok_t *t = peek_tok(ps);
    int fd = -1;
    if (t->type == TOK_IO_NUM) {
        fd = atoi(t->text);
        ps->pos++;
        t = peek_tok(ps);
    }
    int kind = 0;
    int def_fd = STDOUT_FILENO;
    switch (t->type) {
        case TOK_LESS:      kind = RD_IN;      def_fd = STDIN_FILENO;  break;
        case TOK_GREAT:     kind = RD_OUT;     def_fd = STDOUT_FILENO; break;
        case TOK_DGREAT:    kind = RD_APP;     def_fd = STDOUT_FILENO; break;
        case TOK_GREATAND:  kind = RD_DUP_OUT; def_fd = STDOUT_FILENO; break;
        case TOK_ANDGREAT:  kind = RD_BOTH;    def_fd = STDOUT_FILENO; break;
        case TOK_DLESS:
        case TOK_DLESSDASH: kind = RD_HEREDOC; def_fd = STDIN_FILENO;  break;
        case TOK_TLESS:     kind = RD_HERESTR; def_fd = STDIN_FILENO;  break;
        default:
            parse_fail(ps, "expected redirection operator", 0);
            return (redir_t *)0;
    }
    tok_t *op = t;
    ps->pos++;
    redir_t *r = (redir_t *)calloc(1, (int)sizeof(redir_t));
    r->fd = (fd >= 0) ? fd : def_fd;
    r->kind = kind;
    if (kind == RD_HEREDOC) {
        r->target = strdup(op->hd_body ? op->hd_body : "");
        r->quoted = op->hd_quoted;
    } else {
        tok_t *w = peek_tok(ps);
        if (w->type != TOK_WORD) {
            free(r);
            parse_fail(ps, "expected redirection target", 0);
            return (redir_t *)0;
        }
        r->target = strdup(w->text);
        ps->pos++;
    }
    return r;
}

static void redir_append(redir_t **head, redir_t *r) {
    if (!r) return;
    if (!*head) { *head = r; return; }
    redir_t *c = *head;
    while (c->next) c = c->next;
    c->next = r;
}

static ast_t *parse_list(parser_t *ps, int stop_at_end);
static ast_t *parse_command(parser_t *ps);

static ast_t *parse_if(parser_t *ps) {
    ps->pos++; /* skip 'if' */
    ast_t *root = ast_new(ND_IF);
    ast_t *cur = root;
    while (ps->status == PARSE_OK) {
        cur->cond = parse_list(ps, 1);
        skip_nl(ps);
        if (!is_word(peek_tok(ps), "then")) {
            parse_fail(ps, "expected 'then'", 1);
            return root;
        }
        ps->pos++;
        cur->then_b = parse_list(ps, 1);
        skip_nl(ps);
        if (is_word(peek_tok(ps), "elif")) {
            ps->pos++;
            ast_t *el = ast_new(ND_IF);
            cur->else_b = el;
            cur = el;
            continue;
        }
        if (is_word(peek_tok(ps), "else")) {
            ps->pos++;
            cur->else_b = parse_list(ps, 1);
            skip_nl(ps);
        }
        if (!is_word(peek_tok(ps), "fi")) {
            parse_fail(ps, "expected 'fi'", 1);
            return root;
        }
        ps->pos++;
        break;
    }
    return root;
}

static ast_t *parse_while_until(parser_t *ps, int kind) {
    ps->pos++;
    ast_t *n = ast_new(kind);
    n->cond = parse_list(ps, 1);
    skip_nl(ps);
    if (!is_word(peek_tok(ps), "do")) {
        parse_fail(ps, "expected 'do'", 1);
        return n;
    }
    ps->pos++;
    n->body = parse_list(ps, 1);
    skip_nl(ps);
    if (!is_word(peek_tok(ps), "done")) {
        parse_fail(ps, "expected 'done'", 1);
        return n;
    }
    ps->pos++;
    return n;
}

static ast_t *parse_for(parser_t *ps) {
    ps->pos++; /* 'for' */
    tok_t *vt = peek_tok(ps);
    if (vt->type != TOK_WORD || !sh_is_valid_ident(vt->text)) {
        parse_fail(ps, "invalid identifier after 'for'", 0);
        return (ast_t *)0;
    }
    ast_t *n = ast_new(ND_FOR);
    n->for_var = strdup(vt->text);
    ps->pos++;
    skip_nl(ps);
    if (is_word(peek_tok(ps), "in")) {
        ps->pos++;
        strvec_t wv;
        sv_init(&wv);
        while (peek_tok(ps)->type == TOK_WORD) {
            sv_push_dup(&wv, peek_tok(ps)->text);
            ps->pos++;
        }
        n->for_words = wv.items;
        n->nfor_words = wv.len;
    } else {
        n->nfor_words = -1; /* iterate "$@" */
    }
    if (peek_tok(ps)->type == TOK_SEMI) ps->pos++;
    skip_nl(ps);
    if (!is_word(peek_tok(ps), "do")) {
        parse_fail(ps, "expected 'do' in for loop", 1);
        return n;
    }
    ps->pos++;
    n->body = parse_list(ps, 1);
    skip_nl(ps);
    if (!is_word(peek_tok(ps), "done")) {
        parse_fail(ps, "expected 'done' in for loop", 1);
        return n;
    }
    ps->pos++;
    return n;
}

static ast_t *parse_case(parser_t *ps) {
    ps->pos++; /* 'case' */
    tok_t *wt = peek_tok(ps);
    if (wt->type != TOK_WORD) {
        parse_fail(ps, "expected word after 'case'", 1);
        return (ast_t *)0;
    }
    ast_t *n = ast_new(ND_CASE);
    n->case_word = strdup(wt->text);
    ps->pos++;
    skip_nl(ps);
    if (!is_word(peek_tok(ps), "in")) {
        parse_fail(ps, "expected 'in' in case", 1);
        return n;
    }
    ps->pos++;
    case_item_t *tail = (case_item_t *)0;
    while (ps->status == PARSE_OK) {
        skip_nl(ps);
        if (is_word(peek_tok(ps), "esac")) { ps->pos++; break; }
        if (peek_tok(ps)->type == TOK_EOF) { parse_fail(ps, "expected 'esac'", 1); break; }
        if (peek_tok(ps)->type == TOK_LPAREN) ps->pos++;
        strvec_t pv;
        sv_init(&pv);
        while (peek_tok(ps)->type == TOK_WORD) {
            sv_push_dup(&pv, peek_tok(ps)->text);
            ps->pos++;
            if (peek_tok(ps)->type == TOK_PIPE) { ps->pos++; continue; }
            break;
        }
        if (peek_tok(ps)->type != TOK_RPAREN) {
            sv_free(&pv);
            parse_fail(ps, "expected ')' in case item", 1);
            break;
        }
        ps->pos++;
        skip_nl(ps);
        case_item_t *ci = (case_item_t *)calloc(1, (int)sizeof(case_item_t));
        ci->pats = pv.items;
        ci->npats = pv.len;
        if (!is_list_end(peek_tok(ps)) && !is_word(peek_tok(ps), "esac")) {
            ci->body = parse_list(ps, 1);
        }
        skip_nl(ps);
        if (peek_tok(ps)->type == TOK_DSEMI) ps->pos++;
        if (!n->cases) n->cases = ci;
        else tail->next = ci;
        tail = ci;
    }
    return n;
}

static ast_t *parse_compound_or_simple(parser_t *ps) {
    tok_t *t = peek_tok(ps);
    ast_t *node = (ast_t *)0;

    if (t->type == TOK_LPAREN) {
        ps->pos++;
        skip_nl(ps);
        node = ast_new(ND_SUBSHELL);
        node->left = parse_list(ps, 1);
        skip_nl(ps);
        if (peek_tok(ps)->type != TOK_RPAREN) parse_fail(ps, "expected ')'", 1);
        else ps->pos++;
        while (is_redir_tok(peek_tok(ps)->type) && ps->status == PARSE_OK) {
            redir_append(&node->redirs, parse_redir(ps));
        }
        return node;
    }
    if (is_word(t, "{")) {
        ps->pos++;
        skip_nl(ps);
        node = ast_new(ND_GROUP);
        node->left = parse_list(ps, 1);
        skip_nl(ps);
        if (!is_word(peek_tok(ps), "}")) parse_fail(ps, "expected '}'", 1);
        else ps->pos++;
        while (is_redir_tok(peek_tok(ps)->type) && ps->status == PARSE_OK) {
            redir_append(&node->redirs, parse_redir(ps));
        }
        return node;
    }
    if (is_word(t, "if"))    node = parse_if(ps);
    else if (is_word(t, "while")) node = parse_while_until(ps, ND_WHILE);
    else if (is_word(t, "until")) node = parse_while_until(ps, ND_UNTIL);
    else if (is_word(t, "for"))   node = parse_for(ps);
    else if (is_word(t, "case"))  node = parse_case(ps);

    if (node) {
        while (is_redir_tok(peek_tok(ps)->type) && ps->status == PARSE_OK) {
            redir_append(&node->redirs, parse_redir(ps));
        }
        return node;
    }

    /* Function definition: name () compound_cmd */
    if (t->type == TOK_WORD && sh_is_valid_ident(t->text) &&
        peek_tok_n(ps, 1)->type == TOK_LPAREN &&
        peek_tok_n(ps, 2)->type == TOK_RPAREN) {
        node = ast_new(ND_FUNC);
        node->func_name = strdup(t->text);
        ps->pos += 3;
        skip_nl(ps);
        node->body = parse_command(ps);
        if (!node->body) parse_fail(ps, "expected function body", 1);
        return node;
    }

    /* Simple command: interleaved assignments, words, redirections */
    strvec_t assigns, args;
    sv_init(&assigns);
    sv_init(&args);
    redir_t *redirs = (redir_t *)0;
    int seen_cmd = 0;

    while (ps->status == PARSE_OK) {
        tok_t *ct = peek_tok(ps);
        if (is_redir_tok(ct->type)) {
            redir_append(&redirs, parse_redir(ps));
        } else if (ct->type == TOK_WORD) {
            if (!seen_cmd && sh_is_assign(ct->text)) {
                sv_push_dup(&assigns, ct->text);
            } else {
                seen_cmd = 1;
                sv_push_dup(&args, ct->text);
            }
            ps->pos++;
        } else {
            break;
        }
    }

    if (assigns.len == 0 && args.len == 0 && !redirs) {
        sv_free(&assigns);
        sv_free(&args);
        return (ast_t *)0;
    }
    node = ast_new(ND_CMD);
    node->assigns = assigns.items;
    node->nassigns = assigns.len;
    node->args = args.items;
    node->nargs = args.len;
    node->redirs = redirs;
    return node;
}

static ast_t *parse_command(parser_t *ps) {
    return parse_compound_or_simple(ps);
}

static ast_t *parse_pipeline(parser_t *ps) {
    int neg = 0;
    while (is_word(peek_tok(ps), "!")) { neg = !neg; ps->pos++; }
    ast_t *left = parse_command(ps);
    if (!left) return (ast_t *)0;
    while (ps->status == PARSE_OK && peek_tok(ps)->type == TOK_PIPE) {
        ps->pos++;
        skip_nl(ps);
        ast_t *right = parse_command(ps);
        if (!right) { parse_fail(ps, "expected command after '|'", 1); ast_free(left); return (ast_t *)0; }
        ast_t *pn = ast_new(ND_PIPE);
        pn->left = left;
        pn->right = right;
        left = pn;
    }
    if (neg) {
        ast_t *nn = ast_new(ND_NOT);
        nn->left = left;
        return nn;
    }
    return left;
}

static ast_t *parse_and_or(parser_t *ps) {
    ast_t *left = parse_pipeline(ps);
    if (!left) return (ast_t *)0;
    while (ps->status == PARSE_OK) {
        int tt = peek_tok(ps)->type;
        if (tt != TOK_AND_IF && tt != TOK_OR_IF) break;
        ps->pos++;
        skip_nl(ps);
        ast_t *right = parse_pipeline(ps);
        if (!right) { parse_fail(ps, "expected command after &&/||", 1); ast_free(left); return (ast_t *)0; }
        ast_t *n = ast_new((tt == TOK_AND_IF) ? ND_AND : ND_OR);
        n->left = left;
        n->right = right;
        left = n;
    }
    return left;
}

static ast_t *parse_list(parser_t *ps, int stop_at_end) {
    skip_nl(ps);
    ast_t *acc = (ast_t *)0;
    while (ps->status == PARSE_OK) {
        tok_t *t = peek_tok(ps);
        if (t->type == TOK_EOF) break;
        if (stop_at_end && is_list_end(t)) break;
        ast_t *item = parse_and_or(ps);
        if (!item) {
            if (ps->status == PARSE_OK) {
                parse_fail(ps, "unexpected token", 0);
            }
            break;
        }
        int sep = peek_tok(ps)->type;
        if (sep == TOK_AMP) {
            ps->pos++;
            ast_t *bg = ast_new(ND_BG);
            bg->left = item;
            item = bg;
            skip_nl(ps);
        } else if (sep == TOK_SEMI || sep == TOK_NEWLINE) {
            ps->pos++;
            skip_nl(ps);
        }
        if (!acc) acc = item;
        else {
            ast_t *s = ast_new(ND_SEMI);
            s->left = acc;
            s->right = item;
            acc = s;
        }
        if (sep != TOK_AMP && sep != TOK_SEMI && sep != TOK_NEWLINE) break;
    }
    return acc;
}

int parse_tokens(tokvec_t *tv, ast_t **out_ast, int interactive) {
    parser_t ps;
    ps.tv = tv;
    ps.pos = 0;
    ps.interactive = interactive;
    ps.status = PARSE_OK;
    ast_t *root = parse_list(&ps, 0);
    if (ps.status == PARSE_OK && peek_tok(&ps)->type != TOK_EOF) {
        parse_fail(&ps, "unexpected token", 0);
    }
    if (ps.status != PARSE_OK) {
        ast_free(root);
        *out_ast = (ast_t *)0;
        return ps.status;
    }
    *out_ast = root;
    return PARSE_OK;
}
