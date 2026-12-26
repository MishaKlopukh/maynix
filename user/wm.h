#ifndef MAYNIX_WM_H
#define MAYNIX_WM_H

int  cmd_wm(int interactive);
int  wm_start_bg(void);
void wm_poll(void);
int  wm_is_running(void);
void wm_term_putc(int ch);

#endif
