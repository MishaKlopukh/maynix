#ifndef MAYNIX_VMM_H
#define MAYNIX_VMM_H

#include "../include/maynix/hw.h"

#define VMM_NUM_WINS    8
#ifdef __MAYN64__
#define VMM_NUM_BANKS   64
#define VMM_BANK_WORDS  65536   /* 64Kw = 512 KB per user bank on MAYN64 */
#define VMM_USER_FIRST  8
#else
#define VMM_NUM_BANKS   32
#define VMM_BANK_WORDS  16384   /* 16Kw = 64 KB per user bank on MAYN32 */
#define VMM_USER_FIRST  8
#endif

#define MFS_WIN          4
#define MFS_WIN_BASE     (5 * WIN_SIZE)
#define MFS_CACHE_SH_OFF 0x3000 /* SHRAM 0x3000..0xFEFF (above 512-inode table 0x1000..0x2FFF) */
#define VMM_OWNER_SHM    (-3)
#define USER_WIN_A       5
#define USER_WIN_A_BASE (6 * WIN_SIZE)
#define USER_WIN_B      6
#define USER_WIN_B_BASE (7 * WIN_SIZE)
#define GFX_WIN         7
#define GFX_WIN_BASE    (8 * WIN_SIZE)

extern int g_win_tile[VMM_NUM_WINS];
extern int g_win_off[VMM_NUM_WINS];
extern int g_win_pinned[VMM_NUM_WINS];
extern int g_bank_owner[VMM_NUM_BANKS];

#define VMM_BANK_OWNER_SH (SHRAM_BASE + 0x1DFB0)

void vmm_map_win(int win, int tile, int offset);
void vmm_init(void);
void vmm_map_discovered(void);
void vmm_init_shram(void);
int  vmm_bank_owner_get(int bank_id);
int  vmm_bank_alloc(int owner_pid);
int  vmm_bank_words(void);
int  vmm_bank_free(int bank_id);
int  vmm_bank_free_owned(int bank_id, int owner_pid);
int  vmm_bank_sh_off(int bank_id);
int  vmm_map_user_bank(int slot, int bank_id);
int  vmm_map_user_bank_owned(int slot, int bank_id, int owner_pid);

#endif
