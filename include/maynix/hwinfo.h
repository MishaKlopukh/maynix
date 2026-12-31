#ifndef MAYNIX_HWINFO_H
#define MAYNIX_HWINFO_H

/* ============================================================================
 * MAYNIX Hardware Topology & Resource Provisioning Descriptor
 *   Populated by kernel res_init() from the shared System Control resource
 *   descriptor table (Tile 0x380, magic "MSYS") and exposed via SYS_SYSINFO.
 * ============================================================================ */

#define MSYS_MAGIC  0x4D535953 /* "MSYS" */

#define MAYN_RES_CORE     0x0001
#define MAYN_RES_MEMORY   0x0002
#define MAYN_RES_MBOX     0x0003
#define MAYN_RES_UART     0x0004
#define MAYN_RES_STORAGE  0x0005
#define MAYN_RES_DMA      0x0006
#define MAYN_RES_DIV      0x0007
#define MAYN_RES_FPU      0x0008
#define MAYN_RES_DISPLAY  0x0009
#define MAYN_RES_INPUT    0x000A
#define MAYN_RES_XALU     0x000B
#define MAYN_RES_NET      0x000C
#define MAYN_RES_BITOP    0x000D
#define MAYN_RES_RNG      0x000E
#define MAYN_RES_VENDOR_BASE 0x8000

/* DMA descriptor capabilities. Local RAM is addressed by core ID. */
#define DMA_CAP_COPY       1
#define DMA_CAP_FILL       2
#define DMA_CAP_LRAM       4

#define MAYN_RES_EXCLUSIVE 1
#define MAYN_RES_SHARED    2
#define MAYN_RES_SYSTEM    4

typedef struct {
    int class_id, instance, tile, caps, capacity, policy;
} hw_resource_t;

/* Resource request bitmask for tasks & SYS_RES_REQ */
#define RES_NONE    0
#define RES_DIV     1
#define RES_FPU     2
#define RES_XALU    4
#define RES_DMA     8
#define RES_BANK    16
#define RES_BITOP   32

/* Resource kinds for res_count_busy() / SYS_RES_REQ */
#define R_KIND_DIV   0
#define R_KIND_FPU   1
#define R_KIND_XALU  2
#define R_KIND_DMA   3
#define R_KIND_BITOP 4

typedef struct {
    int arch_bits;
    int n_cores;
    int n_mailboxes;
    int n_uarts;
    int n_blks;
    int n_divs;
    int n_fpus;
    int n_xalus;
    int has_dma;       /* Number of DMA controllers */
    int has_fb;
    int has_ps2;
    int has_eth;
    int n_bitops;
    int shram_words;
    int lram_words;
    int fb_w;
    int fb_h;
    int mfs_total_blks;
    int mfs_used_blks;
    int busy_divs;
    int busy_fpus;
    int busy_xalus;
    int busy_dmas;
    int busy_bitops;
    int boot_stage;
    int boot_tiles;
    int boot_mfs_lba;
    int boot_cycles;
    int mfs_disk_mode;
    int mfs_used_inodes;
    int mfs_max_inodes;
    int user_banks_free;
    int user_banks_total;
    int user_bank_words;
} hwinfo_t;

typedef struct {
    int win_tile[8];
    int win_off[8];
    int win_pinned[8];
    int num_banks;
    int bank_words;
    int bank_owner[64];
} meminfo_t;

typedef struct {
    int fn_addr;
    int arg0;
    int prio;
    int res_mask;
    char name[8];
} smp_job_req_t;

#endif
