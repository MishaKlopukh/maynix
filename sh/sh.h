#ifndef MAYNIX_SH_H
#define MAYNIX_SH_H

#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/unistd.h"
#include "../include/libc/ctype.h"
#include "../include/libc/errno.h"
#include "../include/libc/wait.h"
#include "../include/libc/signal.h"
#include "../include/libc/dirent.h"
#include "../include/libc/fnmatch.h"
#include "../include/libc/fcntl.h"

/* Internal quote sentinel markers emitted by lex.c and consumed by expand.c */
#define Q_ESC  1
#define Q_DQ   2

/* Dynamic string buffer (heap-allocated to keep MAYN stack small) */
typedef struct {
    char *data;
    int len;
    int cap;
} sbuf_t;

void  sb_init(sbuf_t *sb);
void  sb_free(sbuf_t *sb);
void  sb_reserve(sbuf_t *sb, int need);
void  sb_putc(sbuf_t *sb, int c);
void  sb_puts(sbuf_t *sb, const char *s);
void  sb_putn(sbuf_t *sb, const char *s, int n);
void  sb_putint(sbuf_t *sb, int v);
char *sb_take(sbuf_t *sb);

/* Dynamic string vector */
typedef struct {
    char **items;
    int len;
    int cap;
} strvec_t;

void sv_init(strvec_t *sv);
void sv_free(strvec_t *sv);
void sv_push(strvec_t *sv, char *owned);
void sv_push_dup(strvec_t *sv, const char *s);

/* Token types */
enum {
    TOK_EOF = 0,
    TOK_NEWLINE,
    TOK_WORD,
    TOK_IO_NUM,
    TOK_SEMI,       /* ; */
    TOK_DSEMI,      /* ;; */
    TOK_AMP,        /* & */
    TOK_PIPE,       /* | */
    TOK_AND_IF,     /* && */
    TOK_OR_IF,      /* || */
    TOK_LPAREN,     /* ( */
    TOK_RPAREN,     /* ) */
    TOK_LESS,       /* < */
    TOK_GREAT,      /* > */
    TOK_DGREAT,     /* >> */
    TOK_DLESS,      /* << */
    TOK_DLESSDASH,  /* <<- */
    TOK_TLESS,      /* <<< */
    TOK_GREATAND,   /* >& */
    TOK_ANDGREAT    /* &> */
};

typedef struct {
    int type;
    char *text;     /* word text, io number text, or heredoc delim */
    char *hd_body;  /* populated for << / <<- */
    int hd_quoted;  /* 1 if heredoc delim was quoted (no expansion) */
} tok_t;

typedef struct {
    tok_t *items;
    int len;
    int cap;
} tokvec_t;

#define LEX_OK         0
#define LEX_INCOMPLETE 1
#define LEX_ERROR      2

int  lex_tokenize(const char *src, tokvec_t *out, int interactive);
void tv_free(tokvec_t *tv);

/* Redirection */
enum {
    RD_IN = 1,      /* < */
    RD_OUT,         /* > */
    RD_APP,         /* >> */
    RD_DUP_OUT,     /* n>&m */
    RD_BOTH,        /* &> */
    RD_HEREDOC,     /* << / <<- */
    RD_HERESTR      /* <<< */
};

typedef struct redir {
    int fd;
    int kind;
    char *target;
    int quoted;
    struct redir *next;
} redir_t;

/* AST nodes */
enum {
    ND_CMD = 1,
    ND_PIPE,
    ND_AND,
    ND_OR,
    ND_SEMI,
    ND_BG,
    ND_NOT,
    ND_SUBSHELL,
    ND_GROUP,
    ND_IF,
    ND_WHILE,
    ND_UNTIL,
    ND_FOR,
    ND_CASE,
    ND_FUNC
};

typedef struct case_item {
    char **pats;
    int npats;
    struct ast *body;
    struct case_item *next;
} case_item_t;

typedef struct ast {
    int kind;
    int refcnt;
    redir_t *redirs;
    /* ND_CMD */
    char **assigns;
    int nassigns;
    char **args;
    int nargs;
    /* ND_PIPE, ND_AND, ND_OR, ND_SEMI, ND_BG, ND_NOT, ND_SUBSHELL, ND_GROUP */
    struct ast *left;
    struct ast *right;
    /* ND_IF, ND_WHILE, ND_UNTIL */
    struct ast *cond;
    struct ast *then_b;
    struct ast *else_b;
    /* ND_FOR */
    char *for_var;
    char **for_words;
    int nfor_words;
    struct ast *body;
    /* ND_CASE */
    char *case_word;
    case_item_t *cases;
    /* ND_FUNC */
    char *func_name;
} ast_t;

#define PARSE_OK         0
#define PARSE_INCOMPLETE 1
#define PARSE_ERROR      2

ast_t *ast_ref(ast_t *n);
void   ast_free(ast_t *n);
int    parse_tokens(tokvec_t *tv, ast_t **out_ast, int interactive);

/* Shell variables, functions, aliases, jobs */
typedef struct sh_var {
    char *name;
    char *val;
    int exported;
    int scope_depth;
    struct sh_var *next;
} sh_var_t;

typedef struct sh_func {
    char *name;
    ast_t *body;
    struct sh_func *next;
} sh_func_t;

typedef struct sh_alias {
    char *name;
    char *val;
    struct sh_alias *next;
} sh_alias_t;

#define SH_MAX_JOBS  16
#define SH_HIST_MAX  64

typedef struct {
    int id;
    int pid;
    int state;  /* 0=free, 1=running, 2=done */
    int rc;
    int notified;
    char cmd[64];
} sh_job_t;

typedef struct sh_state {
    sh_var_t   *vars;
    sh_func_t  *funcs;
    sh_alias_t *aliases;
    sh_job_t    jobs[SH_MAX_JOBS];
    int         next_job_id;
    char       *argv0;
    char      **pos_argv;
    int         pos_argc;
    int         last_rc;
    int         last_bg_pid;
    int         scope_depth;
    int         loop_depth;
    int         break_n;
    int         continue_n;
    int         returning;
    int         ret_rc;
    int         exiting;
    int         exit_rc;
    int         opt_errexit;
    int         opt_xtrace;
    int         interactive;
    int         suppress_err;
    char       *history[SH_HIST_MAX];
    int         hist_count;
    int         hist_start;
    int         eval_depth;
    int         alias_depth;
} sh_t;

/* Variable helpers */
const char *sh_var_get(sh_t *sh, const char *name);
void        sh_var_set(sh_t *sh, const char *name, const char *val, int export_fl);
void        sh_var_set_local(sh_t *sh, const char *name, const char *val);
void        sh_var_unset(sh_t *sh, const char *name);
void        sh_scope_push(sh_t *sh);
void        sh_scope_pop(sh_t *sh);
void        sh_var_export_all(sh_t *sh);
void        sh_set_pos_args(sh_t *sh, int argc, char **argv);
int         sh_is_valid_ident(const char *s);
int         sh_is_assign(const char *w);

/* Function & alias helpers */
sh_func_t  *sh_func_find(sh_t *sh, const char *name);
void        sh_func_set(sh_t *sh, const char *name, ast_t *body);
sh_alias_t *sh_alias_find(sh_t *sh, const char *name);
void        sh_alias_set(sh_t *sh, const char *name, const char *val);
int         sh_alias_unset(sh_t *sh, const char *name);

/* Jobs helpers */
int  sh_job_add(sh_t *sh, int pid, const char *cmd);
void sh_reap_jobs(sh_t *sh, int notify);

/* Expansion (expand.c) */
char *sh_expand_single(sh_t *sh, const char *word, int do_tilde);
char *sh_expand_pattern(sh_t *sh, const char *word);
void  sh_expand_words(sh_t *sh, char **words, int nwords, strvec_t *out);
int   sh_eval_arith(sh_t *sh, const char *expr, int *ok);
char *sh_cmd_subst(sh_t *sh, const char *cmd);

/* Evaluation (eval.c) */
int sh_eval_ast(sh_t *sh, ast_t *node);
int sh_run_string(sh_t *sh, const char *src);
int sh_run_script(sh_t *sh, const char *path, int argc, char **argv);

/* Builtins (builtins.c) */
int sh_is_builtin(const char *name);
int sh_run_builtin(sh_t *sh, int argc, char **argv);

/* History & Line editor (lineedit.c) */
void  sh_hist_add(sh_t *sh, const char *line);
char *sh_hist_get(sh_t *sh, int idx);
char *sh_readline(sh_t *sh, const char *prompt, int *eof_out);

/* Shared helpers (main.c) */
char *sh_find_in_path(sh_t *sh, const char *cmd);
void  sh_print_prompt(sh_t *sh, char *buf, int cap);

#endif
