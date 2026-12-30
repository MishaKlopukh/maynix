/*
 * tls.c — TLS 1.3 (RFC 8446) Client for MAYNIX built on crypto.c
 *
 * Automatically leases a TILE_BITOP (0xD00..0xD07) accelerator from the kernel
 * on tls_connect() via crypto_hw_acquire() and releases it on tls_close() (or
 * handshake failure), falling back transparently to software when unavailable.
 */
#ifndef MAYNIX_LIBC_TLS_IMPL
#define MAYNIX_LIBC_TLS_IMPL

#include "../include/libc/tls.h"
#include "crypto.c"

#ifdef __MAYN__
#ifndef MAYNIX_MEXE_SYS_H
#include "../include/libc/unistd.h"
#endif
#include "../include/maynix/hw.h"
#else
#include <unistd.h>
#endif

static int t_strlen(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void t_memcpy(unsigned char *d, const unsigned char *s, int n) {
    int i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)(s[i] & 0xFFu);
}

static void t_memset(unsigned char *d, unsigned char v, int n) {
    int i;
    for (i = 0; i < n; i++) d[i] = v;
}

static void t_store_be16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)((v >> 8) & 0xFFu);
    p[1] = (unsigned char)(v & 0xFFu);
}

static unsigned int t_load_be16(const unsigned char *p) {
    return (((unsigned int)(p[0] & 0xFFu)) << 8) | ((unsigned int)(p[1] & 0xFFu));
}

static int default_send(void *ctx, unsigned char *buf, int len) {
    tls_conn_t *c = (tls_conn_t *)ctx;
    return write(c->fd, (const char *)buf, len);
}

static int default_recv(void *ctx, unsigned char *buf, int len) {
    tls_conn_t *c = (tls_conn_t *)ctx;
    return read(c->fd, (char *)buf, len);
}

void tls_init_callbacks(tls_conn_t *c, void *io_ctx, tls_io_fn send_fn, tls_io_fn recv_fn) {
    t_memset((unsigned char *)c, 0, (int)sizeof(*c));
    c->io_ctx = io_ctx;
    c->send_fn = send_fn;
    c->recv_fn = recv_fn;
    c->fd = -1;
    crypto_sha256_init(&c->transcript);
}

static int send_all(tls_conn_t *c, const unsigned char *buf, int len) {
    int pos = 0;
    while (pos < len) {
        int n = c->send_fn(c->io_ctx, (unsigned char *)(buf + pos), len - pos);
        if (n <= 0) return TLS_ERR_IO;
        pos += n;
    }
    return TLS_OK;
}

static int recv_all(tls_conn_t *c, unsigned char *buf, int len) {
    int pos = 0;
    while (pos < len) {
        int n = c->recv_fn(c->io_ctx, buf + pos, len - pos);
        if (n <= 0) return TLS_ERR_IO;
        pos += n;
    }
    return TLS_OK;
}

static void make_nonce(const unsigned char iv[12], unsigned int seq_lo, unsigned int seq_hi,
                       unsigned char nonce[12]) {
    int i;
    t_memcpy(nonce, iv, 12);
    for (i = 0; i < 4; i++) nonce[11 - i] ^= (unsigned char)((seq_lo >> (i * 8)) & 0xFFu);
    for (i = 0; i < 4; i++) nonce[7 - i]  ^= (unsigned char)((seq_hi >> (i * 8)) & 0xFFu);
}

static void inc_seq(unsigned int *lo, unsigned int *hi) {
    *lo = (*lo + 1u) & 0xFFFFFFFFu;
    if (*lo == 0u) *hi = (*hi + 1u) & 0xFFFFFFFFu;
}

static void derive_traffic_keys(const unsigned char secret[32],
                                unsigned char key[32], unsigned char iv[12]) {
    crypto_hkdf_expand_label(secret, "key", 0, 0, key, 32);
    crypto_hkdf_expand_label(secret, "iv", 0, 0, iv, 12);
}

static int send_plain_record(tls_conn_t *c, unsigned char rtype,
                             const unsigned char *data, int len) {
    unsigned char hdr[5];
    hdr[0] = rtype;
    hdr[1] = 0x03; hdr[2] = 0x03;
    t_store_be16(hdr + 3, (unsigned int)len);
    if (send_all(c, hdr, 5) != TLS_OK) return TLS_ERR_IO;
    return send_all(c, data, len);
}

static int send_enc_record(tls_conn_t *c, unsigned char inner_type,
                           const unsigned char *data, int len) {
    unsigned char hdr[5], nonce[12];
    /* Reuse record scratch: MAYN userspace may share the small boot stack.
     * rx_buf must remain intact when writing with unread application data. */
    unsigned char *ct = c->rec_buf;
    int pt_len = len + 1;
    int ct_len = pt_len + TLS_TAG_LEN;

    if (len > TLS_MAX_RECORD) return TLS_ERR_OVERFLOW;
    t_memcpy(ct, data, len);
    ct[len] = inner_type;

    hdr[0] = 23;
    hdr[1] = 0x03; hdr[2] = 0x03;
    t_store_be16(hdr + 3, (unsigned int)ct_len);

    make_nonce(c->c_iv, c->c_seq_lo, c->c_seq_hi, nonce);
    inc_seq(&c->c_seq_lo, &c->c_seq_hi);

    crypto_aead_encrypt(c->c_key, nonce, hdr, 5, ct, pt_len, ct, ct + pt_len);
    if (send_all(c, hdr, 5) != TLS_OK) return TLS_ERR_IO;
    return send_all(c, ct, ct_len);
}

static int recv_record_raw(tls_conn_t *c, unsigned char *rtype,
                           unsigned char hdr[5], int *rlen) {
    if (recv_all(c, hdr, 5) != TLS_OK) return TLS_ERR_IO;
    *rtype = hdr[0];
    *rlen = (int)t_load_be16(hdr + 3);
    if (*rlen > TLS_MAX_RECORD + 256) return TLS_ERR_OVERFLOW;
    if (recv_all(c, c->rec_buf, *rlen) != TLS_OK) return TLS_ERR_IO;
    return TLS_OK;
}

static int recv_enc_record(tls_conn_t *c, unsigned char *inner_type,
                           unsigned char *out, int *out_len) {
    unsigned char hdr[5], rtype = 0, nonce[12];
    int rlen = 0, pt_len, rc;

    while (1) {
        rc = recv_record_raw(c, &rtype, hdr, &rlen);
        if (rc != TLS_OK) return rc;
        if (rtype == 20) continue;
        if (rtype == 21) return TLS_ERR_ALERT;
        if (rtype != 23) return TLS_ERR_PROTO;
        if (rlen < TLS_TAG_LEN + 1) return TLS_ERR_PROTO;

        pt_len = rlen - TLS_TAG_LEN;
        make_nonce(c->s_iv, c->s_seq_lo, c->s_seq_hi, nonce);
        inc_seq(&c->s_seq_lo, &c->s_seq_hi);

        rc = crypto_aead_decrypt(c->s_key, nonce, hdr, 5,
                                 c->rec_buf, pt_len, c->rec_buf + pt_len, out);
        if (rc != CRYPTO_OK) return TLS_ERR_BAD_MAC;

        while (pt_len > 0 && out[pt_len - 1] == 0) pt_len--;
        if (pt_len == 0) return TLS_ERR_PROTO;
        *inner_type = out[pt_len - 1];
        *out_len = pt_len - 1;
        return TLS_OK;
    }
}

static int build_client_hello(unsigned char *out, const char *hostname,
                              const unsigned char client_random[32],
                              const unsigned char eph_pub[32]) {
    unsigned char ch[512];
    int n = 0, ext_start, ext_len, host_len = t_strlen(hostname);

    ch[n++] = 1; n += 3;
    ch[n++] = 0x03; ch[n++] = 0x03;
    t_memcpy(ch + n, client_random, 32); n += 32;
    ch[n++] = 0;
    t_store_be16(ch + n, 2); n += 2;
    ch[n++] = 0x13; ch[n++] = 0x03;
    ch[n++] = 1; ch[n++] = 0;

    ext_start = n; n += 2;

    if (host_len > 0 && host_len < 192) {
        t_store_be16(ch + n, 0x0000); n += 2;
        t_store_be16(ch + n, (unsigned int)(host_len + 5)); n += 2;
        t_store_be16(ch + n, (unsigned int)(host_len + 3)); n += 2;
        ch[n++] = 0;
        t_store_be16(ch + n, (unsigned int)host_len); n += 2;
        t_memcpy(ch + n, (const unsigned char *)hostname, host_len); n += host_len;
    }
    t_store_be16(ch + n, 0x002b); n += 2;
    t_store_be16(ch + n, 3); n += 2;
    ch[n++] = 2; ch[n++] = 0x03; ch[n++] = 0x04;
    t_store_be16(ch + n, 0x000a); n += 2;
    t_store_be16(ch + n, 4); n += 2;
    t_store_be16(ch + n, 2); n += 2;
    ch[n++] = 0x00; ch[n++] = 0x1d;
    t_store_be16(ch + n, 0x000d); n += 2;
    t_store_be16(ch + n, 8); n += 2;
    t_store_be16(ch + n, 6); n += 2;
    ch[n++] = 0x08; ch[n++] = 0x07;
    ch[n++] = 0x04; ch[n++] = 0x03;
    ch[n++] = 0x08; ch[n++] = 0x04;
    t_store_be16(ch + n, 0x0033); n += 2;
    t_store_be16(ch + n, 38); n += 2;
    t_store_be16(ch + n, 36); n += 2;
    ch[n++] = 0x00; ch[n++] = 0x1d;
    t_store_be16(ch + n, 32); n += 2;
    t_memcpy(ch + n, eph_pub, 32); n += 32;

    ext_len = n - ext_start - 2;
    t_store_be16(ch + ext_start, (unsigned int)ext_len);
    ch[1] = (unsigned char)(((n - 4) >> 16) & 0xFFu);
    ch[2] = (unsigned char)(((n - 4) >> 8)  & 0xFFu);
    ch[3] = (unsigned char)((n - 4) & 0xFFu);
    t_memcpy(out, ch, n);
    return n;
}

static int parse_server_hello(const unsigned char *msg, int len,
                              unsigned char server_pub[32]) {
    int pos = 0, sid_len, ext_len, ext_end, got_ver = 0, got_ks = 0;
    unsigned int cipher;

    if (len < 38 || msg[0] != 2) return TLS_ERR_PROTO;
    pos = 4 + 2 + 32;
    sid_len = msg[pos++];
    if (pos + sid_len + 3 > len) return TLS_ERR_PROTO;
    pos += sid_len;
    cipher = t_load_be16(msg + pos); pos += 2;
    if (cipher != 0x1303u) return TLS_ERR_CIPHER;
    pos++;
    if (pos + 2 > len) return TLS_ERR_PROTO;
    ext_len = (int)t_load_be16(msg + pos); pos += 2;
    ext_end = pos + ext_len;
    if (ext_end > len) return TLS_ERR_PROTO;

    while (pos + 4 <= ext_end) {
        unsigned int etype = t_load_be16(msg + pos);
        int elen = (int)t_load_be16(msg + pos + 2);
        pos += 4;
        if (pos + elen > ext_end) return TLS_ERR_PROTO;
        if (etype == 0x002bu && elen == 2) {
            if (t_load_be16(msg + pos) != 0x0304u) return TLS_ERR_VERSION;
            got_ver = 1;
        } else if (etype == 0x0033u && elen == 36) {
            if (t_load_be16(msg + pos) == 0x001du && t_load_be16(msg + pos + 2) == 32u) {
                t_memcpy(server_pub, msg + pos + 4, 32);
                got_ks = 1;
            }
        }
        pos += elen;
    }
    if (!got_ver) return TLS_ERR_VERSION;
    if (!got_ks) return TLS_ERR_PROTO;
    return TLS_OK;
}

int tls_connect_with_random(tls_conn_t *c, const char *hostname,
                            const unsigned char client_random[32],
                            const unsigned char eph_priv[32]) {
    unsigned char eph_pub[32], server_pub[32], shared[32];
    unsigned char zeros[32], early[32], derived[32], master[32];
    /* Hello construction and decrypted handshake records do not overlap. */
    unsigned char *ch_buf = c->rx_buf;
    unsigned char *dec = c->rx_buf;
    unsigned char hdr[5], rtype = 0;
    unsigned char fin_key[32], fin_verify[32], fin_msg[36];
    int ch_len, rlen = 0, dec_len = 0, got_fin = 0, cert_requested = 0, rc;

    crypto_x25519_base(eph_pub, eph_priv);
    ch_len = build_client_hello(ch_buf, hostname, client_random, eph_pub);
    crypto_sha256_update(&c->transcript, ch_buf, ch_len);
    rc = send_plain_record(c, 22, ch_buf, ch_len);
    if (rc != TLS_OK) return rc;

    do {
        rc = recv_record_raw(c, &rtype, hdr, &rlen);
        if (rc != TLS_OK) return rc;
    } while (rtype == 20);
    if (rtype != 22) return TLS_ERR_PROTO;

    rc = parse_server_hello(c->rec_buf, rlen, server_pub);
    if (rc != TLS_OK) return rc;
    crypto_sha256_update(&c->transcript, c->rec_buf, rlen);

    t_memset(zeros, 0, 32);
    crypto_x25519(shared, eph_priv, server_pub);
    crypto_hkdf_extract(zeros, 32, zeros, 32, early);
    crypto_derive_secret(early, "derived", 0, derived);
    crypto_hkdf_extract(derived, 32, shared, 32, c->hs_secret);

    crypto_derive_secret(c->hs_secret, "c hs traffic", &c->transcript, c->c_hs_secret);
    crypto_derive_secret(c->hs_secret, "s hs traffic", &c->transcript, c->s_hs_secret);
    derive_traffic_keys(c->c_hs_secret, c->c_key, c->c_iv);
    derive_traffic_keys(c->s_hs_secret, c->s_key, c->s_iv);
    c->c_seq_lo = c->c_seq_hi = 0;
    c->s_seq_lo = c->s_seq_hi = 0;

    while (!got_fin) {
        unsigned char itype = 0;
        int pos = 0;
        rc = recv_enc_record(c, &itype, dec, &dec_len);
        if (rc != TLS_OK) return rc;
        if (itype != 22) return TLS_ERR_PROTO;

        while (pos + 4 <= dec_len) {
            unsigned char htype = dec[pos];
            int hlen = ((int)dec[pos + 1] << 16) | ((int)dec[pos + 2] << 8) | (int)dec[pos + 3];
            if (pos + 4 + hlen > dec_len) return TLS_ERR_PROTO;
            if (htype == 13) {
                /* Initial-handshake CertificateRequest has an empty context.
                 * No client identity is configured; reply with an empty list. */
                if (cert_requested || hlen < 3 || dec[pos + 4] != 0 ||
                    t_load_be16(dec + pos + 5) != (unsigned int)(hlen - 3)) return TLS_ERR_PROTO;
                cert_requested = 1;
            }
            if (htype == 20) {
                unsigned char expect_hash[32], expect_fin[32];
                crypto_sha256_ctx_t tcopy = c->transcript;
                if (hlen != 32) return TLS_ERR_PROTO;
                crypto_sha256_final(&tcopy, expect_hash);
                crypto_hkdf_expand_label(c->s_hs_secret, "finished", 0, 0, fin_key, 32);
                crypto_hmac_sha256(fin_key, 32, expect_hash, 32, expect_fin);
                if (!crypto_ct_memeq(expect_fin, dec + pos + 4, 32)) return TLS_ERR_BAD_MAC;
                crypto_sha256_update(&c->transcript, dec + pos, 4 + hlen);
                got_fin = 1;
                pos += 4 + hlen;
                break;
            }
            crypto_sha256_update(&c->transcript, dec + pos, 4 + hlen);
            pos += 4 + hlen;
        }
    }

    crypto_derive_secret(c->hs_secret, "derived", 0, derived);
    crypto_hkdf_extract(derived, 32, zeros, 32, master);
    crypto_derive_secret(master, "c ap traffic", &c->transcript, c->c_app_secret);
    crypto_derive_secret(master, "s ap traffic", &c->transcript, c->s_app_secret);

    if (cert_requested) {
        unsigned char empty_cert[8] = {11, 0, 0, 4, 0, 0, 0, 0};
        rc = send_enc_record(c, 22, empty_cert, 8);
        if (rc != TLS_OK) return rc;
        crypto_sha256_update(&c->transcript, empty_cert, 8);
    }

    {
        unsigned char tr_hash[32];
        crypto_sha256_ctx_t tcopy = c->transcript;
        crypto_sha256_final(&tcopy, tr_hash);
        crypto_hkdf_expand_label(c->c_hs_secret, "finished", 0, 0, fin_key, 32);
        crypto_hmac_sha256(fin_key, 32, tr_hash, 32, fin_verify);
        fin_msg[0] = 20; fin_msg[1] = 0; fin_msg[2] = 0; fin_msg[3] = 32;
        t_memcpy(fin_msg + 4, fin_verify, 32);
        rc = send_enc_record(c, 22, fin_msg, 36);
        if (rc != TLS_OK) return rc;
    }

    derive_traffic_keys(c->c_app_secret, c->c_key, c->c_iv);
    derive_traffic_keys(c->s_app_secret, c->s_key, c->s_iv);
    c->c_seq_lo = c->c_seq_hi = 0;
    c->s_seq_lo = c->s_seq_hi = 0;
    c->established = 1;
    return TLS_OK;
}

int tls_connect(tls_conn_t *c, int fd, const char *hostname) {
    unsigned char rnd[32], priv[32];
    unsigned int seed = 0x9e3779b9u ^ (unsigned int)fd;
    int i, rc;

#ifdef __MAYN__
    seed ^= *(volatile unsigned int *)MMIO_TIMER_CYCLES;
#endif
    tls_init_callbacks(c, c, default_send, default_recv);
    c->fd = fd;
    c->hw_leased = crypto_hw_acquire();
    for (i = 0; i < 32; i++) {
        seed = (seed * 1664525u + 1013904223u) & 0xFFFFFFFFu;
        rnd[i] = (unsigned char)((seed >> 16) & 0xFFu);
        seed = (seed * 1664525u + 1013904223u) & 0xFFFFFFFFu;
        priv[i] = (unsigned char)((seed >> 16) & 0xFFu);
    }
    rc = tls_connect_with_random(c, hostname, rnd, priv);
    if (rc != TLS_OK && c->hw_leased) {
        crypto_hw_release();
        c->hw_leased = 0;
    }
    return rc;
}

int tls_write(tls_conn_t *c, const unsigned char *buf, int len) {
    int pos = 0;
    if (!c->established || c->closed) return TLS_ERR_IO;
    while (pos < len) {
        int chunk = len - pos;
        int rc;
        if (chunk > TLS_MAX_RECORD) chunk = TLS_MAX_RECORD;
        rc = send_enc_record(c, 23, buf + pos, chunk);
        if (rc != TLS_OK) return rc;
        pos += chunk;
    }
    return pos;
}

int tls_read(tls_conn_t *c, unsigned char *buf, int max_len) {
    unsigned char itype = 0;
    int dec_len = 0, n, rc;
    if (!c->established || c->closed) return 0;

    if (c->rx_pos < c->rx_len) {
        n = c->rx_len - c->rx_pos;
        if (n > max_len) n = max_len;
        t_memcpy(buf, c->rx_buf + c->rx_pos, n);
        c->rx_pos += n;
        return n;
    }

    while (1) {
        rc = recv_enc_record(c, &itype, c->rx_buf, &dec_len);
        if (rc != TLS_OK) return rc;
        if (itype == 22) continue;
        if (itype == 21) {
            c->closed = 1;
            return dec_len == 2 && c->rx_buf[1] == 0 ? 0 : TLS_ERR_ALERT;
        }
        if (itype != 23) return TLS_ERR_PROTO;
        if (dec_len == 0) continue;
        c->rx_pos = 0;
        c->rx_len = dec_len;
        n = dec_len;
        if (n > max_len) n = max_len;
        t_memcpy(buf, c->rx_buf, n);
        c->rx_pos = n;
        return n;
    }
}

int tls_close(tls_conn_t *c) {
    unsigned char alert[2];
    if (c->established && !c->closed) {
        alert[0] = 1;
        alert[1] = 0;
        send_enc_record(c, 21, alert, 2);
        c->closed = 1;
    }
    if (c->hw_leased) {
        crypto_hw_release();
        c->hw_leased = 0;
    }
    return TLS_OK;
}

#endif /* MAYNIX_LIBC_TLS_IMPL */
