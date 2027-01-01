/* MAYNIX Userspace App: fib.c (recursive multi-function) */
#ifdef __MCC__
#include <unistd.h>
#include <stdio.h>
#endif
int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main() {
    int r = fib(10);
    u_putint(r);
    putchar(10);
    return r;
}
