#define SSH_HOST_TEST 1
#define main remote_main
#include "../user/ssh.c"
#undef main
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    host_argc = argc; host_argv = argv; signal(SIGPIPE, SIG_IGN);
    return remote_main();
}
