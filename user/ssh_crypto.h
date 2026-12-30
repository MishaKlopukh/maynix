/* SSH RSA-SHA256 and AES-CTR adapters. 16-bit Montgomery limbs work on
 * both MAYN32 and MAYN64; all intermediate products fit in 32 bits. */
#ifndef MAYNIX_SSH_CRYPTO_H
#define MAYNIX_SSH_CRYPTO_H
#include "../libc/crypto.c"
#define SSH_RSA_BYTES 256
#define SSH_RSA_LIMBS 128

typedef struct {
    unsigned int n[SSH_RSA_LIMBS];
    unsigned int rr[SSH_RSA_LIMBS];
    unsigned int inv;
    int limbs;
} ssh_rsa_t;

static void ssh_rsa_clear(void *p, int n) {
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n-- > 0) *v++ = 0;
}
static void ssh_mont(ssh_rsa_t *k, unsigned int *out,
                     const unsigned int *a, const unsigned int *b) {
    unsigned int t[SSH_RSA_LIMBS + 2], diff[SSH_RSA_LIMBS];
    unsigned int carry, z, m, borrow, mask;
    int i, j;
    for (j = 0; j < k->limbs + 2; j++) t[j] = 0;
    for (i = 0; i < k->limbs; i++) {
        carry = 0;
        for (j = 0; j < k->limbs; j++) {
            z = (t[j] + a[j] * b[i] + carry) & 0xFFFFFFFFu;
            t[j] = z & 65535; carry = z >> 16;
        }
        z = t[k->limbs] + carry;
        t[k->limbs] = z & 65535; t[k->limbs + 1] = z >> 16;
        m = (t[0] * k->inv) & 65535;
        carry = 0;
        for (j = 0; j < k->limbs; j++) {
            z = (t[j] + m * k->n[j] + carry) & 0xFFFFFFFFu;
            if (j) t[j - 1] = z & 65535;
            carry = z >> 16;
        }
        z = t[k->limbs] + carry;
        t[k->limbs - 1] = z & 65535;
        t[k->limbs] = t[k->limbs + 1] + (z >> 16);
    }
    borrow = 0;
    for (j = 0; j < k->limbs; j++) {
        z = (t[j] - k->n[j] - borrow) & 0xFFFFFFFFu;
        diff[j] = z & 65535; borrow = (z >> 31) & 1;
    }
    mask = 0u - (1u ^ ((t[k->limbs] - borrow) >> 31 & 1u));
    for (j = 0; j < k->limbs; j++) out[j] = (diff[j] & mask) | (t[j] & (~mask & 65535));
}
static int ssh_rsa_init_size(ssh_rsa_t *k, const unsigned char *n, int bytes) {
    unsigned int x = 1, carry, z, borrow, mask, tmp[SSH_RSA_LIMBS];
    int i, j;
    if ((bytes != 128 && bytes != 256) || !(n[0] & 128) || !(n[bytes - 1] & 1)) return -1;
    k->limbs = bytes / 2;
    for (i = 0; i < k->limbs; i++) {
        k->n[i] = n[bytes - 1 - 2 * i] | ((unsigned int)n[bytes - 2 - 2 * i] << 8);
        k->rr[i] = 0;
    }
    for (i = 0; i < 4; i++) x = (x * (2 - k->n[0] * x)) & 65535;
    k->inv = (0u - x) & 65535;
    k->rr[0] = 1;
    for (i = 0; i < k->limbs * 32; i++) {
        carry = 0;
        for (j = 0; j < k->limbs; j++) {
            z = (k->rr[j] << 1) | carry;
            k->rr[j] = z & 65535; carry = z >> 16;
        }
        borrow = 0;
        for (j = 0; j < k->limbs; j++) {
            z = (k->rr[j] - k->n[j] - borrow) & 0xFFFFFFFFu;
            tmp[j] = z & 65535; borrow = (z >> 31) & 1;
        }
        mask = 0u - (1u ^ (((carry - borrow) & 0xFFFFFFFFu) >> 31));
        for (j = 0; j < k->limbs; j++)
            k->rr[j] = (tmp[j] & mask) | (k->rr[j] & (~mask & 65535));
    }
    return 0;
}
/* Fixed operation count per exponent bit, including private exponents. */
static int ssh_rsa_pow(ssh_rsa_t *k, const unsigned char *in,
                       const unsigned char *exp, int en, unsigned char *out) {
    unsigned int a[SSH_RSA_LIMBS], r[SSH_RSA_LIMBS], v[SSH_RSA_LIMBS];
    unsigned int one[SSH_RSA_LIMBS], mask;
    int i, bit, j, cmp = 0;
    for (j = k->limbs - 1; j >= 0; j--) {
        a[j] = in[k->limbs * 2 - 1 - j * 2] | ((unsigned int)in[k->limbs * 2 - 2 - j * 2] << 8);
        if (!cmp && a[j] != k->n[j]) cmp = a[j] > k->n[j] ? 1 : -1;
        one[j] = 0;
    }
    if (cmp >= 0) return -1;
    one[0] = 1;
    ssh_mont(k, a, a, k->rr); ssh_mont(k, r, one, k->rr);
    for (i = 0; i < en; i++) for (bit = 7; bit >= 0; bit--) {
        ssh_mont(k, r, r, r); ssh_mont(k, v, r, a);
        mask = 0u - ((exp[i] >> bit) & 1u);
        for (j = 0; j < k->limbs; j++) r[j] = (v[j] & mask) | (r[j] & ~mask);
    }
    ssh_mont(k, r, r, one);
    for (j = 0; j < k->limbs; j++) {
        out[k->limbs * 2 - 1 - j * 2] = r[j] & 255;
        out[k->limbs * 2 - 2 - j * 2] = (r[j] >> 8) & 255;
    }
    ssh_rsa_clear(a, sizeof(a)); ssh_rsa_clear(r, sizeof(r));
    ssh_rsa_clear(v, sizeof(v)); ssh_rsa_clear(one, sizeof(one));
    return 0;
}
static int ssh_rsa_init(ssh_rsa_t *k, const unsigned char *n) {
    return ssh_rsa_init_size(k, n, 256);
}
/* Reduce a full-width encoded message modulo a 1024-bit CRT prime. */
static void ssh_rsa_reduce(ssh_rsa_t *k, const unsigned char *in, unsigned char *out) {
    unsigned int r[64], diff[64], z, carry, borrow, mask;
    int i, j;
    for (j = 0; j < 64; j++) r[j] = 0;
    for (i = 0; i < 2048; i++) {
        carry = (in[i / 8] >> (7 - i % 8)) & 1;
        for (j = 0; j < 64; j++) { z = (r[j] << 1) | carry; r[j] = z & 65535; carry = z >> 16; }
        borrow = 0;
        for (j = 0; j < 64; j++) { z = (r[j] - k->n[j] - borrow) & 0xFFFFFFFFu; diff[j] = z & 65535; borrow = z >> 31; }
        mask = 0u - (1u ^ (((carry - borrow) & 0xFFFFFFFFu) >> 31));
        for (j = 0; j < 64; j++) r[j] = (diff[j] & mask) | (r[j] & (~mask & 65535));
    }
    for (j = 0; j < 64; j++) { out[127 - 2 * j] = r[j] & 255; out[126 - 2 * j] = (r[j] >> 8) & 255; }
}
/* PKCS#1 CRT private operation: p,q,dP,dQ,qInv, 128 bytes each.
 * The caller must verify the result with the public key before releasing it. */
static int ssh_rsa_crt(const unsigned char *crt, const unsigned char *em, unsigned char *sig) {
    ssh_rsa_t kp, kq;
    unsigned char base[128], sp[128], sq[128];
    unsigned int a[64], b[64], qi[64], h[64], one[64], product[128];
    unsigned int z, borrow, carry, mask;
    int i, j, rc = -1;
    if (ssh_rsa_init_size(&kp, crt, 128) || ssh_rsa_init_size(&kq, crt + 128, 128)) goto done;
    ssh_rsa_reduce(&kp, em, base);
    if (ssh_rsa_pow(&kp, base, crt + 256, 128, sp)) goto done;
    ssh_rsa_reduce(&kq, em, base);
    if (ssh_rsa_pow(&kq, base, crt + 384, 128, sq)) goto done;
    /* Reduce sQ modulo p, then subtract from sP modulo p. */
    borrow = 0;
    for (j = 0; j < 64; j++) {
        b[j] = sq[127 - 2 * j] | ((unsigned int)sq[126 - 2 * j] << 8);
        a[j] = sp[127 - 2 * j] | ((unsigned int)sp[126 - 2 * j] << 8);
        qi[j] = crt[512 + 127 - 2 * j] | ((unsigned int)crt[512 + 126 - 2 * j] << 8);
        z = (b[j] - kp.n[j] - borrow) & 0xFFFFFFFFu; h[j] = z & 65535; borrow = z >> 31;
        one[j] = 0; product[j] = 0; product[j + 64] = 0;
    }
    mask = 0u - (1u ^ borrow);
    borrow = 0;
    for (j = 0; j < 64; j++) {
        b[j] = (h[j] & mask) | (b[j] & (~mask & 65535));
        z = (a[j] - b[j] - borrow) & 0xFFFFFFFFu; a[j] = z & 65535; borrow = z >> 31;
    }
    mask = 0u - borrow; carry = 0;
    for (j = 0; j < 64; j++) { z = a[j] + (kp.n[j] & mask) + carry; a[j] = z & 65535; carry = z >> 16; }
    one[0] = 1;
    ssh_mont(&kp, a, a, kp.rr); ssh_mont(&kp, qi, qi, kp.rr);
    ssh_mont(&kp, h, a, qi); ssh_mont(&kp, h, h, one);
    for (i = 0; i < 64; i++) {
        carry = 0;
        for (j = 0; j < 64; j++) {
            z = (product[i + j] + h[i] * kq.n[j] + carry) & 0xFFFFFFFFu;
            product[i + j] = z & 65535; carry = z >> 16;
        }
        product[i + 64] = carry;
    }
    carry = 0;
    for (j = 0; j < 128; j++) {
        z = product[j] + carry;
        if (j < 64) z += sq[127 - 2 * j] | ((unsigned int)sq[126 - 2 * j] << 8);
        product[j] = z & 65535; carry = z >> 16;
        sig[255 - 2 * j] = product[j] & 255; sig[254 - 2 * j] = (product[j] >> 8) & 255;
    }
    rc = 0;
done:
    ssh_rsa_clear(&kp, sizeof(kp)); ssh_rsa_clear(&kq, sizeof(kq));
    ssh_rsa_clear(base, sizeof(base)); ssh_rsa_clear(sp, sizeof(sp)); ssh_rsa_clear(sq, sizeof(sq));
    ssh_rsa_clear(a, sizeof(a)); ssh_rsa_clear(b, sizeof(b)); ssh_rsa_clear(qi, sizeof(qi));
    ssh_rsa_clear(h, sizeof(h)); ssh_rsa_clear(one, sizeof(one)); ssh_rsa_clear(product, sizeof(product));
    return rc;
}
static void ssh_rsa_em(const unsigned char *hash, unsigned char *em) {
    static const unsigned char prefix[19] = {
        0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,
        0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20
    };
    int i;
    em[0] = 0; em[1] = 1;
    for (i = 2; i < 204; i++) em[i] = 255;
    em[204] = 0;
    for (i = 0; i < 19; i++) em[205 + i] = prefix[i];
    for (i = 0; i < 32; i++) em[224 + i] = hash[i];
}
static void ssh_ctr(unsigned char *key, unsigned char *iv, unsigned char *b, int n) {
    unsigned char block[16];
    int i, j, pos = 0;
    while (pos < n) {
        crypto_aes128_encrypt(key, iv, block);
        for (i = 15; i >= 0; i--) { iv[i] = (iv[i] + 1) & 255; if (iv[i]) break; }
        for (j = 0; j < 16 && pos < n; j++) b[pos++] ^= block[j];
    }
}
static void ssh_pbkdf(const unsigned char *password, int n,
                      const unsigned char *salt, unsigned char *out) {
    unsigned char msg[36], u[32];
    int i, j;
    for (i = 0; i < 32; i++) msg[i] = salt[i];
    msg[32] = 0; msg[33] = 0; msg[34] = 0; msg[35] = 1;
    crypto_hmac_sha256(password, n, msg, 36, u);
    for (j = 0; j < 32; j++) out[j] = u[j];
    for (i = 1; i < 4096; i++) {
        crypto_hmac_sha256(password, n, u, 32, u);
        for (j = 0; j < 32; j++) out[j] ^= u[j];
    }
}
#endif
