/* ============================================================================
 * MAYNIX POSIX Userspace Support Library (libc/posix.c)
 *   Linked into userspace MEX2 binaries (zero kernel LRAM cost).
 * ============================================================================ */

#include "../include/libc/errno.h"
#include "../include/libc/wait.h"
#include "../include/libc/dirent.h"
#include "../include/libc/fnmatch.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/stdio.h"
#include "../include/libc/string.h"
#include "../include/libc/unistd.h"

int errno;

const char *strerror(int err) {
    if (err < 0) err = -err;
    switch (err) {
        case 0:       return "Success";
        case EPERM:   return "Operation not permitted";
        case ENOENT:  return "No such file or directory";
        case ESRCH:   return "No such process";
        case EINTR:   return "Interrupted system call";
        case EIO:     return "I/O error";
        case ENOEXEC: return "Exec format error";
        case EBADF:   return "Bad file descriptor";
        case ECHILD:  return "No child processes";
        case EAGAIN:  return "Resource temporarily unavailable";
        case ENOMEM:  return "Out of memory";
        case EACCES:  return "Permission denied";
        case EEXIST:  return "File exists";
        case ENOTDIR: return "Not a directory";
        case EISDIR:  return "Is a directory";
        case EINVAL:  return "Invalid argument";
        case ENFILE:  return "File table overflow";
        case EMFILE:  return "Too many open files";
        case ENOSPC:  return "No space left on device";
        case EPIPE:   return "Broken pipe";
        case ERANGE:  return "Numerical result out of range";
        case ENOSYS:  return "Function not implemented";
        case ELOOP:   return "Too many levels of symbolic links";
        default:      return "Unknown error";
    }
}

void perror(const char *prefix) {
    if (prefix && prefix[0]) {
        dprintf(STDERR_FILENO, "%s: %s\n", prefix, strerror(errno));
    } else {
        dprintf(STDERR_FILENO, "%s\n", strerror(errno));
    }
}

int wait(int *status) {
    return waitpid(-1, status, 0);
}

DIR *opendir(const char *path) {
    if (!path || !path[0]) path = ".";
    mstat_t st;
    if (stat(path, &st) < 0) { errno = ENOENT; return (DIR *)0; }
    if (st.type != FT_DIR) { errno = ENOTDIR; return (DIR *)0; }
    DIR *d = (DIR *)malloc((int)sizeof(DIR));
    if (!d) { errno = ENOMEM; return (DIR *)0; }
    strncpy(d->path, path, 128);
    d->idx = 0;
    return d;
}

struct dirent *readdir(DIR *dir) {
    if (!dir) { errno = EBADF; return (struct dirent *)0; }
    mstat_t st;
    char nm[24];
    nm[0] = 0;
    if (readdir_at(dir->path, dir->idx, nm, &st) < 0) return (struct dirent *)0;
    dir->idx++;
    dir->cur.d_ino = st.ino;
    dir->cur.d_type = st.type;
    dir->cur.d_size = st.size;
    strncpy(dir->cur.d_name, nm, 24);
    return &dir->cur;
}

int closedir(DIR *dir) {
    if (!dir) return -1;
    free(dir);
    return 0;
}

static int fnm_match_class(const char **pp, int ch, int noesc) {
    const char *p = *pp;
    int neg = 0, matched = 0;
    if (*p == '!' || *p == '^') { neg = 1; p++; }
    int first = 1;
    while (*p && (*p != ']' || first)) {
        first = 0;
        int c1 = *p++;
        if (!noesc && c1 == '\\' && *p) c1 = *p++;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            int c2 = *p++;
            if (!noesc && c2 == '\\' && *p) c2 = *p++;
            if (ch >= c1 && ch <= c2) matched = 1;
        } else {
            if (ch == c1) matched = 1;
        }
    }
    if (*p != ']') return -1;
    *pp = p + 1;
    return (matched ^ neg) ? 1 : 0;
}

static int fnm_rec(const char *p, const char *s, int flags, const char *s_start) {
    int noesc = (flags & FNM_NOESCAPE);
    int pathn = (flags & FNM_PATHNAME);
    int period = (flags & FNM_PERIOD);
    while (*p) {
        if (*p == '*') {
            while (*p == '*') p++;
            if (period && *s == '.' && (s == s_start || (pathn && s[-1] == '/'))) {
                return 1;
            }
            if (!*p) {
                if (!pathn) return 0;
                return (strchr(s, '/') < 0) ? 0 : 1;
            }
            while (*s) {
                if (fnm_rec(p, s, flags & ~FNM_PERIOD, s_start) == 0) return 0;
                if (pathn && *s == '/') return 1;
                s++;
            }
            return fnm_rec(p, s, flags & ~FNM_PERIOD, s_start);
        }
        if (!*s) return 1;
        if (*p == '?') {
            if (pathn && *s == '/') return 1;
            if (period && *s == '.' && (s == s_start || (pathn && s[-1] == '/'))) return 1;
            p++; s++;
        } else if (*p == '[') {
            if (pathn && *s == '/') return 1;
            if (period && *s == '.' && (s == s_start || (pathn && s[-1] == '/'))) return 1;
            const char *np = p + 1;
            int r = fnm_match_class(&np, *s, noesc);
            if (r < 0) {
                if (*s != '[') return 1;
                p++; s++;
            } else {
                if (!r) return 1;
                p = np; s++;
            }
        } else if (!noesc && *p == '\\' && p[1]) {
            p++;
            if (*p != *s) return 1;
            p++; s++;
        } else {
            if (*p != *s) return 1;
            p++; s++;
        }
    }
    return (*s == 0) ? 0 : 1;
}

int fnmatch(const char *pattern, const char *string, int flags) {
    if (!pattern || !string) return 1;
    return fnm_rec(pattern, string, flags, string);
}
