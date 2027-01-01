/*
 * crypto.c — Hardware-Aware Cryptographic Library for MAYNIX
 *
 * Uses 32-bit masked arithmetic, with a wider X25519 multiplication path
 * on MAYN64 and host C99. MAYN32 does not require wide compiler types.
 *
 * When running under MAYNIX, crypto_hw_acquire() requests an exclusive
 * TILE_BITOP (0xD00..0xD07) unit from the kernel via SYS_RES_REQ(MAYN_RES_BITOP),
 * maps it to Portal 7 (PORTAL_BITOP), and accelerates SHA-256, ChaCha20,
 * AES-128, and CLMUL. If no unit is available, it falls back seamlessly to
 * software.
 */
#ifndef MAYNIX_LIBC_CRYPTO_IMPL
#define MAYNIX_LIBC_CRYPTO_IMPL

#include "../include/libc/crypto.h"

#ifdef __MAYN__
#include "../include/maynix/hw.h"
#include "../include/maynix/hwinfo.h"
#include "../include/maynix/syscall.h"
#include "../include/libc/unistd.h"
#endif

static unsigned int g_crypto_bitop_base = 0;
static unsigned int g_crypto_field_base = 0;
#ifdef __MAYN__
static int g_crypto_bitop_unit = -1;
static int g_crypto_bitop_refs = 0;
static int g_crypto_field_unit = -1;
static int g_crypto_field_refs = 0;
#endif

void crypto_set_bitop_addr(unsigned int base_addr) {
    g_crypto_bitop_base = base_addr;
}

int crypto_hw_active(void) {
    return g_crypto_bitop_base != 0;
}

int crypto_field_hw_active(void) {
    return g_crypto_field_base != 0;
}

#ifdef __MAYN__
static void crypto_field_hw_acquire(void) {
    if (g_crypto_field_refs > 0) { g_crypto_field_refs++; return; }
    int field_unit = res_req(MAYN_RES_FIELDMUL, 0);
    if (field_unit >= 0) {
        unsigned int cfg = 0x80000000u | (((unsigned int)field_unit & 0xFFFu) << 16);
        *(volatile unsigned int *)MMIO_PORTAL_IDX = PORTAL_FIELDMUL;
        *(volatile unsigned int *)MMIO_PORTAL_CFG = cfg;
        g_crypto_field_base = (unsigned int)(PORTAL_BASE + PORTAL_FIELDMUL * PORTAL_WORDS);
        g_crypto_field_unit = field_unit;
        g_crypto_field_refs = 1;
    }
}
#endif

int crypto_hw_acquire(void) {
#ifdef __MAYN__
    crypto_field_hw_acquire();
    if (g_crypto_bitop_refs > 0) {
        g_crypto_bitop_refs++;
        return g_crypto_bitop_base != 0;
    }
    int unit = -1;
    unit = res_req(MAYN_RES_BITOP, 0);
    if (unit >= 0) {
        unsigned int tile = (unsigned int)(unit);
        unsigned int cfg = 0x80000000u | ((tile & 0xFFFu) << 16);
        *(volatile unsigned int *)MMIO_PORTAL_IDX = PORTAL_BITOP;
        *(volatile unsigned int *)MMIO_PORTAL_CFG = cfg;
        g_crypto_bitop_base = (unsigned int)(PORTAL_BASE + PORTAL_BITOP * PORTAL_WORDS);
        g_crypto_bitop_unit = unit;
        g_crypto_bitop_refs = 1;
        return 1;
    }
    return 0;
#else
    return 0;
#endif
}

void crypto_hw_release(void) {
#ifdef __MAYN__
    if (g_crypto_field_refs > 0 && --g_crypto_field_refs == 0 && g_crypto_field_unit >= 0) {
        *(volatile unsigned int *)MMIO_PORTAL_IDX = PORTAL_FIELDMUL;
        *(volatile unsigned int *)MMIO_PORTAL_CFG = 0;
        res_rel(g_crypto_field_unit);
        g_crypto_field_base = 0;
        g_crypto_field_unit = -1;
    }
    if (g_crypto_bitop_refs <= 0) return;
    g_crypto_bitop_refs--;
    if (g_crypto_bitop_refs == 0 && g_crypto_bitop_unit >= 0) {
        *(volatile unsigned int *)MMIO_PORTAL_IDX = PORTAL_BITOP;
        *(volatile unsigned int *)MMIO_PORTAL_CFG = 0;
        res_rel(g_crypto_bitop_unit);
        g_crypto_bitop_base = 0;
        g_crypto_bitop_unit = -1;
    }
#endif
}

static int c_strlen(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void c_memcpy(unsigned char *d, const unsigned char *s, int n) {
    int i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)(s[i] & 0xFFu);
}

static void c_memset(unsigned char *d, unsigned char v, int n) {
    int i;
    for (i = 0; i < n; i++) d[i] = v;
}

int crypto_ct_memeq(const unsigned char *a, const unsigned char *b, int n) {
    unsigned int diff = 0;
    int i;
    for (i = 0; i < n; i++) diff |= (unsigned int)((a[i] ^ b[i]) & 0xFFu);
    return diff == 0;
}

static unsigned int c_u32(unsigned int x) {
    return x & 0xFFFFFFFFu;
}

static unsigned int c_rotr32(unsigned int x, unsigned int n) {
    x &= 0xFFFFFFFFu;
    if (n == 0) return x;
    return ((x >> n) | (x << (32u - n))) & 0xFFFFFFFFu;
}

static unsigned int c_rotl32(unsigned int x, unsigned int n) {
#ifdef __MAYN__
    if (g_crypto_bitop_base != 0) {
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = x & 0xFFFFFFFFu;
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_B) = n & 31u;
        return *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_ROTL32);
    }
#endif
    x &= 0xFFFFFFFFu;
    if (n == 0) return x;
    return ((x << n) | (x >> (32u - n))) & 0xFFFFFFFFu;
}

static void c_store_be32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)((v >> 24) & 0xFFu);
    p[1] = (unsigned char)((v >> 16) & 0xFFu);
    p[2] = (unsigned char)((v >> 8)  & 0xFFu);
    p[3] = (unsigned char)(v & 0xFFu);
}

static unsigned int c_load_le32(const unsigned char *p) {
    return  ((unsigned int)(p[0] & 0xFFu))        |
           (((unsigned int)(p[1] & 0xFFu)) << 8)  |
           (((unsigned int)(p[2] & 0xFFu)) << 16) |
           (((unsigned int)(p[3] & 0xFFu)) << 24);
}

static void c_store_le32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8)  & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static void c_store_be16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)((v >> 8) & 0xFFu);
    p[1] = (unsigned char)(v & 0xFFu);
}

/* ============================================================================
 * SHA-256 (FIPS 180-4) — HW-accelerated via TILE_BITOP
 * ============================================================================ */

static const unsigned int CRYPTO_SHA256_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static void crypto_sha256_compress(crypto_sha256_ctx_t *ctx, const unsigned int block[64]) {
    unsigned int w[64];
    unsigned int a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((block[i * 4 + 0] & 0xFFu) << 24) |
               ((block[i * 4 + 1] & 0xFFu) << 16) |
               ((block[i * 4 + 2] & 0xFFu) << 8)  |
                (block[i * 4 + 3] & 0xFFu);
    }

#ifdef __MAYN__
    if (g_crypto_bitop_base != 0) {
        for (i = 16; i < 64; i++) {
            unsigned int s0, s1;
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = w[i - 15];
            s0 = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_SUM0);
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = w[i - 2];
            s1 = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_SUM1);
            w[i] = c_u32(w[i - 16] + s0 + w[i - 7] + s1);
        }
    } else
#endif
    {
        for (i = 16; i < 64; i++) {
            unsigned int x = w[i - 15];
            unsigned int y = w[i - 2];
            unsigned int s0 = c_rotr32(x, 7) ^ c_rotr32(x, 18) ^ (x >> 3);
            unsigned int s1 = c_rotr32(y, 17) ^ c_rotr32(y, 19) ^ (y >> 10);
            w[i] = c_u32(w[i - 16] + s0 + w[i - 7] + s1);
        }
    }

    a = ctx->h[0]; b = ctx->h[1]; c = ctx->h[2]; d = ctx->h[3];
    e = ctx->h[4]; f = ctx->h[5]; g = ctx->h[6]; h = ctx->h[7];

    for (i = 0; i < 64; i++) {
        unsigned int S1, ch, temp1, S0, maj, temp2;
#ifdef __MAYN__
        if (g_crypto_bitop_base != 0) {
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = e;
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_B) = f;
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_C) = g;
            S1 = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_SIG1);
            ch = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_CH);
            temp1 = c_u32(h + S1 + ch + CRYPTO_SHA256_K[i] + w[i]);
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = a;
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_B) = b;
            *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_C) = c;
            S0 = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_SIG0);
            maj = *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_SHA256_MAJ);
            temp2 = c_u32(S0 + maj);
        } else
#endif
        {
            S1 = c_rotr32(e, 6) ^ c_rotr32(e, 11) ^ c_rotr32(e, 25);
            ch = (e & f) ^ ((~e & 0xFFFFFFFFu) & g);
            temp1 = c_u32(h + S1 + ch + CRYPTO_SHA256_K[i] + w[i]);
            S0 = c_rotr32(a, 2) ^ c_rotr32(a, 13) ^ c_rotr32(a, 22);
            maj = (a & b) ^ (a & c) ^ (b & c);
            temp2 = c_u32(S0 + maj);
        }
        h = g; g = f; f = e;
        e = c_u32(d + temp1);
        d = c; c = b; b = a;
        a = c_u32(temp1 + temp2);
    }

    ctx->h[0] = c_u32(ctx->h[0] + a);
    ctx->h[1] = c_u32(ctx->h[1] + b);
    ctx->h[2] = c_u32(ctx->h[2] + c);
    ctx->h[3] = c_u32(ctx->h[3] + d);
    ctx->h[4] = c_u32(ctx->h[4] + e);
    ctx->h[5] = c_u32(ctx->h[5] + f);
    ctx->h[6] = c_u32(ctx->h[6] + g);
    ctx->h[7] = c_u32(ctx->h[7] + h);
}

void crypto_sha256_init(crypto_sha256_ctx_t *ctx) {
    ctx->h[0] = 0x6a09e667u; ctx->h[1] = 0xbb67ae85u;
    ctx->h[2] = 0x3c6ef372u; ctx->h[3] = 0xa54ff53au;
    ctx->h[4] = 0x510e527fu; ctx->h[5] = 0x9b05688cu;
    ctx->h[6] = 0x1f83d9abu; ctx->h[7] = 0x5be0cd19u;
    ctx->count_lo = 0;
    ctx->count_hi = 0;
    ctx->buflen = 0;
}

void crypto_sha256_update(crypto_sha256_ctx_t *ctx, const unsigned char *data, int len) {
    int pos = 0, i;
    unsigned int old_lo;
    if (len <= 0) return;
    old_lo = ctx->count_lo;
    ctx->count_lo = c_u32(old_lo + ((unsigned int)len << 3));
    ctx->count_hi = c_u32(ctx->count_hi + ((unsigned int)len >> 29) +
                         (ctx->count_lo < old_lo));
    while (pos < len) {
        int chunk = 64 - (int)ctx->buflen;
        if (chunk > len - pos) chunk = len - pos;
        for (i = 0; i < chunk; i++)
            ctx->buf[ctx->buflen + i] = (unsigned int)(data[pos + i] & 0xFFu);
        ctx->buflen += chunk;
        pos += chunk;
        if (ctx->buflen == 64) {
            crypto_sha256_compress(ctx, ctx->buf);
            ctx->buflen = 0;
        }
    }
}

void crypto_sha256_final(crypto_sha256_ctx_t *ctx, unsigned char out[32]) {
    unsigned int hi = ctx->count_hi;
    unsigned int lo = ctx->count_lo;
    int i;

    ctx->buf[ctx->buflen++] = 0x80u;
    if (ctx->buflen > 56) {
        while (ctx->buflen < 64) ctx->buf[ctx->buflen++] = 0;
        crypto_sha256_compress(ctx, ctx->buf);
        ctx->buflen = 0;
    }
    while (ctx->buflen < 56) ctx->buf[ctx->buflen++] = 0;
    ctx->buf[56] = (hi >> 24) & 0xFFu;
    ctx->buf[57] = (hi >> 16) & 0xFFu;
    ctx->buf[58] = (hi >> 8)  & 0xFFu;
    ctx->buf[59] =  hi        & 0xFFu;
    ctx->buf[60] = (lo >> 24) & 0xFFu;
    ctx->buf[61] = (lo >> 16) & 0xFFu;
    ctx->buf[62] = (lo >> 8)  & 0xFFu;
    ctx->buf[63] =  lo        & 0xFFu;
    crypto_sha256_compress(ctx, ctx->buf);

    for (i = 0; i < 8; i++) c_store_be32(out + i * 4, ctx->h[i]);
}

void crypto_sha256(const unsigned char *data, int len, unsigned char out[32]) {
    crypto_sha256_ctx_t ctx;
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, data, len);
    crypto_sha256_final(&ctx, out);
}

/* ============================================================================
 * HMAC-SHA256 & HKDF (RFC 2104, RFC 5869, RFC 8446)
 * ============================================================================ */

void crypto_hmac_sha256(const unsigned char *key, int key_len,
                        const unsigned char *msg, int msg_len,
                        unsigned char out[32]) {
    unsigned char kpad[64], ipad[64], opad[64], inner[32];
    crypto_sha256_ctx_t ctx;
    int i;

    c_memset(kpad, 0, 64);
    if (key_len > 64) crypto_sha256(key, key_len, kpad);
    else c_memcpy(kpad, key, key_len);
    for (i = 0; i < 64; i++) {
        ipad[i] = (unsigned char)((kpad[i] ^ 0x36u) & 0xFFu);
        opad[i] = (unsigned char)((kpad[i] ^ 0x5cu) & 0xFFu);
    }
    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, ipad, 64);
    crypto_sha256_update(&ctx, msg, msg_len);
    crypto_sha256_final(&ctx, inner);

    crypto_sha256_init(&ctx);
    crypto_sha256_update(&ctx, opad, 64);
    crypto_sha256_update(&ctx, inner, 32);
    crypto_sha256_final(&ctx, out);
}

void crypto_hkdf_extract(const unsigned char *salt, int salt_len,
                         const unsigned char *ikm, int ikm_len,
                         unsigned char prk[32]) {
    unsigned char zeros[32];
    if (!salt || salt_len == 0) {
        c_memset(zeros, 0, 32);
        salt = zeros;
        salt_len = 32;
    }
    crypto_hmac_sha256(salt, salt_len, ikm, ikm_len, prk);
}

void crypto_hkdf_expand(const unsigned char prk[32],
                        const unsigned char *info, int info_len,
                        unsigned char *okm, int okm_len) {
    unsigned char t[32], buf[32 + 128 + 1];
    int tlen = 0, pos = 0, i;
    unsigned char ctr = 1;

    while (pos < okm_len) {
        int n = 0;
        for (i = 0; i < tlen; i++) buf[n++] = t[i];
        for (i = 0; i < info_len && n < 160; i++) buf[n++] = info[i];
        buf[n++] = ctr++;
        crypto_hmac_sha256(prk, 32, buf, n, t);
        tlen = 32;
        for (i = 0; i < 32 && pos < okm_len; i++) okm[pos++] = t[i];
    }
}

void crypto_hkdf_expand_label(const unsigned char secret[32],
                              const char *label,
                              const unsigned char *context, int context_len,
                              unsigned char *out, int out_len) {
    unsigned char info[128];
    const char *prefix = "tls13 ";
    int plen = 6, llen = c_strlen(label), n = 0, i;

    c_store_be16(info + n, (unsigned int)out_len); n += 2;
    info[n++] = (unsigned char)((plen + llen) & 0xFFu);
    for (i = 0; i < plen; i++) info[n++] = (unsigned char)prefix[i];
    for (i = 0; i < llen; i++) info[n++] = (unsigned char)label[i];
    info[n++] = (unsigned char)(context_len & 0xFFu);
    for (i = 0; i < context_len; i++) info[n++] = context[i];
    crypto_hkdf_expand(secret, info, n, out, out_len);
}

void crypto_derive_secret(const unsigned char secret[32],
                          const char *label,
                          const crypto_sha256_ctx_t *transcript,
                          unsigned char out[32]) {
    crypto_sha256_ctx_t copy;
    unsigned char hash[32];
    if (transcript) copy = *transcript;
    else crypto_sha256_init(&copy);
    crypto_sha256_final(&copy, hash);
    crypto_hkdf_expand_label(secret, label, hash, 32, out, 32);
}

/* ============================================================================
 * ChaCha20 (RFC 8439) — HW-accelerated ROTL32 via TILE_BITOP
 * ============================================================================ */

#define C_CC_QR(a, b, c, d) \
    do { \
        a = c_u32(a + b); d = c_rotl32(d ^ a, 16); \
        c = c_u32(c + d); b = c_rotl32(b ^ c, 12); \
        a = c_u32(a + b); d = c_rotl32(d ^ a, 8);  \
        c = c_u32(c + d); b = c_rotl32(b ^ c, 7);  \
    } while (0)

static void crypto_chacha20_init(const unsigned char key[32], unsigned int counter,
                           const unsigned char nonce[12], unsigned int st[16]) {
    int i;

    st[0]  = 0x61707865u; st[1]  = 0x3320646eu;
    st[2]  = 0x79622d32u; st[3]  = 0x6b206574u;
    for (i = 0; i < 8; i++) st[4 + i] = c_load_le32(key + i * 4);
    st[12] = c_u32(counter);
    st[13] = c_load_le32(nonce + 0);
    st[14] = c_load_le32(nonce + 4);
    st[15] = c_load_le32(nonce + 8);
}

static void crypto_chacha20_block_state(const unsigned int st[16], unsigned char out[64]) {
    unsigned int w[16];
    int i;
    for (i = 0; i < 16; i++) w[i] = st[i];
    for (i = 0; i < 10; i++) {
        C_CC_QR(w[0], w[4], w[8],  w[12]);
        C_CC_QR(w[1], w[5], w[9],  w[13]);
        C_CC_QR(w[2], w[6], w[10], w[14]);
        C_CC_QR(w[3], w[7], w[11], w[15]);
        C_CC_QR(w[0], w[5], w[10], w[15]);
        C_CC_QR(w[1], w[6], w[11], w[12]);
        C_CC_QR(w[2], w[7], w[8],  w[13]);
        C_CC_QR(w[3], w[4], w[9],  w[14]);
    }
    for (i = 0; i < 16; i++) c_store_le32(out + i * 4, c_u32(w[i] + st[i]));
}

void crypto_chacha20_block(const unsigned char key[32], unsigned int counter,
                           const unsigned char nonce[12], unsigned char out[64]) {
    unsigned int st[16];
    crypto_chacha20_init(key, counter, nonce, st);
    crypto_chacha20_block_state(st, out);
}

void crypto_chacha20_xor(const unsigned char key[32], unsigned int counter,
                         const unsigned char nonce[12],
                         const unsigned char *in, unsigned char *out, int len) {
    unsigned char ks[64];
    unsigned int st[16];
    int pos = 0, i;
    if (len <= 0) return;
    crypto_chacha20_init(key, counter, nonce, st);
    while (pos < len) {
        int chunk = len - pos;
        if (chunk > 64) chunk = 64;
        crypto_chacha20_block_state(st, ks);
        st[12] = c_u32(st[12] + 1u);
        for (i = 0; i < chunk; i++) {
            out[pos + i] = (unsigned char)((in[pos + i] ^ ks[i]) & 0xFFu);
        }
        pos += chunk;
    }
}

/* ============================================================================
 * Poly1305 & AEAD_CHACHA20_POLY1305 (RFC 8439)
 * ============================================================================ */

static void crypto_poly1305_init(unsigned int r[17], unsigned int h[17],
                                 const unsigned char key[32]) {
    int i;
    for (i = 0; i < 16; i++) r[i] = key[i] & 0xFFu;
    r[16] = 0;
    r[3]  &= 15u; r[7]  &= 15u; r[11] &= 15u; r[15] &= 15u;
    r[4]  &= 252u; r[8] &= 252u; r[12] &= 252u;
    for (i = 0; i < 17; i++) h[i] = 0;

}

static void crypto_poly1305_block(const unsigned int r[17], unsigned int h[17],
                                  const unsigned char *msg, int len) {
    unsigned int c[17], prod[34], u;
    int i, j;
    for (i = 0; i < 17; i++) c[i] = 0;
    for (i = 0; i < len; i++) c[i] = msg[i] & 0xFFu;
    c[len] = 1u;
    u = 0;
    for (i = 0; i < 17; i++) { u += h[i] + c[i]; h[i] = u & 0xFFu; u >>= 8; }
    for (i = 0; i < 34; i++) prod[i] = 0;
    /* The clamped key has only 16 nonzero byte limbs. */
    for (i = 0; i < 17; i++)
        for (j = 0; j < 16; j++)
            prod[i + j] += h[i] * r[j];
    u = 0;
    for (i = 0; i < 34; i++) { u += prod[i]; prod[i] = u & 0xFFu; u >>= 8; }
    u = prod[16] & 3u;
    for (i = 0; i < 17; i++) h[i] = prod[i];
    h[16] = u;
    for (i = 0; i < 17; i++) {
        unsigned int hi = (prod[16 + i] >> 2) | ((prod[17 + i] & 3u) << 6);
        h[i] += hi * 5u;
    }
    u = 0;
    for (i = 0; i < 17; i++) { u += h[i]; h[i] = u & 0xFFu; u >>= 8; }
    u = (h[16] >> 2) * 5u;
    h[16] &= 3u;
    for (i = 0; i < 17; i++) { u += h[i]; h[i] = u & 0xFFu; u >>= 8; }
}

static void crypto_poly1305_final(unsigned int h[17], const unsigned char key[32],
                                  unsigned char tag[16]) {
    unsigned int s[17];
    int i;
    {
        unsigned int g[17], u = 5u, mask, neg;
        for (i = 0; i < 16; i++) { u += h[i]; g[i] = u & 0xFFu; u >>= 8; }
        u += h[16]; g[16] = u & 0xFFu;
        mask = (g[16] >> 2) ? 0xFFu : 0x00u;
        neg = mask ^ 0xFFu;
        for (i = 0; i < 16; i++) h[i] = (h[i] & neg) | (g[i] & mask);
    }

    for (i = 0; i < 16; i++) s[i] = key[16 + i] & 0xFFu;
    {
        unsigned int u = 0;
        for (i = 0; i < 16; i++) {
            u += h[i] + s[i];
            tag[i] = (unsigned char)(u & 0xFFu);
            u >>= 8;
        }
    }
}

void crypto_poly1305_mac(const unsigned char key[32], const unsigned char *msg,
                         int msg_len, unsigned char tag[16]) {
    unsigned int r[17], h[17];
    int pos = 0;
    crypto_poly1305_init(r, h, key);
    while (pos < msg_len) {
        int chunk = msg_len - pos;
        if (chunk > 16) chunk = 16;
        crypto_poly1305_block(r, h, msg + pos, chunk);
        pos += chunk;
    }
    crypto_poly1305_final(h, key, tag);
}

/* AEAD pads each section to a full block before authenticating lengths.
 * Keep only a single block on the stack, independent of record size. */
static void crypto_poly1305_padded(const unsigned int r[17], unsigned int h[17],
                                   const unsigned char *data, int len) {
    unsigned char tail[16];
    int pos = 0, i;
    while (len - pos >= 16) {
        crypto_poly1305_block(r, h, data + pos, 16);
        pos += 16;
    }
    if (pos < len) {
        for (i = 0; i < 16; i++) tail[i] = i < len - pos ? data[pos + i] : 0;
        crypto_poly1305_block(r, h, tail, 16);
    }
}

static void crypto_poly1305_aead_tag(const unsigned char otk[32],
                                     const unsigned char *aad, int aad_len,
                                     const unsigned char *ct, int ct_len,
                                     unsigned char tag[16]) {
    unsigned int r[17], h[17];
    unsigned char lengths[16];
    crypto_poly1305_init(r, h, otk);
    crypto_poly1305_padded(r, h, aad, aad_len);
    crypto_poly1305_padded(r, h, ct, ct_len);
    c_store_le32(lengths, (unsigned int)aad_len);
    c_store_le32(lengths + 4, 0u);
    c_store_le32(lengths + 8, (unsigned int)ct_len);
    c_store_le32(lengths + 12, 0u);
    crypto_poly1305_block(r, h, lengths, 16);
    crypto_poly1305_final(h, otk, tag);
}

void crypto_aead_encrypt(const unsigned char key[32], const unsigned char nonce[12],
                         const unsigned char *aad, int aad_len,
                         const unsigned char *pt, int pt_len,
                         unsigned char *ct, unsigned char tag[16]) {
    unsigned char otk[64];
    crypto_chacha20_block(key, 0u, nonce, otk);
    crypto_chacha20_xor(key, 1u, nonce, pt, ct, pt_len);
    crypto_poly1305_aead_tag(otk, aad, aad_len, ct, pt_len, tag);
}

int crypto_aead_decrypt(const unsigned char key[32], const unsigned char nonce[12],
                        const unsigned char *aad, int aad_len,
                        const unsigned char *ct, int ct_len,
                        const unsigned char tag[16], unsigned char *pt) {
    unsigned char otk[64], expect[16];
    crypto_chacha20_block(key, 0u, nonce, otk);
    crypto_poly1305_aead_tag(otk, aad, aad_len, ct, ct_len, expect);
    if (!crypto_ct_memeq(expect, tag, 16)) return CRYPTO_ERR_BAD_MAC;
    crypto_chacha20_xor(key, 1u, nonce, ct, pt, ct_len);
    return CRYPTO_OK;
}

/* ============================================================================
 * AES-128 Block Encrypt (FIPS 197) — HW-accelerated via TILE_BITOP
 * ============================================================================ */

static const unsigned char CRYPTO_AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static unsigned char c_aes_xtime(unsigned char x) {
    return (unsigned char)(((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u)) & 0xFFu);
}

static unsigned int c_aes_subword(unsigned int w) {
#ifdef __MAYN__
    if (g_crypto_bitop_base != 0) {
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = w & 0xFFFFFFFFu;
        return *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_AES_SBOX);
    }
#endif
    return ((unsigned int)CRYPTO_AES_SBOX[(w >> 24) & 0xFFu] << 24) |
           ((unsigned int)CRYPTO_AES_SBOX[(w >> 16) & 0xFFu] << 16) |
           ((unsigned int)CRYPTO_AES_SBOX[(w >> 8)  & 0xFFu] << 8)  |
            (unsigned int)CRYPTO_AES_SBOX[w & 0xFFu];
}

static unsigned int c_aes_mixcol(unsigned int w) {
#ifdef __MAYN__
    if (g_crypto_bitop_base != 0) {
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = w & 0xFFFFFFFFu;
        return *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_AES_MIXCOL);
    }
#endif
    unsigned char s0 = (unsigned char)((w >> 24) & 0xFFu);
    unsigned char s1 = (unsigned char)((w >> 16) & 0xFFu);
    unsigned char s2 = (unsigned char)((w >> 8)  & 0xFFu);
    unsigned char s3 = (unsigned char)(w & 0xFFu);
    unsigned char r0 = (unsigned char)(c_aes_xtime(s0) ^ c_aes_xtime(s1) ^ s1 ^ s2 ^ s3);
    unsigned char r1 = (unsigned char)(s0 ^ c_aes_xtime(s1) ^ c_aes_xtime(s2) ^ s2 ^ s3);
    unsigned char r2 = (unsigned char)(s0 ^ s1 ^ c_aes_xtime(s2) ^ c_aes_xtime(s3) ^ s3);
    unsigned char r3 = (unsigned char)(c_aes_xtime(s0) ^ s0 ^ s1 ^ s2 ^ c_aes_xtime(s3));
    return ((unsigned int)r0 << 24) | ((unsigned int)r1 << 16) |
           ((unsigned int)r2 << 8)  |  (unsigned int)r3;
}

void crypto_aes128_encrypt(const unsigned char key[16],
                           const unsigned char in[16],
                           unsigned char out[16]) {
    static const unsigned char RCON[10] = {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};
    unsigned int rk[44];
    unsigned char st[16], tmp[16];
    int i, r;

    for (i = 0; i < 4; i++) {
        rk[i] = ((unsigned int)(key[i * 4 + 0] & 0xFFu) << 24) |
                ((unsigned int)(key[i * 4 + 1] & 0xFFu) << 16) |
                ((unsigned int)(key[i * 4 + 2] & 0xFFu) << 8)  |
                 (unsigned int)(key[i * 4 + 3] & 0xFFu);
    }
    for (i = 4; i < 44; i++) {
        unsigned int t = rk[i - 1];
        if ((i & 3) == 0) {
            t = ((t << 8) | (t >> 24)) & 0xFFFFFFFFu;
            t = c_aes_subword(t) ^ ((unsigned int)RCON[(i >> 2) - 1] << 24);
        }
        rk[i] = rk[i - 4] ^ t;
    }

    for (i = 0; i < 16; i++) st[i] = (unsigned char)(in[i] & 0xFFu);
    for (i = 0; i < 4; i++) {
        st[i * 4 + 0] ^= (unsigned char)((rk[i] >> 24) & 0xFFu);
        st[i * 4 + 1] ^= (unsigned char)((rk[i] >> 16) & 0xFFu);
        st[i * 4 + 2] ^= (unsigned char)((rk[i] >> 8)  & 0xFFu);
        st[i * 4 + 3] ^= (unsigned char)(rk[i] & 0xFFu);
    }

    for (r = 1; r <= 10; r++) {
        /* SubBytes (4 bytes per call) */
        for (i = 0; i < 4; i++) {
            unsigned int w = ((unsigned int)st[i * 4 + 0] << 24) |
                             ((unsigned int)st[i * 4 + 1] << 16) |
                             ((unsigned int)st[i * 4 + 2] << 8)  |
                              (unsigned int)st[i * 4 + 3];
            w = c_aes_subword(w);
            st[i * 4 + 0] = (unsigned char)((w >> 24) & 0xFFu);
            st[i * 4 + 1] = (unsigned char)((w >> 16) & 0xFFu);
            st[i * 4 + 2] = (unsigned char)((w >> 8)  & 0xFFu);
            st[i * 4 + 3] = (unsigned char)(w & 0xFFu);
        }
        /* ShiftRows */
        for (i = 0; i < 4; i++) {
            tmp[i * 4 + 0] = st[((i + 0) & 3) * 4 + 0];
            tmp[i * 4 + 1] = st[((i + 1) & 3) * 4 + 1];
            tmp[i * 4 + 2] = st[((i + 2) & 3) * 4 + 2];
            tmp[i * 4 + 3] = st[((i + 3) & 3) * 4 + 3];
        }
        c_memcpy(st, tmp, 16);
        /* MixColumns (rounds 1..9) */
        if (r < 10) {
            for (i = 0; i < 4; i++) {
                unsigned int w = ((unsigned int)st[i * 4 + 0] << 24) |
                                 ((unsigned int)st[i * 4 + 1] << 16) |
                                 ((unsigned int)st[i * 4 + 2] << 8)  |
                                  (unsigned int)st[i * 4 + 3];
                w = c_aes_mixcol(w);
                st[i * 4 + 0] = (unsigned char)((w >> 24) & 0xFFu);
                st[i * 4 + 1] = (unsigned char)((w >> 16) & 0xFFu);
                st[i * 4 + 2] = (unsigned char)((w >> 8)  & 0xFFu);
                st[i * 4 + 3] = (unsigned char)(w & 0xFFu);
            }
        }
        /* AddRoundKey */
        for (i = 0; i < 4; i++) {
            unsigned int k = rk[r * 4 + i];
            st[i * 4 + 0] ^= (unsigned char)((k >> 24) & 0xFFu);
            st[i * 4 + 1] ^= (unsigned char)((k >> 16) & 0xFFu);
            st[i * 4 + 2] ^= (unsigned char)((k >> 8)  & 0xFFu);
            st[i * 4 + 3] ^= (unsigned char)(k & 0xFFu);
        }
    }
    c_memcpy(out, st, 16);
}

unsigned int crypto_clmul32(unsigned int a, unsigned int b) {
#ifdef __MAYN__
    if (g_crypto_bitop_base != 0) {
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_A) = a & 0xFFFFFFFFu;
        *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_B) = b & 0xFFFFFFFFu;
        return *(volatile unsigned int *)(g_crypto_bitop_base + BITOP_CLMUL) & 0xFFFFFFFFu;
    }
#endif
    unsigned int lo = 0;
    int i;
    a &= 0xFFFFFFFFu;
    b &= 0xFFFFFFFFu;
    for (i = 0; i < 32; i++) {
        if ((b >> i) & 1u) lo ^= c_u32(a << i);
    }
    return lo;
}

/* ============================================================================
 * X25519 (RFC 7748) — overflow-free 32-byte limbs in GF(2^255 - 19)
 * ============================================================================ */

#ifdef CRYPTO_X25519_LEGACY
typedef unsigned int cfe_t[32];

static void cfe_zero(cfe_t o) { int i; for (i = 0; i < 32; i++) o[i] = 0; }
static void cfe_one(cfe_t o)  { cfe_zero(o); o[0] = 1; }
static void cfe_copy(cfe_t o, const cfe_t a) { int i; for (i = 0; i < 32; i++) o[i] = a[i]; }

static void cfe_reduce(cfe_t o) {
    unsigned int c = 0;
    int i;
    for (i = 0; i < 32; i++) { c += o[i]; o[i] = c & 0xFFu; c >>= 8; }
    c = ((c << 1) + (o[31] >> 7)) * 19u;
    o[31] &= 0x7Fu;
    for (i = 0; i < 32; i++) { c += o[i]; o[i] = c & 0xFFu; c >>= 8; }
}

static void cfe_freeze(cfe_t o) {
    unsigned int g[32], c = 19u, mask, neg;
    int i;
    cfe_reduce(o);
    cfe_reduce(o);
    for (i = 0; i < 31; i++) { c += o[i]; g[i] = c & 0xFFu; c >>= 8; }
    c += o[31]; g[31] = c & 0x7Fu;
    mask = (c >> 7) ? 0xFFu : 0x00u;
    neg = mask ^ 0xFFu;
    for (i = 0; i < 32; i++) o[i] = (o[i] & neg) | (g[i] & mask);
}

static void cfe_add(cfe_t o, const cfe_t a, const cfe_t b) {
    int i;
    for (i = 0; i < 32; i++) o[i] = a[i] + b[i];
    cfe_reduce(o);
}

static void cfe_sub(cfe_t o, const cfe_t a, const cfe_t b) {
    int i, carry = 0;
    unsigned int two_p[32];
    for (i = 0; i < 32; i++) two_p[i] = 0xFFu;
    two_p[0] = 0xDAu;
    for (i = 0; i < 32; i++) {
        int v = (int)a[i] + (int)two_p[i] - (int)b[i] + carry;
        o[i] = (unsigned int)(v & 0xFF);
        carry = v >> 8;
    }
    if (carry != 0) {
        int c2 = carry * 38;
        for (i = 0; i < 32; i++) {
            c2 += (int)o[i];
            o[i] = (unsigned int)(c2 & 0xFF);
            c2 >>= 8;
        }
    }
    cfe_reduce(o);
}

static void cfe_mul(cfe_t o, const cfe_t a, const cfe_t b) {
#if (defined(__MAYN64__) || !defined(__MAYN__)) && !defined(CRYPTO_X25519_SMALL_WORDS)
    /* Pack pairs of byte limbs on machines with a 64-bit word. The largest
     * folded coefficient is below 16 * 65535^2 * 39 < 2^42. Keep the byte
     * representation at the boundary so the ladder and encoding are shared. */
    unsigned long long t[32], packed_b[16], c = 0;
    int i, j;
    for (i = 0; i < 32; i++) t[i] = 0;
    for (i = 0; i < 16; i++)
        packed_b[i] = (b[2 * i] & 0xFFu) | ((b[2 * i + 1] & 0xFFu) << 8);
    for (i = 0; i < 16; i++) {
        unsigned long long ai = (a[2 * i] & 0xFFu) | ((a[2 * i + 1] & 0xFFu) << 8);
        for (j = 0; j < 16; j++) t[i + j] += ai * packed_b[j];
    }
    for (i = 0; i < 16; i++) {
        c += t[i] + 38u * t[i + 16];
        o[2 * i] = (unsigned int)(c & 0xFFu);
        o[2 * i + 1] = (unsigned int)((c >> 8) & 0xFFu);
        c >>= 16;
    }
    c *= 38u;
    for (i = 0; i < 32; i++) { c += o[i]; o[i] = (unsigned int)(c & 0xFFu); c >>= 8; }
#else
    unsigned int t[64], c = 0;
    int i, j;
    for (i = 0; i < 64; i++) t[i] = 0;
    for (i = 0; i < 32; i++) {
        unsigned int ai = a[i] & 0xFFu;
        unsigned int *dst = t + i;
        const unsigned int *src = b;
        for (j = 0; j < 32; j += 4) {
            dst[0] += ai * (src[0] & 0xFFu);
            dst[1] += ai * (src[1] & 0xFFu);
            dst[2] += ai * (src[2] & 0xFFu);
            dst[3] += ai * (src[3] & 0xFFu);
            dst += 4;
            src += 4;
        }
    }
    for (i = 0; i < 31; i++) {
        c += t[i] + 38u * t[i + 32];
        o[i] = c & 0xFFu;
        c >>= 8;
    }
    c += t[31] + 38u * t[63];
    o[31] = c & 0xFFu;
    c = (c >> 8) * 38u;
    for (i = 0; i < 32; i++) { c += o[i]; o[i] = c & 0xFFu; c >>= 8; }
#endif
    cfe_reduce(o);
}

static void cfe_sq(cfe_t o, const cfe_t a) {
#if (defined(__MAYN64__) || !defined(__MAYN__)) && !defined(CRYPTO_X25519_SMALL_WORDS)
    unsigned long long t[32], packed[16], c = 0;
    int i, j;
    for (i = 0; i < 32; i++) t[i] = 0;
    for (i = 0; i < 16; i++)
        packed[i] = (a[2 * i] & 0xFFu) | ((a[2 * i + 1] & 0xFFu) << 8);
    /* Each off-diagonal product appears twice in a square. */
    for (i = 0; i < 16; i++) {
        t[2 * i] += packed[i] * packed[i];
        for (j = i + 1; j < 16; j++) t[i + j] += 2u * packed[i] * packed[j];
    }
    for (i = 0; i < 16; i++) {
        c += t[i] + 38u * t[i + 16];
        o[2 * i] = (unsigned int)(c & 0xFFu);
        o[2 * i + 1] = (unsigned int)((c >> 8) & 0xFFu);
        c >>= 16;
    }
    c *= 38u;
    for (i = 0; i < 32; i++) { c += o[i]; o[i] = (unsigned int)(c & 0xFFu); c >>= 8; }
#else
    /* The unrolled byte-limb multiply is faster on the MAYN32 compiler. */
    cfe_mul(o, a, a);
    return;
#endif
    cfe_reduce(o);
}

static void cfe_cswap(cfe_t p, cfe_t q, unsigned int b) {
    unsigned int mask = (b & 1u) ? 0xFFu : 0x00u;
    int i;
    for (i = 0; i < 32; i++) {
        unsigned int t = mask & (p[i] ^ q[i]);
        p[i] ^= t; q[i] ^= t;
    }
}

static void cfe_decode(cfe_t o, const unsigned char point[32]) {
    int i;
    for (i = 0; i < 32; i++) o[i] = point[i] & 0xFFu;
    o[31] &= 0x7Fu;
}
static void cfe_encode(unsigned char out[32], const cfe_t a) {
    int i;
    for (i = 0; i < 32; i++) out[i] = (unsigned char)(a[i] & 0xFFu);
}
#else
#include "crypto_x25519.h"
#endif

/* Fixed addition chain for a^(2^255-21): 254 squares, 11 multiplies.
 * All loop counts are public constants. */
static void cfe_inv(cfe_t o, const cfe_t a) {
    cfe_t t0, t1, t2, t3;
    int i;
    cfe_sq(t0, a);
    cfe_sq(t1, t0); cfe_sq(t1, t1);
    cfe_mul(t1, a, t1);
    cfe_mul(t0, t0, t1);
    cfe_sq(t2, t0);
    cfe_mul(t1, t1, t2); /* 2^5 - 1 */
    cfe_sq(t2, t1);
    for (i = 1; i < 5; i++) cfe_sq(t2, t2);
    cfe_mul(t1, t2, t1); /* 2^10 - 1 */
    cfe_sq(t2, t1);
    for (i = 1; i < 10; i++) cfe_sq(t2, t2);
    cfe_mul(t2, t2, t1); /* 2^20 - 1 */
    cfe_sq(t3, t2);
    for (i = 1; i < 20; i++) cfe_sq(t3, t3);
    cfe_mul(t2, t3, t2); /* 2^40 - 1 */
    for (i = 0; i < 10; i++) cfe_sq(t2, t2);
    cfe_mul(t1, t2, t1); /* 2^50 - 1 */
    cfe_sq(t2, t1);
    for (i = 1; i < 50; i++) cfe_sq(t2, t2);
    cfe_mul(t2, t2, t1); /* 2^100 - 1 */
    cfe_sq(t3, t2);
    for (i = 1; i < 100; i++) cfe_sq(t3, t3);
    cfe_mul(t2, t3, t2); /* 2^200 - 1 */
    for (i = 0; i < 50; i++) cfe_sq(t2, t2);
    cfe_mul(t1, t2, t1); /* 2^250 - 1 */
    for (i = 0; i < 5; i++) cfe_sq(t1, t1);
    cfe_mul(o, t1, t0);
}

#ifdef CRYPTO_X25519_LEGACY
/* The ladder's public constant needs only one multiply per byte limb. */
static void cfe_mul121666(cfe_t o, const cfe_t a) {
    unsigned int carry = 0;
    int i;
    for (i = 0; i < 32; i++) {
        carry += (a[i] & 0xFFu) * 121666u;
        o[i] = carry & 0xFFu;
        carry >>= 8;
    }
    carry *= 38u;
    for (i = 0; i < 32; i++) {
        carry += o[i];
        o[i] = carry & 0xFFu;
        carry >>= 8;
    }
    cfe_reduce(o);
}
#endif

void crypto_x25519(unsigned char out[32], const unsigned char scalar[32],
                   const unsigned char point[32]) {
    unsigned char z[32];
    cfe_t x, a, b, c, d, e, f, t1, t2;
    unsigned int swap = 0;
    int i;

    c_memcpy(z, scalar, 32);
    z[31] = (unsigned char)((z[31] & 127u) | 64u);
    z[0]  = (unsigned char)(z[0] & 248u);
    cfe_decode(x, point);
    cfe_reduce(x);

    cfe_one(a); cfe_zero(b);
    cfe_copy(c, x); cfe_one(d);

    for (i = 254; i >= 0; i--) {
        unsigned int r = (unsigned int)((z[i >> 3] >> (i & 7)) & 1u);
        swap ^= r;
        cfe_cswap(a, c, swap);
        cfe_cswap(b, d, swap);
        swap = r;

        cfe_add(e, a, b);
        cfe_sub(f, a, b);
        cfe_add(t1, c, d);
        cfe_sub(t2, c, d);
        cfe_mul(c, t1, f);
        cfe_mul(d, t2, e);
        cfe_add(t1, c, d);
        cfe_sub(t2, c, d);
        cfe_sq(c, t1);
        cfe_sq(d, t2);
        cfe_mul(d, d, x);
        cfe_sq(a, e);
        cfe_sq(b, f);
        cfe_sub(t1, a, b);
        cfe_mul(a, a, b);
        cfe_mul121666(t2, t1);
        cfe_add(b, b, t2);
        cfe_mul(b, b, t1);
    }
    cfe_cswap(a, c, swap);
    cfe_cswap(b, d, swap);
    cfe_inv(b, b);
    cfe_mul(a, a, b);
    cfe_freeze(a);
    cfe_encode(out, a);
}

void crypto_x25519_base(unsigned char out[32], const unsigned char scalar[32]) {
    unsigned char base[32];
    c_memset(base, 0, 32);
    base[0] = 9;
    crypto_x25519(out, scalar, base);
}

#endif /* MAYNIX_LIBC_CRYPTO_IMPL */
