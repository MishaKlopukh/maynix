/* Guest regression test. The file exceeds the cache and crosses the
 * direct, single-indirect and double-indirect block boundaries. */
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"

#define BLOCKS 320
#define WORDS 256
static char buf[WORDS];

static int check_data(int fd) {
    int b, k;
    for (b = 0; b < BLOCKS; b++) {
        if (read(fd, buf, WORDS) != WORDS) return 0;
        for (k = 0; k < WORDS; k++) {
            int want = k == 0 ? (b >> 8) : ((b + k) & 255);
            if (buf[k] != want) return 0;
        }
    }
    return read(fd, buf, 1) == 0;
}

static int check_cache(void) {
    int fd = open("/tmp/cache-a", O_RDWR | O_CREAT | O_TRUNC);
    int b, k;
    if (fd < 0) return 1;
    for (b = 0; b < BLOCKS; b++) {
        buf[0] = b >> 8;
        for (k = 1; k < WORDS; k++) buf[k] = (b + k) & 255;
        if (write(fd, buf, WORDS) != WORDS) return 2;
    }
    if (lseek(fd, 0, SEEK_SET) != 0 || !check_data(fd)) return 3;
    close(fd);

    mstat_t st;
    if (stat("/tmp/cache-a", &st) < 0 || rename("/tmp/cache-a", "/tmp/cache-b") < 0 ||
        stat("/tmp/cache-a", &st) >= 0 || stat("/tmp/cache-b", &st) < 0) return 4;
    if (sync() < 0 || mount_fs() < 0) return 5;
    fd = open("/tmp/cache-b", O_RDWR);
    if (fd < 0 || !check_data(fd)) return 6;
    /* Bring the first block back into cache and dirty it before reuse. */
    if (lseek(fd, 0, SEEK_SET) != 0 || write(fd, "Z", 1) != 1) return 7;
    close(fd);
    if (unlink("/tmp/cache-b") < 0 || stat("/tmp/cache-b", &st) >= 0) return 7;

    /* Reusing a dirty cache slot must leave a zero-filled sparse prefix. */
    fd = open("/tmp/cache-c", O_CREAT | O_RDWR | O_TRUNC);
    if (fd < 0 || stat("/tmp/cache-b", &st) >= 0) return 8;
    if (lseek(fd, 255, SEEK_SET) != 255 || write(fd, "XY", 2) != 2 ||
        lseek(fd, 0, SEEK_SET) != 0 || read(fd, buf, WORDS) != WORDS) return 9;
    for (k = 0; k < 255; k++) if (buf[k]) return 10;
    if (buf[255] != 'X' || read(fd, buf, 1) != 1 || buf[0] != 'Y') return 11;
    close(fd);
    if (unlink("/tmp/cache-c") < 0) return 12;
    return 0;
}

/* Reserve every engine, force disk I/O through the CPU fallback, then
 * release only the last engine. This catches hard-coded use of unit 0. */
static int check_dma(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    int n = hw.has_dma, i;
    for (i = 0; i < n; i++)
        if (res_req(R_KIND_DMA) != i) return 2;
    if (res_req(R_KIND_DMA) >= 0 || hwinfo(&hw) < 0 || hw.busy_dmas != n) return 3;
    int a = bank_alloc(), b = bank_alloc();
    if (a < 0 || b < 0 || dma_bank_fill(a, 64, 123) >= 0) return 4;
    int fd = open("/tmp/busy", O_CREAT | O_RDWR | O_TRUNC);
    if (fd < 0 || write(fd, "ok", 2) != 2) return 5;
    close(fd);
    if (sync() < 0 || mount_fs() < 0) return 6;
    fd = open("/tmp/busy", O_RDONLY);
    if (fd < 0 || read(fd, buf, 2) != 2 || buf[0] != 'o' || buf[1] != 'k') return 7;
    close(fd);
    if (unlink("/tmp/busy") < 0) return 8;
    if (n > 0) {
        res_rel(R_KIND_DMA, n - 1);
        if (hw.user_bank_words < 65535 && dma_bank_fill(a, hw.user_bank_words + 1, 0) >= 0) return 13;
        if (dma_bank_fill(a, 64, 0xCAFE) < 0 || dma_bank_copy(a, b, 64) < 0) return 9;
        int p = bank_map(1, b);
        if (!p) return 10;
        for (i = 0; i < 64; i++) if (*(int *)(p + i) != 0xCAFE) return 11;
        for (i = 0; i < n - 1; i++) res_rel(R_KIND_DMA, i);
    }
    bank_free(a);
    bank_free(b);
    if (hwinfo(&hw) < 0 || hw.busy_dmas) return 12;
    u_printf("dma: PASS controllers=%d\n", n);
    return 0;
}

int main(void) {
    if (u_argc() > 1) {
        int err = check_dma();
        if (err) u_printf("dma: FAIL step %d\n", err);
        return err;
    }
    int rc = check_cache();
    if (rc) u_printf("mfs-cache: FAIL step %d\n", rc);
    else u_puts("mfs-cache: PASS\n");
    return rc;
}
