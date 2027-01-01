/* MAYNIX Userspace App: bank.c (MAYN32 banked memory provisioning) */
#ifdef __MCC__
#include <unistd.h>
#include <stdio.h>
#endif
int main() {
    int b = bank_alloc();
    int p = bank_map(1, b);
    int i;
    int s = 0;
    for (i = 0; i < 16; i++) {
        *(int *)(p + i) = i * i;
    }
    for (i = 0; i < 16; i++) {
        s += *(int *)(p + i);
    }
    bank_free(b);
    u_putint(s);
    putchar(10);
    return s;
}
