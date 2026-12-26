#ifndef MAYNIX_VMM_H
#define MAYNIX_VMM_H

#include "../include/maynix/hw.h"

#define VMM_NUM_WINS    8
#define VMM_NUM_BANKS   16
#define VMM_BANK_WORDS  4096
#define VMM_USER_FIRST  8

#define MFS_WIN         4
#define MFS_WIN_BASE    0x50000
#define USER_WIN_A      5
#define USER_WIN_A_BASE 0x60000
#define USER_WIN_B      6
#define USER_WIN_B_BASE 0x70000
#define GFX_WIN         7
#define GFX_WIN_BASE    0x80000

extern int g_win_tile[VMM_NUM_WINS];
extern int g_win_off[VMM_NUM_WINS];
extern int g_win_pinned[VMM_NUM_WINS];
extern int g_bank_owner[VMM_NUM_BANKS];

void vmm_map_win(int win, int tile, int offset);
void vmm_init(void);
int  vmm_bank_alloc(int owner_pid);
int  vmm_bank_free(int bank_id);
int  vmm_map_user_bank(int slot, int bank_id);

#endif
