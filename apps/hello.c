/* MAYNIX Userspace App: hello.c */
#ifdef __MCC__
#include <unistd.h>
#include <stdio.h>
#endif
int main() {
    puts("Hello from MAYNIX!\n");
    return 0;
}
