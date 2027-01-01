#include "../include/libc/stdio.h"
#include "../include/libc/string.h"
#include "../include/libc/unistd.h"
#include "../include/maynix/service.h"

static svc_message_t message;
int main(void) {
    int argc = u_argc(), op = 0, ticket, start, r;
    char *cmd = argc > 1 ? u_argv(1) : "status";
    if (!strcmp(cmd, "status")) op = SVC_STATUS;
    else if (!strcmp(cmd, "start")) op = SVC_START;
    else if (!strcmp(cmd, "stop")) op = SVC_STOP;
    else if (!strcmp(cmd, "restart")) op = SVC_RESTART;
    else if (!strcmp(cmd, "profile")) op = SVC_PROFILE;
    else if (!strcmp(cmd, "priority")) op = SVC_PRIORITY;
    if (op == SVC_PRIORITY && argc == 4) {
        char *p = u_argv(3);
        if (!strcmp(p, "high")) message.result = 0;
        else if (!strcmp(p, "normal")) message.result = 1;
        else if (!strcmp(p, "low")) message.result = 2;
        else op = 0;
    }
    if (!op || argc > (op == SVC_PRIORITY ? 4 : 3) ||
        (op == SVC_PRIORITY && argc != 4) || (op >= SVC_START && op <= SVC_RESTART && argc != 3) ||
        (op == SVC_PROFILE && argc > 2) || (argc == 3 && strlen(u_argv(2)) >= SVC_NAME)) {
        puts("usage: svc [status [name] | start name | stop name | restart name | profile | priority name high|normal|low]\n");
        return 2;
    }
    message.command = op;
    if (argc >= 3) {
        if (strlen(u_argv(2)) >= SVC_NAME) return 2;
        strcpy(message.name, u_argv(2));
    }
    start = u_ticks();
    do {
        ticket = syscall(SYS_SERVICE, SVC_SUBMIT, (int)&message, 0);
        if (ticket != -16) break;
        usleep(20000);
    } while (((u_ticks() - start) & 0x3FFFFFFF) < SVC_RPC_TIMEOUT / 2);
    if (ticket < 0) { printf("svc: supervisor unavailable or busy (%d)\n", ticket); return 1; }
    do {
        r = syscall(SYS_SERVICE, SVC_RESULT, (int)&message, ticket);
        if (r == 0) { puts(message.text); return message.result; }
        if (r != -11) break;
        usleep(20000);
    } while (((u_ticks() - start) & 0x3FFFFFFF) < SVC_RPC_TIMEOUT / 2);
    syscall(SYS_SERVICE, SVC_CANCEL, 0, ticket);
    puts("svc: supervisor request timed out\n");
    return 1;
}
