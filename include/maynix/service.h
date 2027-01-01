#ifndef MAYNIX_SERVICE_H
#define MAYNIX_SERVICE_H

/* Bounded init RPC. Payloads are copied; no user pointers survive a syscall. */
#define SVC_MAX 16
#define SVC_NAME 24
#define SVC_TEXT 1536
#define SVC_REGISTER 0
#define SVC_SUBMIT 1
#define SVC_RESULT 2
#define SVC_TAKE 3
#define SVC_REPLY 4
#define SVC_SHUTTING_DOWN 5
#define SVC_GROUP_COUNT 6
#define SVC_GROUP_SIGNAL 7
#define SVC_CANCEL 8
#define SVC_GROUP_PRIORITY 9

#define SVC_STATUS 1
#define SVC_START 2
#define SVC_STOP 3
#define SVC_RESTART 4
#define SVC_PROFILE 5
#define SVC_PRIORITY 6

#define SVC_RPC_TIMEOUT 100000000

typedef struct {
    int command;
    int result;
    char name[SVC_NAME];
    char text[SVC_TEXT];
} svc_message_t;

#endif
