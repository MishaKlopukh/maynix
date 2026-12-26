#include "kmem.h"
#include "../include/maynix/hw.h"

/* Kernel heap lives in SHRAM Bank 0 top quarter (0x10C00..0x10FFF = 1024 words)
 * to preserve private LRAM on MAYN32 and leave Bank 1 for MFS3's 256 inodes! */
#define KHEAP_BASE (SHRAM_BASE + 0x0C00)

int g_kheap_ready;

void kmem_init(void) {
    poke(KHEAP_BASE + 0, KHEAP_WORDS - 2);
    poke(KHEAP_BASE + 1, 1);
    g_kheap_ready = 1;
}

int *kmalloc(int words) {
    if (!g_kheap_ready) kmem_init();
    if (words <= 0) return (int *)0;
    int pos = 0;
    while (pos < KHEAP_WORDS) {
        int sz = peek(KHEAP_BASE + pos);
        int is_free = peek(KHEAP_BASE + pos + 1);
        if (sz <= 0) break;
        if (is_free && sz >= words) {
            if (sz >= words + 4) {
                poke(KHEAP_BASE + pos, words);
                poke(KHEAP_BASE + pos + 1, 0);
                poke(KHEAP_BASE + pos + 2 + words, sz - words - 2);
                poke(KHEAP_BASE + pos + 3 + words, 1);
            } else {
                poke(KHEAP_BASE + pos + 1, 0);
            }
            return (int *)(KHEAP_BASE + pos + 2);
        }
        pos = pos + 2 + sz;
    }
    return (int *)0;
}

void kfree(int *ptr) {
    if (!ptr) return;
    int pos = (int)ptr - KHEAP_BASE - 2;
    if (pos < 0 || pos >= KHEAP_WORDS) return;
    poke(KHEAP_BASE + pos + 1, 1);
    int cur = 0;
    while (cur < KHEAP_WORDS) {
        int sz = peek(KHEAP_BASE + cur);
        if (sz <= 0) break;
        int nxt = cur + 2 + sz;
        if (peek(KHEAP_BASE + cur + 1) == 1 && nxt < KHEAP_WORDS && peek(KHEAP_BASE + nxt + 1) == 1) {
            poke(KHEAP_BASE + cur, sz + 2 + peek(KHEAP_BASE + nxt));
        } else {
            cur = nxt;
        }
    }
}

void kmem_stats(int *out_used, int *out_free, int *out_blocks) {
    if (!g_kheap_ready) kmem_init();
    int pos = 0, u = 0, f = 0, b = 0;
    while (pos < KHEAP_WORDS) {
        int sz = peek(KHEAP_BASE + pos);
        if (sz <= 0) break;
        if (peek(KHEAP_BASE + pos + 1)) f += sz;
        else u += sz;
        b++;
        pos = pos + 2 + sz;
    }
    *out_used = u;
    *out_free = f;
    *out_blocks = b;
}
