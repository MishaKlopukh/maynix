#ifndef MAYNIX_KMEM_H
#define MAYNIX_KMEM_H

/* ============================================================================
 * MAYNIX Kernel Heap Allocator (First-Fit with Coalescing)
 * ============================================================================ */

#define KHEAP_WORDS 2048

int g_kheap[KHEAP_WORDS];
int g_kheap_ready;

static void kmem_init(void) {
    g_kheap[0] = KHEAP_WORDS - 2;
    g_kheap[1] = 1; /* free */
    g_kheap_ready = 1;
}

static int *kmalloc(int words) {
    if (!g_kheap_ready) kmem_init();
    if (words <= 0) return (int *)0;
    int pos = 0;
    while (pos < KHEAP_WORDS) {
        int sz = g_kheap[pos];
        int is_free = g_kheap[pos + 1];
        if (sz <= 0) break;
        if (is_free && sz >= words) {
            if (sz >= words + 4) {
                g_kheap[pos] = words;
                g_kheap[pos + 1] = 0;
                g_kheap[pos + 2 + words] = sz - words - 2;
                g_kheap[pos + 3 + words] = 1;
            } else {
                g_kheap[pos + 1] = 0;
            }
            return &g_kheap[pos + 2];
        }
        pos = pos + 2 + sz;
    }
    return (int *)0;
}

static void kfree(int *ptr) {
    if (!ptr) return;
    int pos = (int)(ptr - g_kheap) - 2;
    if (pos < 0 || pos >= KHEAP_WORDS) return;
    g_kheap[pos + 1] = 1;
    int cur = 0;
    while (cur < KHEAP_WORDS) {
        int sz = g_kheap[cur];
        if (sz <= 0) break;
        int nxt = cur + 2 + sz;
        if (g_kheap[cur + 1] == 1 && nxt < KHEAP_WORDS && g_kheap[nxt + 1] == 1) {
            g_kheap[cur] = sz + 2 + g_kheap[nxt];
        } else {
            cur = nxt;
        }
    }
}

static void kmem_stats(int *out_used, int *out_free, int *out_blocks) {
    if (!g_kheap_ready) kmem_init();
    int pos = 0;
    int u = 0;
    int f = 0;
    int b = 0;
    while (pos < KHEAP_WORDS) {
        int sz = g_kheap[pos];
        if (sz <= 0) break;
        if (g_kheap[pos + 1]) f += sz;
        else u += sz;
        b++;
        pos = pos + 2 + sz;
    }
    *out_used = u;
    *out_free = f;
    *out_blocks = b;
}

#endif
