#ifndef MAYNIX_COREUTILS_H
#define MAYNIX_COREUTILS_H

extern int g_mx_a;
extern int g_mx_b;
extern int g_mx_last;
extern int g_mx_interleaves;

void mx_task_alpha(void);
void mx_task_beta(void);
void gui_draw_num(int x, int y, int n, int fg, int bg);

int  cmd_preempt(void);
int  cmd_cat(const char *path);
int  cmd_ps(void);
int  cmd_df(void);
int  cmd_free(void);
int  cmd_lsmem(void);
int  cmd_lstiles(void);
int  cmd_dmesg(void);
int  cmd_uname(void);
int  cmd_cores(void);
int  cmd_hwbench(void);
int  cmd_smpbench(void);
void user_install_bins(void);

#endif
