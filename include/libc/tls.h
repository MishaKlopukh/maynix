/*
 * tls.h — TLS 1.3 (RFC 8446) Client for MAYNIX built on crypto.h
 *
 * Cipher suite: TLS_CHACHA20_POLY1305_SHA256 (0x1303)
 * Key exchange: X25519 (RFC 7748)
 * KDF / Hash:   HKDF-SHA256 (RFC 5869) / SHA-256 (FIPS 180-4)
 *
 * Automatically leases a TILE_BITOP (0xD00..0xD07) unit from the kernel via
 * crypto_hw_acquire() on tls_connect() and releases it on tls_close().
 */
#ifndef MAYNIX_LIBC_TLS_H
#define MAYNIX_LIBC_TLS_H

#include "crypto.h"

/* Error codes */
#define TLS_OK               0
#define TLS_ERR_IO          -1
#define TLS_ERR_PROTO       -2
#define TLS_ERR_BAD_MAC     -3
#define TLS_ERR_VERSION     -4
#define TLS_ERR_CIPHER      -5
#define TLS_ERR_OVERFLOW    -6
#define TLS_ERR_ALERT       -7
#define TLS_ERR_EOF         -8

/* TLS 1.3 constants */
#define TLS_MAX_RECORD      4096
#define TLS_HEADER_LEN      5
#define TLS_TAG_LEN         16

/* Backwards-compatible aliases to crypto.h primitives */
typedef crypto_sha256_ctx_t tls_sha256_ctx_t;
#define tls_set_bitop_addr    crypto_set_bitop_addr
#define tls_sha256_init       crypto_sha256_init
#define tls_sha256_update     crypto_sha256_update
#define tls_sha256_final      crypto_sha256_final
#define tls_sha256            crypto_sha256
#define tls_hmac_sha256       crypto_hmac_sha256
#define tls_hkdf_extract      crypto_hkdf_extract
#define tls_hkdf_expand       crypto_hkdf_expand
#define tls_hkdf_expand_label crypto_hkdf_expand_label
#define tls_derive_secret     crypto_derive_secret
#define tls_chacha20_block    crypto_chacha20_block
#define tls_chacha20_xor      crypto_chacha20_xor
#define tls_poly1305_mac      crypto_poly1305_mac
#define tls_aead_encrypt      crypto_aead_encrypt
#define tls_aead_decrypt      crypto_aead_decrypt
#define tls_x25519            crypto_x25519
#define tls_x25519_base       crypto_x25519_base

/* Transport I/O callback (returns bytes transferred, <=0 on error/EOF) */
typedef int (*tls_io_fn)(void *ctx, unsigned char *buf, int len);

/* TLS 1.3 connection state */
typedef struct {
    int fd;
    void *io_ctx;
    tls_io_fn send_fn;
    tls_io_fn recv_fn;

    int established;
    int closed;
    int hw_leased;        /* 1 if this connection holds a kernel TILE_BITOP lease */
    int skip_cert_verify;

    unsigned char c_key[32];
    unsigned char c_iv[12];
    unsigned int  c_seq_lo;
    unsigned int  c_seq_hi;

    unsigned char s_key[32];
    unsigned char s_iv[12];
    unsigned int  s_seq_lo;
    unsigned int  s_seq_hi;

    unsigned char hs_secret[32];
    unsigned char c_hs_secret[32];
    unsigned char s_hs_secret[32];
    unsigned char c_app_secret[32];
    unsigned char s_app_secret[32];
    crypto_sha256_ctx_t transcript;

    unsigned char rx_buf[TLS_MAX_RECORD + 256];
    int rx_pos;
    int rx_len;

    unsigned char rec_buf[TLS_MAX_RECORD + 256];
} tls_conn_t;

/* TLS 1.3 Client API */
void tls_init_callbacks(tls_conn_t *c, void *io_ctx, tls_io_fn send_fn, tls_io_fn recv_fn);
int  tls_connect_with_random(tls_conn_t *c, const char *hostname,
                             const unsigned char client_random[32],
                             const unsigned char eph_priv[32]);
int  tls_connect(tls_conn_t *c, int fd, const char *hostname);
int  tls_write(tls_conn_t *c, const unsigned char *buf, int len);
int  tls_read(tls_conn_t *c, unsigned char *buf, int max_len);
int  tls_close(tls_conn_t *c);

#endif /* MAYNIX_LIBC_TLS_H */
