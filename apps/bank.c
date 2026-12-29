/* MAYNIX Userspace App: bank.c (MAYN32 banked memory provisioning) */
#ifdef __MCC__
#include <mexe_sys.h>
#endif
int main() {
    int b = bank_alloc();
    int p = bank_map(1, b);
    int i;
    int s = 0;
    for (i = 0; i < 16; i++) {
        poke(p + i, i * i);
    }
    for (i = 0; i < 16; i++) {
        s += peek(p + i);
    }
    bank_free(b);
    putint(s);
    putc(10);
    return s;
}
