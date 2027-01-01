#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
int main(void) {
    usleep(200000);
    puts("orphan child survived parent\n");
    return 0;
}
