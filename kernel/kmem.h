#ifndef MAYNIX_KMEM_H
#define MAYNIX_KMEM_H

#define KHEAP_WORDS 1024

void kmem_init(void);
int *kmalloc(int words);
void kfree(int *ptr);
void kmem_stats(int *out_used, int *out_free, int *out_blocks);

#endif
