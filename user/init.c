/* PID 0: boot scripts, console recovery and bounded service supervision. */
#include "../include/libc/stdio.h"
#include "../include/libc/string.h"
#include "../include/libc/unistd.h"
#include "../include/maynix/service.h"

#define RESTART_NEVER 0
#define RESTART_FAILURE 1
#define RESTART_ALWAYS 2
#define STOP_GRACE 5000000
#define BACKOFF_MIN 1000000
#define BACKOFF_MAX 32000000
#define STABLE_TIME 60000000
#define POLL_TIME 20000
#define MAX_ARGS 12
#define LINE_CAP 224

typedef struct {
    char name[SVC_NAME], profiles[32], line[LINE_CAP];
    char *argv[MAX_ARGS];
    int policy, priority, desired, pid, stopping, killed, retry;
    int last_status, starts, delay, since, started;
} service_t;

static service_t services[SVC_MAX];
static int count, shutting_down, console_pid = -1;
static char profile[16] = "console";
static svc_message_t request;

static int control(int op, int a1, int a2) {
    return syscall(SYS_SERVICE, op, a1, a2);
}
static int elapsed(int since, int duration) {
    return ((u_ticks() - since) & 0x3FFFFFFF) >= duration;
}
static int start_shell(char *arg) {
    char *av[3];
    av[0] = "/bin/sh"; av[1] = arg; av[2] = (char *)0;
    return spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT | SPAWN_CORE0);
}
/* Reject oversized lines rather than executing a truncated command. */
static int line_read(int fd, char *line, int cap) {
    int n = 0, over = 0, got = 0;
    char c;
    while (read(fd, &c, 1) == 1) {
        got = 1;
        if (c == '\n') break;
        if (n < cap - 1) line[n++] = c; else over = 1;
    }
    line[n] = 0;
    return over ? -1 : got;
}
static char *token(char **cursor) {
    char *p = *cursor;
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    if (!*p || *p == '#') { *cursor = p; return (char *)0; }
    char *out = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r') p++;
    if (*p) *p++ = 0;
    *cursor = p;
    return out;
}
static int valid_name(char *s) {
    int n = 0;
    while (s[n]) {
        char c = s[n++];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
    }
    return n > 0 && n < SVC_NAME;
}
static int parse_priority(char *name) {
    if (!strcmp(name, "high")) return 0;
    if (!strcmp(name, "normal")) return 1;
    if (!strcmp(name, "low")) return 2;
    return -1;
}
static char *priority_name(int value) {
    return value == 0 ? "high" : value == 2 ? "low" : "normal";
}
static int profile_has(char *list, char *name) {
    int len = strlen(name);
    while (*list) {
        int n = 0;
        while (list[n] && list[n] != ',') n++;
        if (n == len && strncmp(list, name, n) == 0) return 1;
        list += n;
        if (*list) list++;
    }
    return 0;
}
static void load_config(void) {
    char line[LINE_CAP];
    char selected[16] = "auto";
    int fd = open("/etc/init.conf", O_RDONLY), r;
    if (fd >= 0) {
        while ((r = line_read(fd, line, LINE_CAP)) != 0) {
            char *p = line, *key, *value;
            if (r < 0) { puts("init: oversized init.conf line\n"); continue; }
            key = token(&p); if (!key) continue;
            value = token(&p);
            if (strcmp(key, "profile") || !value || strlen(value) >= 16 || token(&p)) {
                puts("init: invalid init.conf line\n"); continue;
            }
            strcpy(selected, value);
        }
        close(fd);
    }
    hwinfo_t hw;
    hwinfo(&hw);
    if (!strcmp(selected, "auto")) strcpy(profile, hw.has_fb && hw.has_ps2 ? "gui" : "console");
    else if (!strcmp(selected, "console") || !strcmp(selected, "gui") || !strcmp(selected, "rescue")) strcpy(profile, selected);
    else puts("init: invalid profile, using console\n");
    if (!strcmp(profile, "gui") && (!hw.has_fb || !hw.has_ps2)) {
        puts("init: GUI hardware unavailable, using console\n"); strcpy(profile, "console");
    }
    printf("init: profile %s\n", profile);
    fd = open("/etc/services.conf", O_RDONLY);
    if (fd < 0) { puts("init: no /etc/services.conf\n"); return; }
    while ((r = line_read(fd, line, LINE_CAP)) != 0) {
        char *p = line, *name, *profiles, *policy, *arg;
        int i, argc = 0, bad = 0, restart;
        if (r < 0) { puts("init: oversized service line\n"); continue; }
        name = token(&p); if (!name) continue;
        profiles = token(&p); policy = token(&p);
        if (!valid_name(name) || !profiles || strlen(profiles) >= 32 || !policy || count == SVC_MAX) {
            puts("init: invalid service definition\n"); continue;
        }
        if (!strcmp(policy, "always")) restart = RESTART_ALWAYS;
        else if (!strcmp(policy, "failure")) restart = RESTART_FAILURE;
        else if (!strcmp(policy, "never")) restart = RESTART_NEVER;
        else { puts("init: invalid restart policy\n"); continue; }
        if (strcmp(profiles, "off") && strcmp(profiles, "all") && strcmp(profiles, "console") &&
            strcmp(profiles, "gui") && strcmp(profiles, "console,gui") && strcmp(profiles, "gui,console")) {
            puts("init: invalid service profiles\n"); continue;
        }
        for (i = 0; i < count; i++) if (!strcmp(name, services[i].name)) bad = 1;
        if (bad) { puts("init: duplicate service name\n"); continue; }
        service_t *s = &services[count];
        memset(s, 0, sizeof(*s));
        strcpy(s->name, name); strcpy(s->profiles, profiles);
        strcpy(s->line, p); p = s->line;
        s->priority = 1;
        arg = token(&p);
        if (arg && !strncmp(arg, "priority=", 9)) {
            s->priority = parse_priority(arg + 9);
            arg = token(&p);
        }
        if (arg) s->argv[argc++] = arg;
        while ((arg = token(&p)) != (char *)0) {
            if (argc >= MAX_ARGS - 1) { bad = 1; break; }
            s->argv[argc++] = arg;
        }
        if (bad || s->priority < 0 || !argc || s->argv[0][0] != '/') { puts("init: invalid service command/priority\n"); continue; }
        s->argv[argc] = (char *)0;
        s->policy = restart; s->pid = -1; s->delay = BACKOFF_MIN;
        count++;
    }
    close(fd);
}
static int group_count(int i) { return control(SVC_GROUP_COUNT, i + 1, 0); }
static void group_signal(int i, int sig) { control(SVC_GROUP_SIGNAL, i + 1, sig); }
static void begin_stop(int i) {
    service_t *s = &services[i];
    if (!s->stopping) {
        s->stopping = 1; s->killed = 0; s->since = u_ticks();
        group_signal(i, 15);
        group_signal(i, 18); /* let a stopped process handle SIGTERM */
    }
}
static void schedule_retry(service_t *s) {
    s->retry = 1; s->since = u_ticks();
    printf("init: %s backoff %d cycles\n", s->name, s->delay);
}
static void start_service(int i) {
    service_t *s = &services[i];
    int saved[3], fd, k, ok = 1;
    char path[64];
    for (k = 0; k < 3; k++) saved[k] = dup(k);
    for (k = 0; k < 3; k++) if (saved[k] < 0) ok = 0;
    if (ok) {
        fd = open("/dev/null", O_RDONLY);
        if (fd < 0) ok = 0;
        else { dup2(fd, 0); close(fd); }
        snprintf(path, sizeof(path), "/tmp/%s.log", s->name);
        fd = open(path, O_WRONLY | O_CREAT | O_APPEND);
        if (fd < 0) ok = 0;
        else { dup2(fd, 1); dup2(fd, 2); close(fd); }
    }
    s->pid = ok ? spawn(s->argv[0], s->argv, SPAWN_SERVICE | ((i + 1) << 8) | (s->priority << 16)) : -1;
    for (k = 0; k < 3; k++) if (saved[k] >= 0) { dup2(saved[k], k); close(saved[k]); }
    s->retry = 0;
    if (s->pid < 0) {
        s->last_status = s->pid;
        printf("init: cannot start %s (%d)\n", s->name, s->pid);
        s->pid = -1;
        if (s->policy == RESTART_NEVER) s->desired = 0;
        else schedule_retry(s);
    } else {
        s->started = u_ticks(); s->starts++;
        printf("init: started %s pid %d\n", s->name, s->pid);
    }
}
static void service_exit(int pid, int status) {
    int i;
    for (i = 0; i < count; i++) {
        service_t *s = &services[i];
        if (s->pid != pid) continue;
        s->pid = -1; s->last_status = status;
        printf("init: %s exited status %d\n", s->name, status);
        if (!s->stopping) {
            if (elapsed(s->started, STABLE_TIME)) s->delay = BACKOFF_MIN;
            if (s->policy == RESTART_NEVER || (s->policy == RESTART_FAILURE && status == 0)) s->desired = 0;
            s->retry = s->desired;
            begin_stop(i); /* collect surviving descendants before restarting */
        }
    }
}
static void advance_services(void) {
    int i;
    for (i = 0; i < count; i++) {
        service_t *s = &services[i];
        if (s->stopping) {
            if (group_count(i) == 0 && s->pid < 0) {
                s->stopping = 0;
                if (s->desired && s->retry) schedule_retry(s);
            } else if (!s->killed && elapsed(s->since, STOP_GRACE)) {
                printf("init: killing %s after grace period\n", s->name);
                group_signal(i, 9); s->killed = 1;
            }
        }
        if (s->stopping || s->pid > 0 || !s->desired || shutting_down) continue;
        if (s->retry) {
            if (!elapsed(s->since, s->delay)) continue;
            if (s->delay < BACKOFF_MAX) s->delay *= 2;
        }
        start_service(i);
    }
}
static void handle_request(void) {
    int ticket = control(SVC_TAKE, (int)&request, 0), i, pos = 0;
    if (ticket <= 0) return;
    int priority = request.result;
    request.result = 0; request.text[0] = 0;
    if (request.command == SVC_PROFILE) {
        snprintf(request.text, SVC_TEXT, "profile %s\n", profile);
    } else if (request.command == SVC_STATUS) {
        int found = 0;
        pos = snprintf(request.text, SVC_TEXT, "profile %s\nNAME STATE PID STARTS STATUS BOOT PRIORITY\n", profile);
        for (i = 0; i < count; i++) {
            service_t *s = &services[i];
            if (request.name[0] && strcmp(request.name, s->name)) continue;
            found = 1;
            char *state = s->stopping ? "stopping" : s->pid > 0 ? "running" : s->desired ? "backoff" : "stopped";
            if (pos < SVC_TEXT - 128)
                pos += snprintf(request.text + pos, SVC_TEXT - pos, "%s %s %d %d %d %s %s\n", s->name, state, s->pid, s->starts, s->last_status, s->profiles, priority_name(s->priority));
        }
        if (!found && request.name[0]) {
            request.result = 1; strcpy(request.text, "svc: unknown service\n");
        }
    } else {
        for (i = 0; i < count; i++) if (!strcmp(request.name, services[i].name)) break;
        if (i == count) {
            request.result = 1; strcpy(request.text, "svc: unknown service\n");
        } else {
            service_t *s = &services[i];
            if (request.command == SVC_PRIORITY && priority >= 0 && priority <= 2) {
                s->priority = priority;
                control(SVC_GROUP_PRIORITY, i + 1, priority);
            } else if (request.command == SVC_STOP) {
                s->desired = 0; s->retry = 0; begin_stop(i);
            } else if (request.command == SVC_START || request.command == SVC_RESTART) {
                hwinfo_t hw; hwinfo(&hw);
                if (!strcmp(s->name, "wm") && (!hw.has_fb || !hw.has_ps2)) {
                    request.result = 1; strcpy(request.text, "svc: graphics/input unavailable\n");
                } else {
                    s->desired = 1;
                    if (request.command == SVC_RESTART || s->pid < 0) {
                        s->retry = 0; s->delay = BACKOFF_MIN;
                        if (s->pid > 0 || s->stopping) begin_stop(i);
                    }
                }
            } else { request.result = 1; strcpy(request.text, "svc: invalid command\n"); }
            if (!request.result) snprintf(request.text, SVC_TEXT, "%s: request accepted\n", s->name);
        }
    }
    control(SVC_REPLY, (int)&request, ticket);
}
static void signal_all(int sig) {
    /* Snapshot first: killing a process changes enumeration indices. */
    static int pids[1100]; /* 1024 PCBs plus SMP and nested executable slots */
    int n = 0, i;
    procinfo_t p;
    for (i = 0; i < 1100 && proc_info(i, &p) == 0; i++)
        if (p.pid > 0) pids[n++] = p.pid;
    for (i = 0; i < n; i++) kill(pids[i], sig);
}
static int console_only(void) {
    int status, pid, shell = start_shell("/etc/rc");
    if (shell >= 0) {
        do { pid = waitpid(shell, &status, 0); } while (pid == -4);
    }
    for (;;) {
        shell = start_shell("-i");
        if (shell >= 0) {
            do { pid = waitpid(-1, &status, 0); } while (pid != shell && pid != -10);
        }
        usleep(1000000);
    }
    return 0;
}
int main(void) {
    if (getpid() != 0) { puts("init: must be started by the kernel\n"); return 1; }
    load_config();
    if (control(SVC_REGISTER, 0, 0) < 0) {
        puts("init: supervisor unavailable, using console recovery\n");
        return console_only();
    }
    int rc_pid = !strcmp(profile, "rescue") ? -1 : start_shell("/etc/rc");
    int boot_done = 0, shutdown_since = 0, shutdown_killed = 0, shell_since = u_ticks();
    for (;;) {
        int pid, status;
        while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
            if (pid == rc_pid) { rc_pid = -1; puts("init: /etc/rc completed\n"); }
            if (pid == console_pid) { console_pid = -1; shell_since = u_ticks(); }
            service_exit(pid, status);
        }
        if (!shutting_down && control(SVC_SHUTTING_DOWN, 0, 0) > 0) {
            int i;
            shutting_down = 1; shutdown_since = u_ticks();
            puts("init: shutting down\n");
            for (i = 0; i < count; i++) { services[i].desired = 0; begin_stop(i); }
            signal_all(15); signal_all(18);
        }
        if (shutting_down) {
            if (!shutdown_killed && elapsed(shutdown_since, STOP_GRACE)) {
                puts("init: shutdown grace expired\n"); signal_all(9); shutdown_killed = 1;
            }
            procinfo_t p;
            if (proc_info(1, &p) < 0) {
                sync(); puts("init: shutdown complete\n"); sys_halt(); return 0;
            }
        } else {
            if (rc_pid < 0 && !boot_done) {
                int i; boot_done = 1;
                if (strcmp(profile, "rescue")) for (i = 0; i < count; i++) {
                    service_t *s = &services[i];
                    if (!strcmp(s->profiles, "all") || profile_has(s->profiles, profile)) s->desired = 1;
                }
            }
            handle_request();
            if (boot_done && console_pid < 0 && elapsed(shell_since, 100000)) {
                console_pid = start_shell("-i"); shell_since = u_ticks();
                if (console_pid < 0) puts("init: cannot start console shell\n");
            }
        }
        advance_services();
        usleep(POLL_TIME);
    }
}
