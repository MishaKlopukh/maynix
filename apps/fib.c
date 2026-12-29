/* MAYNIX Userspace App: fib.c (recursive multi-function) */
#ifdef __MCC__
#include <mexe_sys.h>
#endif
int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main() {
    int r = fib(10);
    putint(r);
    putc(10);
    return r;
}
