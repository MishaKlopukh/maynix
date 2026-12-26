#ifndef MAYNIX_WM_H
#define MAYNIX_WM_H

int  cmd_wm(int interactive);
int  wm_start_bg(void);
void wm_poll(void);
int  wm_is_running(void);
int  wm_server_call(int op, int a1, int a2);
void wm_on_pid_exit(int pid);
void wm_term_putc(int ch);

#endif
