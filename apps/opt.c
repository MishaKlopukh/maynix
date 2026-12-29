/* MAYNIX Userspace App: opt.c (-O0 vs -O2 optimizer benchmark) */
#ifdef __MCC__
#include <mexe_sys.h>
#endif
#define N 8
int g_arr[8];

int main() {
    int i;
    int s = 0;
    for (i = 0; i < N; i++) {
        g_arr[i] = (i * 4) + (2 + 3 * 2);
    }
    for (i = 0; i < N; i++) {
        s += g_arr[i];
    }
    putint(s);
    putc(10);
    return s;
}
