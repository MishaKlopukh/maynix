/* MAYNIX Userspace App: full_c.c (preprocessor, struct, ptr, enum, sizeof, switch, do-while, ?:) */
#ifdef __MCC__
#include <unistd.h>
#include <stdio.h>
#endif
#include "/etc/defs.h"
typedef struct {
    int x;
    int y;
} pt;
enum { K = 5 };
int g[] = { 1, 2, 3 };

int main() {
    pt p;
    pt *q = &p;
    p.x = BASE;
    q->y = K + sizeof(pt);
    int r = 0;
    int i = 0;
    do {
        r += g[i++];
    } while (i < 3);
    switch (r) {
        case 6:
            r += q->x + q->y;
            break;
        default:
            r = 0;
    }
    r = (r > 20 && 1) ? r : 0;
    u_putint(r);
    putchar(10);
    return r;
}
