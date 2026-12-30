/* SSH-2 transport: RFC 4253, RFC 8332 and RFC 8731. Deliberately one
 * algorithm suite; unsupported negotiation and rekey requests fail closed. */
#ifndef MAYNIX_SSH_TRANSPORT_H
#define MAYNIX_SSH_TRANSPORT_H
#include "ssh_crypto.h"
#define SSH_PACKET 35000
#define SSH_OUT 4096
#define SSH_VERSION "SSH-2.0-MAYNIX_1.0"

typedef struct { unsigned char *p; int n, at, cap, bad; } ssh_buf_t;
typedef struct {
    int fd, server, txcrypt, rxcrypt, got, want, header, peer_ext;
    unsigned int txseq, rxseq, txbytes, rxbytes;
    unsigned char tx[SSH_OUT + 64], rx[SSH_PACKET + 64];
    unsigned char txkey[16], rxkey[16], txiv[16], rxiv[16], txmac[32], rxmac[32];
    unsigned char hash[32], shared[32], private_key[32], public_key[32], peer_key[32];
    unsigned char host_n[256], host_d[256], host_crt[640], pin[32];
    char peer_version[256];
    unsigned char local_kex[512], peer_kex[4096], host_blob[280];
    int local_kex_n, peer_kex_n, host_blob_n;
    ssh_rsa_t rsa;
} ssh_t;
static ssh_t ss;
static unsigned char ssh_message[SSH_OUT];
static const char *ssh_stage = "initialization";
static int ssh_verbose;
static void ssh_set_stage(const char *stage) {
    ssh_stage = stage;
    if (ssh_verbose) u_printf("%s: %s\n", ss.server ? "sshd" : "ssh", stage);
}

static void sb_init(ssh_buf_t *b, unsigned char *p, int cap) {
    b->p = p; b->n = 0; b->at = 0; b->cap = cap; b->bad = 0;
}
static void sb_byte(ssh_buf_t *b, int c) {
    if (b->n >= b->cap) { b->bad = 1; return; }
    b->p[b->n++] = c & 255;
}
static void sb_u32(ssh_buf_t *b, unsigned int v) {
    sb_byte(b, (v >> 24) & 255); sb_byte(b, (v >> 16) & 255);
    sb_byte(b, (v >> 8) & 255); sb_byte(b, v & 255);
}
static void sb_raw(ssh_buf_t *b, const unsigned char *p, int n) {
    int i;
    if (n < 0 || n > b->cap - b->n) { b->bad = 1; return; }
    for (i = 0; i < n; i++) b->p[b->n++] = p[i];
}
static void sb_string(ssh_buf_t *b, const unsigned char *p, int n) { sb_u32(b, n); sb_raw(b, p, n); }
static void sb_text(ssh_buf_t *b, const char *s) { sb_string(b, (const unsigned char *)s, strlen(s)); }
static void sb_mpint(ssh_buf_t *b, const unsigned char *p, int n) {
    while (n && *p == 0) { p++; n--; }
    sb_u32(b, n + (n && (p[0] & 128) ? 1 : 0));
    if (n && (p[0] & 128)) sb_byte(b, 0);
    sb_raw(b, p, n);
}
static int sg_byte(ssh_buf_t *b) {
    if (b->at >= b->n) { b->bad = 1; return 0; }
    return b->p[b->at++] & 255;
}
static unsigned int sg_u32(ssh_buf_t *b) {
    unsigned int v = sg_byte(b);
    v = (v << 8) | sg_byte(b); v = (v << 8) | sg_byte(b); return ((v << 8) | sg_byte(b)) & 0xFFFFFFFFu;
}
static unsigned char *sg_string(ssh_buf_t *b, int *n) {
    unsigned int len = sg_u32(b);
    unsigned char *p = b->p + b->at;
    *n = 0;
    if (b->bad || len > (unsigned int)(b->n - b->at)) { b->bad = 1; return p; }
    *n = len; b->at += len; return p;
}
static int sg_text(ssh_buf_t *b, const char *text) {
    int n;
    unsigned char *p = sg_string(b, &n);
    return !b->bad && n == strlen(text) && memcmp(p, text, n) == 0;
}
static void ssh_put32(unsigned char *b, unsigned int v) {
    b[0] = (v >> 24) & 255; b[1] = (v >> 16) & 255; b[2] = (v >> 8) & 255; b[3] = v & 255;
}
static unsigned int ssh_get32(unsigned char *b) {
    return (((unsigned int)b[0] << 24) | ((unsigned int)b[1] << 16) | ((unsigned int)b[2] << 8) | b[3]) & 0xFFFFFFFFu;
}
static void ssh_wipe(void *p, int n) { volatile unsigned char *v = (volatile unsigned char *)p; while (n-- > 0) *v++ = 0; }
static int ssh_random(unsigned char *p, int n) { return getrandom((char *)p, n) == n ? 0 : -1; }

static int ssh_send(ssh_buf_t *b) {
    int block = ss.txcrypt ? 16 : 8;
    int pad = block - ((b->n + 5) % block), total;
    unsigned char mac[32];
    if (b->bad || b->n < 1 || b->n > SSH_OUT - 32 || ss.txbytes > 0x10000000u || ss.txseq >= 1000000) return -1;
    if (pad < 4) pad += block;
    total = b->n + pad + 5;
    ssh_put32(ss.tx, ss.txseq); ssh_put32(ss.tx + 4, total - 4); ss.tx[8] = pad;
    memcpy(ss.tx + 9, b->p, b->n);
    if (ssh_random(ss.tx + 9 + b->n, pad) < 0) return -1;
    if (ss.txcrypt) {
        crypto_hmac_sha256(ss.txmac, 32, ss.tx, total + 4, mac);
        ssh_ctr(ss.txkey, ss.txiv, ss.tx + 4, total);
        memcpy(ss.tx + 4 + total, mac, 32);
    }
    if (remote_write(ss.fd, (char *)ss.tx + 4, total + (ss.txcrypt ? 32 : 0)) < 0) return -1;
    ss.txseq++; ss.txbytes += total;
    return 0;
}
/* Incremental reader. Decrypt only complete AES blocks, authenticate the
 * complete packet before exposing any payload, and bound untrusted sizes. */
static int ssh_recv(ssh_buf_t *b) {
    int block = ss.rxcrypt ? 16 : 8, n, take, total, pad;
    unsigned int len;
    unsigned char mac[32];
    if (ss.rxbytes > 0x10000000u || ss.rxseq >= 1000000) return -1;
    if (!ss.want) ss.want = block;
    n = m_sock_avail(ss.fd);
    if (n < 0) return -1;
    if (!n) return 0;
    take = ss.want - ss.got;
    if (take > n) take = n;
    n = read(ss.fd, (char *)ss.rx + 4 + ss.got, take);
    if (n <= 0) return -1;
    ss.got += n;
    if (ss.got < ss.want) return 0;
    if (!ss.header) {
        if (ss.rxcrypt) ssh_ctr(ss.rxkey, ss.rxiv, ss.rx + 4, block);
        len = ssh_get32(ss.rx + 4);
        if (len < 6 || len > SSH_PACKET || ((len + 4) % block)) return -1;
        ss.header = 1; ss.want = len + 4 + (ss.rxcrypt ? 32 : 0);
        if (ss.got < ss.want) return 0;
    }
    total = ss.want - (ss.rxcrypt ? 32 : 0);
    if (ss.rxcrypt) {
        ssh_ctr(ss.rxkey, ss.rxiv, ss.rx + 4 + block, total - block);
        ssh_put32(ss.rx, ss.rxseq);
        crypto_hmac_sha256(ss.rxmac, 32, ss.rx, total + 4, mac);
        if (!crypto_ct_memeq(mac, ss.rx + 4 + total, 32)) return -1;
    }
    pad = ss.rx[8];
    if (pad < 4 || pad > total - 6) return -1;
    sb_init(b, ss.rx + 9, total - pad - 5); b->n = total - pad - 5;
    ss.got = 0; ss.want = 0; ss.header = 0;
    ss.rxseq++; ss.rxbytes += total;
    return b->n;
}
static int ssh_next(ssh_buf_t *b) {
    unsigned int start = u_ticks();
    while (1) {
        int n = ssh_recv(b);
        if (n < 0) return -1;
        if (n > 0) {
            int msg = sg_byte(b);
            if (msg == 1) return -1;
            if (msg == 7) {
                unsigned int count = sg_u32(b), i;
                int len;
                if (!ss.rxcrypt || count > 32) return -1;
                for (i = 0; i < count; i++) { sg_string(b, &len); sg_string(b, &len); }
                if (b->bad || b->at != b->n) return -1;
                continue;
            }
            if (msg != 2 && msg != 4) return msg; /* IGNORE / DEBUG */
        }
        if ((((unsigned int)u_ticks() - start) & 0xFFFFFFFFu) > 2000000000u) return -1;
        sched_yield();
    }
}
static int ssh_version(void) {
    int i = 0, lines = 0, n;
    char c;
    unsigned int start = u_ticks();
    if (remote_write(ss.fd, SSH_VERSION "\r\n", strlen(SSH_VERSION) + 2) < 0) return -1;
    while (lines < 50) {
        n = m_sock_avail(ss.fd);
        if (n < 0) return -1;
        if (n > 0) {
            if (read(ss.fd, &c, 1) != 1) return -1;
            if (c == '\n') {
                if (i && ss.peer_version[i - 1] == '\r') i--;
                ss.peer_version[i] = 0;
                if (!strncmp(ss.peer_version, "SSH-", 4)) return strncmp(ss.peer_version, "SSH-2.0-", 8) ? -1 : 0;
                i = 0; lines++;
            } else {
                if (!c || i >= 254) return -1;
                ss.peer_version[i++] = c;
            }
        }
        if ((((unsigned int)u_ticks() - start) & 0xFFFFFFFFu) > 2000000000u) return -1;
        sched_yield();
    }
    return -1;
}
static int ssh_has(const unsigned char *p, int n, const char *alg) {
    int i = 0, j, an = strlen(alg);
    while (i < n) {
        j = i; while (j < n && p[j] != ',') j++;
        if (j - i == an && !memcmp(p + i, alg, an)) return 1;
        i = j + 1;
    }
    return 0;
}
static int ssh_kexinit(void) {
    ssh_buf_t b;
    unsigned char cookie[16], *p;
    int n, i;
    if (ssh_random(cookie, 16) < 0) return -1;
    sb_init(&b, ss.local_kex, 512); sb_byte(&b, 20); sb_raw(&b, cookie, 16);
    sb_text(&b, ss.server ? "curve25519-sha256,ext-info-s" : "curve25519-sha256,ext-info-c"); sb_text(&b, "rsa-sha2-256");
    sb_text(&b, "aes128-ctr"); sb_text(&b, "aes128-ctr");
    sb_text(&b, "hmac-sha2-256"); sb_text(&b, "hmac-sha2-256");
    sb_text(&b, "none"); sb_text(&b, "none"); sb_text(&b, ""); sb_text(&b, "");
    sb_byte(&b, 0); sb_u32(&b, 0); ss.local_kex_n = b.n;
    if (ssh_send(&b) < 0 || ssh_next(&b) != 20 || b.n > 4096) return -1;
    memcpy(ss.peer_kex, b.p, b.n); ss.peer_kex_n = b.n;
    for (i = 0; i < 16; i++) sg_byte(&b);
    for (i = 0; i < 10; i++) {
        const char *alg = i == 0 ? "curve25519-sha256" : i == 1 ? "rsa-sha2-256" : i < 4 ? "aes128-ctr" : i < 6 ? "hmac-sha2-256" : "none";
        p = sg_string(&b, &n);
        if (i == 0) ss.peer_ext = ssh_has(p, n, ss.server ? "ext-info-c" : "ext-info-s");
        if (i < 8 && !ssh_has(p, n, alg)) return -1;
    }
    if (sg_byte(&b)) return -1; /* optimistic guessed exchanges unsupported */
    sg_u32(&b);
    return b.bad || b.at != b.n ? -1 : 0;
}
static void ssh_hash_string(crypto_sha256_ctx_t *h, const unsigned char *p, int n) {
    unsigned char len[4]; ssh_put32(len, n);
    crypto_sha256_update(h, len, 4); crypto_sha256_update(h, p, n);
}
static int ssh_exchange_hash(void) {
    crypto_sha256_ctx_t h;
    unsigned char mp[40]; ssh_buf_t b;
    int i, nonzero = 0;
    crypto_x25519(ss.shared, ss.private_key, ss.peer_key);
    for (i = 0; i < 32; i++) nonzero |= ss.shared[i];
    ssh_wipe(ss.private_key, 32);
    if (!nonzero) return -1;
    crypto_sha256_init(&h);
    ssh_hash_string(&h, (unsigned char *)(ss.server ? ss.peer_version : SSH_VERSION), strlen(ss.server ? ss.peer_version : SSH_VERSION));
    ssh_hash_string(&h, (unsigned char *)(ss.server ? SSH_VERSION : ss.peer_version), strlen(ss.server ? SSH_VERSION : ss.peer_version));
    ssh_hash_string(&h, ss.server ? ss.peer_kex : ss.local_kex, ss.server ? ss.peer_kex_n : ss.local_kex_n);
    ssh_hash_string(&h, ss.server ? ss.local_kex : ss.peer_kex, ss.server ? ss.local_kex_n : ss.peer_kex_n);
    ssh_hash_string(&h, ss.host_blob, ss.host_blob_n);
    ssh_hash_string(&h, ss.server ? ss.peer_key : ss.public_key, 32);
    ssh_hash_string(&h, ss.server ? ss.public_key : ss.peer_key, 32);
    sb_init(&b, mp, 40); sb_mpint(&b, ss.shared, 32);
    crypto_sha256_update(&h, mp, b.n); crypto_sha256_final(&h, ss.hash);
    return 0;
}
static void ssh_derive(unsigned char *out, int n, int letter) {
    crypto_sha256_ctx_t h; unsigned char tmp[80], digest[32]; ssh_buf_t b;
    sb_init(&b, tmp, 80); sb_mpint(&b, ss.shared, 32); sb_raw(&b, ss.hash, 32); sb_byte(&b, letter);
    crypto_sha256_init(&h); crypto_sha256_update(&h, tmp, b.n);
    crypto_sha256_update(&h, ss.hash, 32); crypto_sha256_final(&h, digest);
    memcpy(out, digest, n); ssh_wipe(tmp, 80); ssh_wipe(digest, 32);
}
static int ssh_signature(unsigned char *sig, const unsigned char *message, int n, int sign) {
    unsigned char hash[32], em[256], decoded[256], e[3];
    int rc;
    crypto_sha256(message, n, hash); ssh_rsa_em(hash, em);
    if (ssh_rsa_init(&ss.rsa, ss.host_n) < 0) return -1;
    e[0] = 1; e[1] = 0; e[2] = 1;
    rc = sign ? ssh_rsa_crt(ss.host_crt, em, sig) : 0;
    if (rc == 0) {
        rc = ssh_rsa_pow(&ss.rsa, sig, e, 3, decoded);
        if (rc == 0 && !crypto_ct_memeq(em, decoded, 256)) rc = -1;
    }
    ssh_wipe(decoded, 256); ssh_wipe(em, 256);
    return rc;
}
static void ssh_host_blob(void) {
    ssh_buf_t b; unsigned char e[3]; e[0] = 1; e[1] = 0; e[2] = 1;
    sb_init(&b, ss.host_blob, 280); sb_text(&b, "ssh-rsa"); sb_string(&b, e, 3); sb_mpint(&b, ss.host_n, 256);
    ss.host_blob_n = b.n;
}
static int ssh_parse_host(unsigned char *p, int n) {
    ssh_buf_t b; unsigned char *v; int len;
    sb_init(&b, p, n); b.n = n;
    if (!sg_text(&b, "ssh-rsa")) return -1;
    v = sg_string(&b, &len);
    if (len != 3 || v[0] != 1 || v[1] != 0 || v[2] != 1) return -1;
    v = sg_string(&b, &len);
    if (b.bad || b.at != b.n || len != 257 || v[0] != 0 || !(v[1] & 128)) return -1;
    memcpy(ss.host_n, v + 1, 256); return 0;
}
static int ssh_handshake(void) {
    ssh_buf_t b, inner;
    unsigned char sig[256], blob[280], *p, digest[32];
    int n, sn;
    ssh_set_stage("version");
    if (ssh_version() < 0) return -1;
    ssh_set_stage("algorithm negotiation");
    if (ssh_kexinit() < 0) return -1;
    ssh_set_stage("key exchange");
    if (ssh_random(ss.private_key, 32) < 0) return -1;
    ssh_set_stage("X25519 ephemeral key");
    crypto_x25519_base(ss.public_key, ss.private_key);
    ssh_set_stage("peer exchange");
    if (!ss.server) {
        sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 30); sb_string(&b, ss.public_key, 32);
        if (ssh_send(&b) < 0 || ssh_next(&b) != 31) return -1;
        p = sg_string(&b, &n);
        if (b.bad || n > 280 || ssh_parse_host(p, n) < 0) return -1;
        memcpy(ss.host_blob, p, n); ss.host_blob_n = n;
        crypto_sha256(p, n, digest);
        ssh_set_stage("host key verification");
        if (!crypto_ct_memeq(digest, ss.pin, 32)) return -1;
        p = sg_string(&b, &n); if (n != 32 || b.bad) return -1; memcpy(ss.peer_key, p, 32);
        p = sg_string(&b, &n); if (b.bad || b.at != b.n) return -1;
        sb_init(&inner, p, n); inner.n = n;
        if (!sg_text(&inner, "rsa-sha2-256")) return -1;
        p = sg_string(&inner, &sn);
        if (inner.bad || inner.at != inner.n || sn < 1 || sn > 256) return -1;
        memset(sig, 0, 256); memcpy(sig + 256 - sn, p, sn);
        if (ssh_exchange_hash() < 0 || ssh_signature(sig, ss.hash, 32, 0) < 0) return -1;
    } else {
        if (ssh_next(&b) != 30) return -1;
        p = sg_string(&b, &n); if (b.bad || b.at != b.n || n != 32) return -1;
        memcpy(ss.peer_key, p, 32); ssh_host_blob();
        if (ssh_exchange_hash() < 0) return -1;
        ssh_set_stage("RSA host signature");
        if (ssh_signature(sig, ss.hash, 32, 1) < 0) return -1;
        sb_init(&inner, blob, 280); sb_text(&inner, "rsa-sha2-256"); sb_string(&inner, sig, 256);
        sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 31);
        sb_string(&b, ss.host_blob, ss.host_blob_n); sb_string(&b, ss.public_key, 32); sb_string(&b, blob, inner.n);
        if (ssh_send(&b) < 0) return -1;
    }
    ssh_set_stage("new keys");
    ssh_derive(ss.txiv, 16, ss.server ? 'B' : 'A'); ssh_derive(ss.rxiv, 16, ss.server ? 'A' : 'B');
    ssh_derive(ss.txkey, 16, ss.server ? 'D' : 'C'); ssh_derive(ss.rxkey, 16, ss.server ? 'C' : 'D');
    ssh_derive(ss.txmac, 32, ss.server ? 'F' : 'E'); ssh_derive(ss.rxmac, 32, ss.server ? 'E' : 'F');
    ssh_wipe(ss.shared, 32); ssh_wipe(sig, 256);
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 21);
    if (ssh_send(&b) < 0) return -1;
    ss.txcrypt = 1;
    if (ssh_next(&b) != 21 || b.at != b.n) return -1;
    ss.rxcrypt = 1;
    if (ss.server && ss.peer_ext) {
        sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 7); sb_u32(&b, 1);
        sb_text(&b, "server-sig-algs"); sb_text(&b, "rsa-sha2-256");
        if (ssh_send(&b) < 0) return -1;
    }
    return 0;
}
#endif
