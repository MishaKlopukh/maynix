#ifndef MAYNIX_DRV_MATH_H
#define MAYNIX_DRV_MATH_H

int drv_sdiv(int a, int b);
int drv_smod(int a, int b);
int drv_fpu_itof(int x);
int drv_fpu_ftoi(int f);
int drv_fpu_add(int a, int b);
int drv_fpu_sub(int a, int b);
int drv_fpu_mul(int a, int b);
int drv_fpu_div(int a, int b);

int soft_fpu_itof(int x);
int soft_fpu_ftoi(int f);
int soft_fpu_add(int a, int b);
int soft_fpu_sub(int a, int b);
int soft_fpu_mul(int a, int b);
int soft_fpu_div(int a, int b);

#endif
