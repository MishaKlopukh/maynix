/* Compiled with -mfpu=soft so these operations never acquire an FPU or
 * recurse into the FPU syscall. The device uses binary32 operands. */
typedef union { int bits; float value; } soft_float_t;

int soft_fpu_add(int a, int b) { soft_float_t x, y, z; x.bits = a; y.bits = b; z.value = x.value + y.value; return z.bits; }
int soft_fpu_sub(int a, int b) { soft_float_t x, y, z; x.bits = a; y.bits = b; z.value = x.value - y.value; return z.bits; }
int soft_fpu_mul(int a, int b) { soft_float_t x, y, z; x.bits = a; y.bits = b; z.value = x.value * y.value; return z.bits; }
int soft_fpu_div(int a, int b) { soft_float_t x, y, z; if ((b & 0x7fffffff) == 0) return 0; x.bits = a; y.bits = b; z.value = x.value / y.value; return z.bits; }
int soft_fpu_itof(int a) { soft_float_t x; if (a & 0x80000000) a = -1 - ((~a) & 0x7fffffff); else a = a & 0x7fffffff; x.value = (float)a; return x.bits; }
int soft_fpu_ftoi(int a) { soft_float_t x; x.bits = a; return (int)x.value; }
