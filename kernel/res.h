#ifndef MAYNIX_RES_H
#define MAYNIX_RES_H

#include "../include/maynix/hw.h"
#include "vmm.h"

#define MXBI_MAGIC     0x4D584249 /* "MXBI" */
#define RES_NUM_TILES  8

extern int g_boot_stage;
extern int g_boot_tiles;
extern int g_boot_mfs_lba;
extern int g_boot_kern_words;
extern int g_boot_cycles;
extern int g_boot_cc_lba;
extern int g_boot_cc_secs;
extern int g_boot_as_lba;
extern int g_boot_as_secs;
extern int g_boot_ld_lba;
extern int g_boot_ld_secs;
extern int g_boot_wrk_lba;
extern int g_boot_wrk_secs;
extern int g_tile_owner[RES_NUM_TILES];

void res_lock(void);
void res_unlock(void);
void res_init(void);
int  res_tile_claim(int tile_idx, int cid);
void res_tile_release(int tile_idx);

#endif
