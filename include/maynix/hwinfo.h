#ifndef MAYNIX_HWINFO_H
#define MAYNIX_HWINFO_H

/* ============================================================================
 * MAYNIX Hardware Topology & Resource Provisioning Descriptor
 *   Populated by kernel res_init() from SoC CoreCtrl discovery registers
 *   (Tile 0x380 offsets 8..13, magic "MSOC") and exposed via SYS_SYSINFO (29).
 * ============================================================================ */

#define MSOC_MAGIC  0x4D534F43 /* "MSOC" */

/* Resource request bitmask for tasks & SYS_RES_REQ */
#define RES_NONE    0
#define RES_DIV     1
#define RES_FPU     2
#define RES_XALU    4
#define RES_DMA     8
#define RES_BANK    16

/* Resource kinds for res_count_busy() / SYS_RES_REQ */
#define R_KIND_DIV  0
#define R_KIND_FPU  1
#define R_KIND_XALU 2
#define R_KIND_DMA  3

typedef struct {
    int arch_bits;
    int n_cores;
    int n_mailboxes;
    int n_uarts;
    int n_blks;
    int n_divs;
    int n_fpus;
    int n_xalus;
    int has_dma;
    int has_fb;
    int has_ps2;
    int shram_words;
    int lram_words;
    int fb_w;
    int fb_h;
    int mfs_total_blks;
    int mfs_used_blks;
    int busy_divs;
    int busy_fpus;
    int busy_xalus;
} hwinfo_t;

#endif
