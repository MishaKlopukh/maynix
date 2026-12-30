#ifndef MAYNIX_DRV_FB_H
#define MAYNIX_DRV_FB_H

int  drv_rgb(int r, int g, int b);
int  drv_fb_width(void);
int  drv_fb_height(void);
void drv_fb_set_mode(int w, int h);
void drv_fb_clear(int color);
void drv_fb_rect(int x, int y, int w, int h, int color);
void drv_fb_box(int x, int y, int w, int h, int color);
void drv_fb_char(int x, int y, int ch, int fg, int bg);
void drv_fb_text(int x, int y, const char *s, int fg, int bg);
void drv_fb_batch(const int *cmds, int nwords);
void drv_fb_present(void);
int  drv_ps2_count(void);
int  drv_ps2_pop(void);
int  drv_ps2_wait(void);

#endif
