/*
 * crypto.h — Hardware-Aware Cryptographic Library for MAYNIX
 *
 * Automatically leases a TILE_BITOP (0xD00..0xD07, class 0x000D) unit from
 * the kernel via SYS_RES_REQ / SYS_RES_REL on Portal 7, falling back cleanly
 * to constant-time software implementations when no hardware unit is present
 * or available. X25519 separately leases TILE_FIELDMUL (0xD50, class 0x000F)
 * on Portal 2 and batches complete field operations through it.
 *
 * Provides:
 *   - SHA-256 (FIPS 180-4) — HW-accelerated SUM0/SUM1/SIG0/SIG1/CH/MAJ
 *   - HMAC-SHA256 (RFC 2104) & HKDF / HKDF-Expand-Label (RFC 5869 / 8446)
 *   - ChaCha20 (RFC 8439) — HW-accelerated ROTL32
 *   - Poly1305 & AEAD_CHACHA20_POLY1305 (RFC 8439)
 *   - AES-128 block encrypt (FIPS 197) — HW-accelerated AES_SBOX / AES_MIXCOL
 *   - GF(2) carry-less multiply (crypto_clmul32) — HW-accelerated CLMUL
 *   - X25519 (RFC 7748) — batched field multiply/square tile with SW fallback
 */
#ifndef MAYNIX_LIBC_CRYPTO_H
#define MAYNIX_LIBC_CRYPTO_H

#define CRYPTO_OK            0
#define CRYPTO_ERR_BAD_MAC  -3
#define CRYPTO_MAX_AAD_CT   4608

typedef struct {
    unsigned int h[8];
    unsigned int count_lo;
    unsigned int count_hi;
    unsigned int buf[64]; /* 1 byte per word for MAYN portability */
    unsigned int buflen;
} crypto_sha256_ctx_t;

/* Hardware acceleration & kernel resource leasing */
int  crypto_hw_acquire(void);   /* Returns 1 if HW TILE_BITOP leased, 0 if SW fallback */
void crypto_hw_release(void);   /* Releases leased TILE_BITOP back to kernel */
int  crypto_hw_active(void);    /* Returns 1 if HW acceleration currently active */
int  crypto_field_hw_active(void); /* Returns 1 if the X25519 field tile is leased */
void crypto_set_bitop_addr(unsigned int base_addr); /* Direct bare-metal override */

/* SHA-256 */
void crypto_sha256_init(crypto_sha256_ctx_t *ctx);
void crypto_sha256_update(crypto_sha256_ctx_t *ctx, const unsigned char *data, int len);
void crypto_sha256_final(crypto_sha256_ctx_t *ctx, unsigned char out[32]);
void crypto_sha256(const unsigned char *data, int len, unsigned char out[32]);

/* HMAC-SHA256 & HKDF */
void crypto_hmac_sha256(const unsigned char *key, int key_len,
                        const unsigned char *msg, int msg_len,
                        unsigned char out[32]);
void crypto_hkdf_extract(const unsigned char *salt, int salt_len,
                         const unsigned char *ikm, int ikm_len,
                         unsigned char prk[32]);
void crypto_hkdf_expand(const unsigned char prk[32],
                        const unsigned char *info, int info_len,
                        unsigned char *okm, int okm_len);
void crypto_hkdf_expand_label(const unsigned char secret[32],
                              const char *label,
                              const unsigned char *context, int context_len,
                              unsigned char *out, int out_len);
void crypto_derive_secret(const unsigned char secret[32],
                          const char *label,
                          const crypto_sha256_ctx_t *transcript,
                          unsigned char out[32]);

/* ChaCha20 & Poly1305 & AEAD */
void crypto_chacha20_block(const unsigned char key[32], unsigned int counter,
                           const unsigned char nonce[12], unsigned char out[64]);
void crypto_chacha20_xor(const unsigned char key[32], unsigned int counter,
                         const unsigned char nonce[12],
                         const unsigned char *in, unsigned char *out, int len);
void crypto_poly1305_mac(const unsigned char key[32],
                         const unsigned char *msg, int msg_len,
                         unsigned char tag[16]);
void crypto_aead_encrypt(const unsigned char key[32], const unsigned char nonce[12],
                         const unsigned char *aad, int aad_len,
                         const unsigned char *pt, int pt_len,
                         unsigned char *ct, unsigned char tag[16]);
int  crypto_aead_decrypt(const unsigned char key[32], const unsigned char nonce[12],
                         const unsigned char *aad, int aad_len,
                         const unsigned char *ct, int ct_len,
                         const unsigned char tag[16], unsigned char *pt);

/* AES-128 & GF(2) carry-less multiply */
void crypto_aes128_encrypt(const unsigned char key[16],
                           const unsigned char in[16],
                           unsigned char out[16]);
unsigned int crypto_clmul32(unsigned int a, unsigned int b);

/* X25519 (RFC 7748) */
void crypto_x25519(unsigned char out[32], const unsigned char scalar[32],
                   const unsigned char point[32]);
void crypto_x25519_base(unsigned char out[32], const unsigned char scalar[32]);

/* Constant-time byte compare (returns 1 if equal, 0 otherwise) */
int  crypto_ct_memeq(const unsigned char *a, const unsigned char *b, int n);

#endif /* MAYNIX_LIBC_CRYPTO_H */
