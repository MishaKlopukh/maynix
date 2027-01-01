/* Internal X25519 field arithmetic. Inputs and outputs have bounded limbs;
 * operations support output/input aliasing. No secret-dependent indexing,
 * loop bounds, or branches. The Montgomery ladder is shared in crypto.c. */
#if (defined(__MAYN64__) || !defined(__MAYN__)) && !defined(CRYPTO_X25519_SMALL_WORDS)
#define CFE_WIDE 1
#define CFE_LIMBS 10
#define CFE_BITS(i) (26 - ((i) & 1))
typedef unsigned long long cfe_word;
#else
#define CFE_LIMBS 20
#define CFE_BITS(i) ((i) == 19 ? 8 : 13)
typedef unsigned int cfe_word;
#endif
#define CFE_MASK(i) ((((cfe_word)1) << CFE_BITS(i)) - 1)
typedef cfe_word cfe_t[CFE_LIMBS];

/* Batch a complete field operation through the tile using the native bounded
 * limb representation. */
static int cfe_hw_fieldop(cfe_t o, const cfe_t a, const cfe_t b, int square) {
#ifdef __MAYN__
    if (g_crypto_field_base != 0) {
#if defined(__MAYN64__)
        typedef unsigned long long cfe_busword;
        enum { CFE_MODE_WIDE = 2 };
#else
        typedef unsigned int cfe_busword;
        enum { CFE_MODE_WIDE = 0 };
#endif
        volatile cfe_busword *r = (volatile cfe_busword *)g_crypto_field_base;
        int k;
        for (k = 0; k < CFE_LIMBS; k++) r[FIELDMUL_DATA] = (cfe_busword)a[k];
        if (!square)
            for (k = 0; k < CFE_LIMBS; k++) r[FIELDMUL_DATA] = (cfe_busword)b[k];
        r[FIELDMUL_CMD] = (cfe_busword)(CFE_MODE_WIDE | (square ? 1 : 0));
        for (k = 0; k < CFE_LIMBS; k++) o[k] = (cfe_word)r[FIELDMUL_DATA_OUT];
        return 1;
    }
#else
    (void)o; (void)a; (void)b; (void)square;
#endif
    return 0;
}

static void cfe_zero(cfe_t o) { int i; for (i = 0; i < CFE_LIMBS; i++) o[i] = 0; }
static void cfe_one(cfe_t o) { cfe_zero(o); o[0] = 1; }
static void cfe_copy(cfe_t o, const cfe_t a) {
    int i; for (i = 0; i < CFE_LIMBS; i++) o[i] = a[i];
}

/* Three fixed carry passes bound every limb. The first folds the product's
 * high carry using 2^255 = 19; the next two propagate that bounded fold. */
static void cfe_reduce(cfe_t o) {
    int pass, i;
    cfe_word carry;
    for (pass = 0; pass < 3; pass++) {
        carry = 0;
        for (i = 0; i < CFE_LIMBS; i++) {
            carry += o[i];
            o[i] = carry & CFE_MASK(i);
            carry >>= CFE_BITS(i);
        }
        o[0] += carry * 19;
    }
}

static void cfe_freeze(cfe_t o) {
    cfe_t g;
    cfe_word carry = 19, mask;
    int i;
    cfe_reduce(o);
    for (i = 0; i < CFE_LIMBS; i++) {
        carry += o[i];
        g[i] = carry & CFE_MASK(i);
        carry >>= CFE_BITS(i);
    }
    mask = (cfe_word)0 - carry;
    for (i = 0; i < CFE_LIMBS; i++) o[i] = (o[i] & ~mask) | (g[i] & mask);
}

static void cfe_add(cfe_t o, const cfe_t a, const cfe_t b) {
    int i;
    for (i = 0; i < CFE_LIMBS; i++) o[i] = a[i] + b[i];
    cfe_reduce(o);
}

static void cfe_sub(cfe_t o, const cfe_t a, const cfe_t b) {
    int i;
    /* Add 2p limbwise so subtraction stays unsigned and nonnegative. */
    o[0] = a[0] + 2 * (CFE_MASK(0) - 18) - b[0];
    for (i = 1; i < CFE_LIMBS; i++) o[i] = a[i] + 2 * CFE_MASK(i) - b[i];
    cfe_reduce(o);
}

#ifdef CFE_WIDE
/* Alternating 26/25-bit limbs. Odd*odd terms have one extra power of two;
 * terms crossing bit 255 fold by 19. Each sum stays below 2^61. */
static void cfe_mul(cfe_t o, const cfe_t a, const cfe_t b) {
    if (cfe_hw_fieldop(o, a, b, 0)) return;
    cfe_t t;
    t[0] = a[0] * b[0] +
           a[1] * b[9] * 38 +
           a[2] * b[8] * 19 +
           a[3] * b[7] * 38 +
           a[4] * b[6] * 19 +
           a[5] * b[5] * 38 +
           a[6] * b[4] * 19 +
           a[7] * b[3] * 38 +
           a[8] * b[2] * 19 +
           a[9] * b[1] * 38;
    t[1] = a[0] * b[1] +
           a[1] * b[0] +
           a[2] * b[9] * 19 +
           a[3] * b[8] * 19 +
           a[4] * b[7] * 19 +
           a[5] * b[6] * 19 +
           a[6] * b[5] * 19 +
           a[7] * b[4] * 19 +
           a[8] * b[3] * 19 +
           a[9] * b[2] * 19;
    t[2] = a[0] * b[2] +
           a[1] * b[1] * 2 +
           a[2] * b[0] +
           a[3] * b[9] * 38 +
           a[4] * b[8] * 19 +
           a[5] * b[7] * 38 +
           a[6] * b[6] * 19 +
           a[7] * b[5] * 38 +
           a[8] * b[4] * 19 +
           a[9] * b[3] * 38;
    t[3] = a[0] * b[3] +
           a[1] * b[2] +
           a[2] * b[1] +
           a[3] * b[0] +
           a[4] * b[9] * 19 +
           a[5] * b[8] * 19 +
           a[6] * b[7] * 19 +
           a[7] * b[6] * 19 +
           a[8] * b[5] * 19 +
           a[9] * b[4] * 19;
    t[4] = a[0] * b[4] +
           a[1] * b[3] * 2 +
           a[2] * b[2] +
           a[3] * b[1] * 2 +
           a[4] * b[0] +
           a[5] * b[9] * 38 +
           a[6] * b[8] * 19 +
           a[7] * b[7] * 38 +
           a[8] * b[6] * 19 +
           a[9] * b[5] * 38;
    t[5] = a[0] * b[5] +
           a[1] * b[4] +
           a[2] * b[3] +
           a[3] * b[2] +
           a[4] * b[1] +
           a[5] * b[0] +
           a[6] * b[9] * 19 +
           a[7] * b[8] * 19 +
           a[8] * b[7] * 19 +
           a[9] * b[6] * 19;
    t[6] = a[0] * b[6] +
           a[1] * b[5] * 2 +
           a[2] * b[4] +
           a[3] * b[3] * 2 +
           a[4] * b[2] +
           a[5] * b[1] * 2 +
           a[6] * b[0] +
           a[7] * b[9] * 38 +
           a[8] * b[8] * 19 +
           a[9] * b[7] * 38;
    t[7] = a[0] * b[7] +
           a[1] * b[6] +
           a[2] * b[5] +
           a[3] * b[4] +
           a[4] * b[3] +
           a[5] * b[2] +
           a[6] * b[1] +
           a[7] * b[0] +
           a[8] * b[9] * 19 +
           a[9] * b[8] * 19;
    t[8] = a[0] * b[8] +
           a[1] * b[7] * 2 +
           a[2] * b[6] +
           a[3] * b[5] * 2 +
           a[4] * b[4] +
           a[5] * b[3] * 2 +
           a[6] * b[2] +
           a[7] * b[1] * 2 +
           a[8] * b[0] +
           a[9] * b[9] * 38;
    t[9] = a[0] * b[9] +
           a[1] * b[8] +
           a[2] * b[7] +
           a[3] * b[6] +
           a[4] * b[5] +
           a[5] * b[4] +
           a[6] * b[3] +
           a[7] * b[2] +
           a[8] * b[1] +
           a[9] * b[0];
    cfe_reduce(t);
    cfe_copy(o, t);
}

static void cfe_sq(cfe_t o, const cfe_t a) {
    if (cfe_hw_fieldop(o, a, a, 1)) return;
    cfe_t t;
    t[0] = a[0] * a[0] +
           a[1] * a[9] * 76 +
           a[2] * a[8] * 38 +
           a[3] * a[7] * 76 +
           a[4] * a[6] * 38 +
           a[5] * a[5] * 38;
    t[1] = a[0] * a[1] * 2 +
           a[2] * a[9] * 38 +
           a[3] * a[8] * 38 +
           a[4] * a[7] * 38 +
           a[5] * a[6] * 38;
    t[2] = a[0] * a[2] * 2 +
           a[1] * a[1] * 2 +
           a[3] * a[9] * 76 +
           a[4] * a[8] * 38 +
           a[5] * a[7] * 76 +
           a[6] * a[6] * 19;
    t[3] = a[0] * a[3] * 2 +
           a[1] * a[2] * 2 +
           a[4] * a[9] * 38 +
           a[5] * a[8] * 38 +
           a[6] * a[7] * 38;
    t[4] = a[0] * a[4] * 2 +
           a[1] * a[3] * 4 +
           a[2] * a[2] +
           a[5] * a[9] * 76 +
           a[6] * a[8] * 38 +
           a[7] * a[7] * 38;
    t[5] = a[0] * a[5] * 2 +
           a[1] * a[4] * 2 +
           a[2] * a[3] * 2 +
           a[6] * a[9] * 38 +
           a[7] * a[8] * 38;
    t[6] = a[0] * a[6] * 2 +
           a[1] * a[5] * 4 +
           a[2] * a[4] * 2 +
           a[3] * a[3] * 2 +
           a[7] * a[9] * 76 +
           a[8] * a[8] * 19;
    t[7] = a[0] * a[7] * 2 +
           a[1] * a[6] * 2 +
           a[2] * a[5] * 2 +
           a[3] * a[4] * 2 +
           a[8] * a[9] * 38;
    t[8] = a[0] * a[8] * 2 +
           a[1] * a[7] * 4 +
           a[2] * a[6] * 2 +
           a[3] * a[5] * 4 +
           a[4] * a[4] +
           a[9] * a[9] * 38;
    t[9] = a[0] * a[9] * 2 +
           a[1] * a[8] * 2 +
           a[2] * a[7] * 2 +
           a[3] * a[6] * 2 +
           a[4] * a[5] * 2;
    cfe_reduce(t);
    cfe_copy(o, t);
}
#else
#if defined(__MAYN__) && !defined(__MAYN64__) && !defined(CRYPTO_X25519_PORTABLE)
/* Fixed 20-term multiply/accumulate row. RA/RB retain the two pointers;
 * RC retains ai. All offsets are public constants. The compiler's regular
 * function prologue/epilogue preserves the stack; these registers are volatile. */
static void cfe_row20(unsigned int *dst, const unsigned int *src, unsigned int ai) {
    asm("    #FP+4 ~> RA");
    asm("    #FP+3 ~> RB");
    asm("    #FP+2 ~> RC");
    asm("    #RC ~> ALU_A");
    asm("    #RB+0 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+0 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+0");
    asm("    #RC ~> ALU_A");
    asm("    #RB+1 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+1 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+1");
    asm("    #RC ~> ALU_A");
    asm("    #RB+2 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+2 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+2");
    asm("    #RC ~> ALU_A");
    asm("    #RB+3 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+3 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+3");
    asm("    #RC ~> ALU_A");
    asm("    #RB+4 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+4 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+4");
    asm("    #RC ~> ALU_A");
    asm("    #RB+5 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+5 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+5");
    asm("    #RC ~> ALU_A");
    asm("    #RB+6 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+6 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+6");
    asm("    #RC ~> ALU_A");
    asm("    #RB+7 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+7 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+7");
    asm("    #RC ~> ALU_A");
    asm("    #RB+8 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+8 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+8");
    asm("    #RC ~> ALU_A");
    asm("    #RB+9 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+9 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+9");
    asm("    #RC ~> ALU_A");
    asm("    #RB+10 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+10 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+10");
    asm("    #RC ~> ALU_A");
    asm("    #RB+11 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+11 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+11");
    asm("    #RC ~> ALU_A");
    asm("    #RB+12 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+12 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+12");
    asm("    #RC ~> ALU_A");
    asm("    #RB+13 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+13 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+13");
    asm("    #RC ~> ALU_A");
    asm("    #RB+14 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+14 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+14");
    asm("    #RC ~> ALU_A");
    asm("    #RB+15 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+15 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+15");
    asm("    #RC ~> ALU_A");
    asm("    #RB+16 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+16 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+16");
    asm("    #RC ~> ALU_A");
    asm("    #RB+17 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+17 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+17");
    asm("    #RC ~> ALU_A");
    asm("    #RB+18 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+18 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+18");
    asm("    #RC ~> ALU_A");
    asm("    #RB+19 ~> ALU_B");
    asm("    #ALU_MUL ~> ALU_A");
    asm("    #RA+19 ~> ALU_B");
    asm("    #ALU_ADD ~> RA+19");
}
#endif

/* Radix 2^13 with an 8-bit top limb. A raw column is bounded by
 * 20 * 8191^2 < 2^31, so MAYN32 needs no double-width arithmetic.
 * Normalize the product before folding 2^260 = 608 (mod p). */
static void cfe_mul(cfe_t o, const cfe_t a, const cfe_t b) {
    if (cfe_hw_fieldop(o, a, b, 0)) return;
    unsigned int t[40], carry = 0;
    int i, j;
    for (i = 0; i < 40; i++) t[i] = 0;
    for (i = 0; i < 20; i++) {
        unsigned int ai = a[i];
        unsigned int *dst = t + i;
        const unsigned int *src = b;
#if defined(__MAYN__) && !defined(__MAYN64__) && !defined(CRYPTO_X25519_PORTABLE)
        cfe_row20(dst, src, ai);
#else
        for (j = 0; j < 20; j += 4) {
            dst[0] += ai * src[0];
            dst[1] += ai * src[1];
            dst[2] += ai * src[2];
            dst[3] += ai * src[3];
            dst += 4; src += 4;
        }
#endif
    }
    for (i = 0; i < 40; i++) {
        carry += t[i];
        t[i] = carry & 8191u;
        carry >>= 13;
    }
    for (i = 0; i < 20; i++) o[i] = t[i] + 608u * t[i + 20];
    cfe_reduce(o);
}
static void cfe_sq(cfe_t o, const cfe_t a) {
    if (cfe_hw_fieldop(o, a, a, 1)) return;
    cfe_mul(o, a, a);
}
#endif

static void cfe_mul121666(cfe_t o, const cfe_t a) {
    int i;
    /* Even the 32-bit path fits: 8191 * 121666 < 2^30. */
    for (i = 0; i < CFE_LIMBS; i++) o[i] = a[i] * 121666u;
    cfe_reduce(o);
}

static void cfe_cswap(cfe_t p, cfe_t q, unsigned int bit) {
    cfe_word mask = (cfe_word)0 - (bit & 1u);
    int i;
    for (i = 0; i < CFE_LIMBS; i++) {
        cfe_word t = mask & (p[i] ^ q[i]);
        p[i] ^= t; q[i] ^= t;
    }
}

static void cfe_decode(cfe_t o, const unsigned char point[32]) {
    int i, byte = 0, have = 0;
    cfe_word acc = 0;
    for (i = 0; i < CFE_LIMBS; i++) {
        int need = CFE_BITS(i);
        while (have < need) {
            acc |= (cfe_word)(point[byte++] & 0xFFu) << have;
            have += 8;
        }
        o[i] = acc & CFE_MASK(i);
        acc >>= need;
        have -= need;
    }
}

static void cfe_encode(unsigned char out[32], const cfe_t a) {
    int i, byte = 0, have = 0;
    cfe_word acc = 0;
    for (i = 0; i < 32; i++) out[i] = 0;
    for (i = 0; i < CFE_LIMBS; i++) {
        acc |= a[i] << have;
        have += CFE_BITS(i);
        while (have >= 8) {
            out[byte++] = (unsigned char)(acc & 0xFFu);
            acc >>= 8;
            have -= 8;
        }
    }
    if (have) out[byte] = (unsigned char)(acc & 0xFFu);
}
