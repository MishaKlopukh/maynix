#include "../include/libc/tls.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void from_hex(const char *hex, unsigned char *out, int len) {
    for (int i = 0; i < len; i++) {
        unsigned int v = 0;
        sscanf(hex + i * 2, "%2x", &v);
        out[i] = (unsigned char)v;
    }
}

static void check_hex(const char *name, const unsigned char *got, const char *expect_hex, int len) {
    unsigned char exp[64];
    from_hex(expect_hex, exp, len);
    if (memcmp(got, exp, (size_t)len) != 0) {
        fprintf(stderr, "FAIL %s\n  got: ", name);
        for (int i = 0; i < len; i++) fprintf(stderr, "%02x", got[i]);
        fprintf(stderr, "\n  exp: %s\n", expect_hex);
        assert(0);
    }
    printf("PASS %s\n", name);
}

/* In-memory bidirectional pipe for TLS 1.3 loopback handshake test */
typedef struct {
    unsigned char buf[16384];
    int head, tail;
} pipe_q_t;

typedef struct {
    pipe_q_t *tx;
    pipe_q_t *rx;
} pipe_end_t;

static int pipe_send(void *ctx, unsigned char *data, int len) {
    pipe_end_t *p = (pipe_end_t *)ctx;
    for (int i = 0; i < len; i++) {
        p->tx->buf[p->tx->tail++] = data[i];
    }
    return len;
}

static int pipe_recv(void *ctx, unsigned char *data, int len) {
    pipe_end_t *p = (pipe_end_t *)ctx;
    int avail = p->rx->tail - p->rx->head;
    if (avail <= 0) return 0;
    if (len > avail) len = avail;
    memcpy(data, p->rx->buf + p->rx->head, (size_t)len);
    p->rx->head += len;
    return len;
}

/* Minimal RFC 8446 TLS 1.3 mock server for loopback handshake testing */
static void make_srv_nonce(const unsigned char iv[12], unsigned int seq, unsigned char nonce[12]) {
    memcpy(nonce, iv, 12);
    for (int i = 0; i < 4; i++) nonce[11 - i] ^= (unsigned char)((seq >> (i * 8)) & 0xFFu);
}

static void put_be16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)((v >> 8) & 0xFFu);
    p[1] = (unsigned char)(v & 0xFFu);
}

static void test_tls13_loopback(void) {
    pipe_q_t c2s, s2c;
    memset(&c2s, 0, sizeof(c2s));
    memset(&s2c, 0, sizeof(s2c));

    /* Run client handshake in two phases? No, build ServerHello directly in a mock transport! */
    /* Actually we can use two threads OR a tiny callback on first recv! */
    /* Simplest: run client in a state machine or verify full record exchange via custom recv_fn */
    (void)c2s; (void)s2c;
}

typedef struct {
    pipe_q_t c2s, s2c;
    int step;
    int request_cert;
    unsigned char s_priv[32], s_pub[32];
    unsigned char s_hs_key[32], s_hs_iv[12], c_hs_key[32], c_hs_iv[12];
    unsigned char s_ap_key[32], s_ap_iv[12], c_ap_key[32], c_ap_iv[12];
    unsigned char s_hs_secret[32], c_hs_secret[32];
    unsigned int s_hs_seq, c_hs_seq, s_ap_seq, c_ap_seq;
    tls_sha256_ctx_t tr;
} mock_srv_t;

static void mock_srv_send_enc(mock_srv_t *s, const unsigned char key[32], const unsigned char iv[12],
                              unsigned int *seq, unsigned char inner_type,
                              const unsigned char *data, int len) {
    unsigned char hdr[5], nonce[12], pt[TLS_MAX_RECORD + 1], ct[TLS_MAX_RECORD + 1 + TLS_TAG_LEN];
    int pt_len = len + 1, ct_len = pt_len + 16;
    memcpy(pt, data, (size_t)len);
    pt[len] = inner_type;
    hdr[0] = 23; hdr[1] = 0x03; hdr[2] = 0x03;
    put_be16(hdr + 3, (unsigned int)ct_len);
    make_srv_nonce(iv, (*seq)++, nonce);
    tls_aead_encrypt(key, nonce, hdr, 5, pt, pt_len, ct, ct + pt_len);
    memcpy(s->s2c.buf + s->s2c.tail, hdr, 5); s->s2c.tail += 5;
    memcpy(s->s2c.buf + s->s2c.tail, ct, (size_t)ct_len); s->s2c.tail += ct_len;
}

static void mock_srv_respond_hello(mock_srv_t *s) {
    /* Parse ClientHello from c2s */
    unsigned char *ch = s->c2s.buf + 5;
    int ch_len = (s->c2s.buf[3] << 8) | s->c2s.buf[4];
    int pos = 4 + 2 + 32;
    pos += 1 + ch[pos]; /* skip sid */
    pos += 2 + ((ch[pos] << 8) | ch[pos + 1]); /* skip ciphers */
    pos += 1 + ch[pos]; /* skip comp */
    int ext_len = (ch[pos] << 8) | ch[pos + 1]; pos += 2;
    int ext_end = pos + ext_len;
    unsigned char c_pub[32];
    memset(c_pub, 0, 32);
    while (pos + 4 <= ext_end) {
        int et = (ch[pos] << 8) | ch[pos + 1];
        int el = (ch[pos + 2] << 8) | ch[pos + 3];
        pos += 4;
        if (et == 0x0033 && el == 38) {
            memcpy(c_pub, ch + pos + 6, 32);
        }
        pos += el;
    }

    tls_sha256_init(&s->tr);
    tls_sha256_update(&s->tr, ch, ch_len);

    /* Build ServerHello */
    unsigned char sh[128];
    int n = 0;
    sh[n++] = 2; sh[n++] = 0; sh[n++] = 0; sh[n++] = 0;
    sh[n++] = 0x03; sh[n++] = 0x03;
    for (int i = 0; i < 32; i++) sh[n++] = (unsigned char)(0xA0 + i);
    sh[n++] = 0; /* sid len */
    sh[n++] = 0x13; sh[n++] = 0x03; /* TLS_CHACHA20_POLY1305_SHA256 */
    sh[n++] = 0; /* comp */
    int es = n; n += 2;
    /* supported_versions */
    put_be16(sh + n, 0x002b); n += 2; put_be16(sh + n, 2); n += 2;
    sh[n++] = 0x03; sh[n++] = 0x04;
    /* key_share */
    put_be16(sh + n, 0x0033); n += 2; put_be16(sh + n, 36); n += 2;
    put_be16(sh + n, 0x001d); n += 2; put_be16(sh + n, 32); n += 2;
    memcpy(sh + n, s->s_pub, 32); n += 32;
    put_be16(sh + es, (unsigned int)(n - es - 2));
    sh[3] = (unsigned char)(n - 4);

    /* Write plain ServerHello record */
    unsigned char rhdr[5] = {22, 0x03, 0x03, 0, (unsigned char)n};
    memcpy(s->s2c.buf + s->s2c.tail, rhdr, 5); s->s2c.tail += 5;
    memcpy(s->s2c.buf + s->s2c.tail, sh, (size_t)n); s->s2c.tail += n;
    tls_sha256_update(&s->tr, sh, n);

    /* Derive handshake keys */
    unsigned char zeros[32], early[32], derived[32], shared[32], hs[32], master[32];
    memset(zeros, 0, 32);
    tls_x25519(shared, s->s_priv, c_pub);
    tls_hkdf_extract(zeros, 32, zeros, 32, early);
    tls_derive_secret(early, "derived", 0, derived);
    tls_hkdf_extract(derived, 32, shared, 32, hs);
    tls_derive_secret(hs, "c hs traffic", &s->tr, s->c_hs_secret);
    tls_derive_secret(hs, "s hs traffic", &s->tr, s->s_hs_secret);
    tls_hkdf_expand_label(s->c_hs_secret, "key", 0, 0, s->c_hs_key, 32);
    tls_hkdf_expand_label(s->c_hs_secret, "iv", 0, 0, s->c_hs_iv, 12);
    tls_hkdf_expand_label(s->s_hs_secret, "key", 0, 0, s->s_hs_key, 32);
    tls_hkdf_expand_label(s->s_hs_secret, "iv", 0, 0, s->s_hs_iv, 12);

    /* EncryptedExtensions (empty) */
    unsigned char ee[6] = {8, 0, 0, 2, 0, 0};
    tls_sha256_update(&s->tr, ee, 6);
    mock_srv_send_enc(s, s->s_hs_key, s->s_hs_iv, &s->s_hs_seq, 22, ee, 6);

    if (s->request_cert) {
        unsigned char cr[15] = {13, 0, 0, 11, 0, 0, 8, 0, 13, 0, 4, 0, 2, 8, 7};
        tls_sha256_update(&s->tr, cr, sizeof(cr));
        mock_srv_send_enc(s, s->s_hs_key, s->s_hs_iv, &s->s_hs_seq, 22, cr, sizeof(cr));
    }

    /* Server Finished */
    unsigned char tr_hash[32], fin_key[32], fin_msg[36];
    tls_sha256_ctx_t tcopy = s->tr;
    tls_sha256_final(&tcopy, tr_hash);
    tls_hkdf_expand_label(s->s_hs_secret, "finished", 0, 0, fin_key, 32);
    fin_msg[0] = 20; fin_msg[1] = 0; fin_msg[2] = 0; fin_msg[3] = 32;
    tls_hmac_sha256(fin_key, 32, tr_hash, 32, fin_msg + 4);
    tls_sha256_update(&s->tr, fin_msg, 36);
    mock_srv_send_enc(s, s->s_hs_key, s->s_hs_iv, &s->s_hs_seq, 22, fin_msg, 36);

    /* Application keys */
    unsigned char c_ap_sec[32], s_ap_sec[32];
    tls_derive_secret(hs, "derived", 0, derived);
    tls_hkdf_extract(derived, 32, zeros, 32, master);
    tls_derive_secret(master, "c ap traffic", &s->tr, c_ap_sec);
    tls_derive_secret(master, "s ap traffic", &s->tr, s_ap_sec);
    tls_hkdf_expand_label(c_ap_sec, "key", 0, 0, s->c_ap_key, 32);
    tls_hkdf_expand_label(c_ap_sec, "iv", 0, 0, s->c_ap_iv, 12);
    tls_hkdf_expand_label(s_ap_sec, "key", 0, 0, s->s_ap_key, 32);
    tls_hkdf_expand_label(s_ap_sec, "iv", 0, 0, s->s_ap_iv, 12);
}

static int mock_send(void *ctx, unsigned char *data, int len) {
    mock_srv_t *s = (mock_srv_t *)ctx;
    memcpy(s->c2s.buf + s->c2s.tail, data, (size_t)len);
    s->c2s.tail += len;
    return len;
}

static int mock_recv(void *ctx, unsigned char *data, int len) {
    mock_srv_t *s = (mock_srv_t *)ctx;
    if (s->step == 0 && s->c2s.tail > 0) {
        s->step = 1;
        mock_srv_respond_hello(s);
    }
    int avail = s->s2c.tail - s->s2c.head;
    if (avail <= 0) return 0;
    if (len > avail) len = avail;
    memcpy(data, s->s2c.buf + s->s2c.head, (size_t)len);
    s->s2c.head += len;
    return len;
}

/* Compare streaming boundaries and exercise the SHA-256 bit-count carry. */
static void test_crypto_streaming(void) {
    unsigned char data[257], expected[32], got[32];
    unsigned char key[32] = {0}, nonce[12] = {0}, stream[257], block[64];
    crypto_sha256_ctx_t ctx;
    int n, split, i;
    for (i = 0; i < 257; i++) data[i] = (unsigned char)i;
    for (n = 0; n <= 257; n++) {
        crypto_sha256(data, n, expected);
        for (split = 0; split <= n; split++) {
            crypto_sha256_init(&ctx);
            crypto_sha256_update(&ctx, data, split);
            crypto_sha256_update(&ctx, data + split, n - split);
            crypto_sha256_final(&ctx, got);
            assert(memcmp(got, expected, 32) == 0);
        }
    }
    crypto_sha256_init(&ctx);
    ctx.count_lo = 0xfffffff8u;
    ctx.count_hi = 7;
    crypto_sha256_update(&ctx, data, 2);
    assert(ctx.count_lo == 8 && ctx.count_hi == 8);
    crypto_chacha20_xor(key, 0xfffffffeu, nonce, data, stream, 257);
    for (i = 0; i < 257; i++) {
        if ((i & 63) == 0)
            crypto_chacha20_block(key, (0xfffffffeu + (unsigned int)(i / 64)), nonce, block);
        assert(stream[i] == (unsigned char)(data[i] ^ block[i & 63]));
    }
    crypto_chacha20_xor(key, 0xfffffffeu, nonce, stream, stream, 257);
    assert(memcmp(stream, data, 257) == 0);
    printf("PASS SHA256 streaming/carry and ChaCha20 counter wrap/in-place\n");
}

/* Compare streamed AEAD authentication with the RFC padded message layout. */
static void test_aead_padding(void) {
    static unsigned char msg[4097], ct[4097], rt[4097], mac[4176];
    unsigned char key[32], nonce[12] = {0}, aad[33], otk[64], tag[16], expected[16];
    int lengths[10] = {0, 1, 15, 16, 17, 63, 64, 65, 4096, 4097};
    int i, j, a, k, n, len;
    for (i = 0; i < 32; i++) key[i] = (unsigned char)(i * 7 + 1);
    for (i = 0; i < 33; i++) aad[i] = (unsigned char)i;
    for (i = 0; i < 4097; i++) msg[i] = (unsigned char)(i * 13);
    crypto_chacha20_block(key, 0, nonce, otk);
    for (a = 0; a <= 33; a++) for (k = 0; k < 10; k++) {
        len = lengths[k];
        crypto_aead_encrypt(key, nonce, aad, a, msg, len, ct, tag);
        n = 0;
        for (i = 0; i < a; i++) mac[n++] = aad[i];
        while (n & 15) mac[n++] = 0;
        for (i = 0; i < len; i++) mac[n++] = ct[i];
        while (n & 15) mac[n++] = 0;
        for (j = 0; j < 16; j++) mac[n + j] = 0;
        for (j = 0; j < 4; j++) {
            mac[n + j] = (unsigned char)((unsigned int)a >> (8 * j));
            mac[n + 8 + j] = (unsigned char)((unsigned int)len >> (8 * j));
        }
        crypto_poly1305_mac(otk, mac, n + 16, expected);
        assert(memcmp(tag, expected, 16) == 0);
        assert(crypto_aead_decrypt(key, nonce, aad, a, ct, len, tag, rt) == CRYPTO_OK);
        assert(memcmp(msg, rt, (size_t)len) == 0);
        tag[15] ^= 1;
        memset(rt, 0xa5, sizeof(rt));
        assert(crypto_aead_decrypt(key, nonce, aad, a, ct, len, tag, rt) == CRYPTO_ERR_BAD_MAC);
        for (i = 0; i < 4097; i++) assert(rt[i] == 0xa5);
    }
    puts("PASS streamed AEAD padding boundaries and reject-before-decrypt");
}

int main(void) {
    test_aead_padding();
    test_crypto_streaming();
    /* 1. SHA-256 ("abc") */
    unsigned char out32[32];
    tls_sha256((const unsigned char *)"abc", 3, out32);
    check_hex("SHA-256 abc", out32,
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32);

    /* 2. HMAC-SHA256 (RFC 4231 Test Case 2) */
    tls_hmac_sha256((const unsigned char *)"Jefe", 4,
                    (const unsigned char *)"what do ya want for nothing?", 28, out32);
    check_hex("HMAC-SHA256 RFC4231-TC2", out32,
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", 32);

    /* 3. ChaCha20 block (RFC 8439 Section 2.3.2) */
    unsigned char cc_key[32], cc_nonce[12], cc_block[64];
    for (int i = 0; i < 32; i++) cc_key[i] = (unsigned char)i;
    from_hex("000000090000004a00000000", cc_nonce, 12);
    tls_chacha20_block(cc_key, 1, cc_nonce, cc_block);
    check_hex("ChaCha20 RFC8439 block[0..15]", cc_block,
              "10f1e7e4d13b5915500fdd1fa32071c4", 16);

    /* 4. Poly1305 (RFC 8439 Section 2.5.2) */
    unsigned char p_key[32], p_tag[16];
    const char *p_msg = "Cryptographic Forum Research Group";
    from_hex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", p_key, 32);
    tls_poly1305_mac(p_key, (const unsigned char *)p_msg, (int)strlen(p_msg), p_tag);
    check_hex("Poly1305 RFC8439", p_tag, "a8061dc1305136c6c22b8baf0c0127a9", 16);

    /* 5. AEAD_CHACHA20_POLY1305 roundtrip */
    unsigned char aad[5] = {23, 3, 3, 0, 29};
    unsigned char pt[13] = "hello maynix";
    unsigned char ct[12], rt[12], tag[16];
    tls_aead_encrypt(cc_key, cc_nonce, aad, 5, pt, 12, ct, tag);
    assert(tls_aead_decrypt(cc_key, cc_nonce, aad, 5, ct, 12, tag, rt) == TLS_OK);
    assert(memcmp(pt, rt, 12) == 0);
    tag[0] ^= 1;
    assert(tls_aead_decrypt(cc_key, cc_nonce, aad, 5, ct, 12, tag, rt) == TLS_ERR_BAD_MAC);
    printf("PASS AEAD_CHACHA20_POLY1305 roundtrip + tamper reject\n");

    /* 6. X25519 (RFC 7748 Section 6.1) */
    unsigned char alice_sk[32], alice_pk[32], bob_sk[32], bob_pk[32], s1[32], s2[32];
    from_hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", alice_sk, 32);
    from_hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bob_sk, 32);
    tls_x25519_base(alice_pk, alice_sk);
    tls_x25519_base(bob_pk, bob_sk);
    check_hex("X25519 Alice pubkey", alice_pk,
              "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", 32);
    tls_x25519(s1, alice_sk, bob_pk);
    tls_x25519(s2, bob_sk, alice_pk);
    check_hex("X25519 shared secret", s1,
              "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", 32);
    assert(memcmp(s1, s2, 32) == 0);

    /* Exercise every byte position in both word-size multiplication paths. */
    tls_x25519_base(out32, cc_key);
    check_hex("X25519 sequential scalar", out32,
              "8f40c5adb68f25624ae5b214ea767a6ec94d829d3d7b5e1ad1ba6f3e2138285f", 32);

    /* 7. AES-128 (FIPS 197 Appendix B) & CLMUL */
    unsigned char aes_k[16], aes_pt[16], aes_ct[16];
    from_hex("2b7e151628aed2a6abf7158809cf4f3c", aes_k, 16);
    from_hex("3243f6a8885a308d313198a2e0370734", aes_pt, 16);
    crypto_aes128_encrypt(aes_k, aes_pt, aes_ct);
    check_hex("AES-128 FIPS-197", aes_ct, "3925841d02dc09fbdc118597196a0b32", 16);
    assert(crypto_clmul32(0x05u, 0x03u) == 0x0Fu);
    assert(crypto_clmul32(0x13u, 0x11u) == 0x123u);
    printf("PASS CLMUL32\n");

    /* 8. Full TLS 1.3 Client Handshake + Encrypted Record Exchange */
    mock_srv_t srv;
    memset(&srv, 0, sizeof(srv));
    memcpy(srv.s_priv, bob_sk, 32);
    tls_x25519_base(srv.s_pub, srv.s_priv);

    tls_conn_t cli;
    tls_init_callbacks(&cli, &srv, mock_send, mock_recv);
    unsigned char crnd[32];
    for (int i = 0; i < 32; i++) crnd[i] = (unsigned char)i;
    assert(tls_connect_with_random(&cli, "example.mayn", crnd, alice_sk) == TLS_OK);
    printf("PASS TLS 1.3 handshake\n");

    const char *http_resp = "HTTP/1.0 200 OK\r\n\r\n<h1>TLS 1.3 Works!</h1>";
    mock_srv_send_enc(&srv, srv.s_ap_key, srv.s_ap_iv, &srv.s_ap_seq, 23,
                      (const unsigned char *)"", 0);
    mock_srv_send_enc(&srv, srv.s_ap_key, srv.s_ap_iv, &srv.s_ap_seq, 23,
                      (const unsigned char *)http_resp, (int)strlen(http_resp));
    unsigned char rbuf[128];
    int rn = tls_read(&cli, rbuf, sizeof(rbuf) - 1);
    assert(rn == (int)strlen(http_resp));
    rbuf[rn] = 0;
    assert(strcmp((char *)rbuf, http_resp) == 0);
    printf("PASS TLS 1.3 encrypted application read\n");

    const char *http_req = "GET / HTTP/1.0\r\n\r\n";
    assert(tls_write(&cli, (const unsigned char *)http_req, (int)strlen(http_req)) == (int)strlen(http_req));

    /* Sending through shared record scratch must preserve a partially read
     * response, including when the outgoing record is the maximum size. */
    unsigned char payload[TLS_MAX_RECORD], decoded[TLS_MAX_RECORD + 1], nonce[12];
    for (int i = 0; i < TLS_MAX_RECORD; i++) payload[i] = (unsigned char)i;
    mock_srv_send_enc(&srv, srv.s_ap_key, srv.s_ap_iv, &srv.s_ap_seq, 23,
                      payload, sizeof(payload));
    assert(tls_read(&cli, rbuf, 7) == 7);
    assert(memcmp(rbuf, payload, 7) == 0);
    int tx_start = srv.c2s.tail;
    assert(tls_write(&cli, payload, sizeof(payload)) == sizeof(payload));
    unsigned char *record = srv.c2s.buf + tx_start;
    assert(srv.c2s.tail - tx_start == TLS_HEADER_LEN + TLS_MAX_RECORD + 1 + TLS_TAG_LEN);
    make_srv_nonce(srv.c_ap_iv, 1, nonce); /* second application write */
    assert(tls_aead_decrypt(srv.c_ap_key, nonce, record, TLS_HEADER_LEN,
                           record + TLS_HEADER_LEN, TLS_MAX_RECORD + 1,
                           record + TLS_HEADER_LEN + TLS_MAX_RECORD + 1, decoded) == CRYPTO_OK);
    assert(memcmp(decoded, payload, sizeof(payload)) == 0);
    assert(decoded[TLS_MAX_RECORD] == 23);
    assert(tls_read(&cli, decoded, sizeof(decoded)) == TLS_MAX_RECORD - 7);
    assert(memcmp(decoded, payload + 7, TLS_MAX_RECORD - 7) == 0);
    printf("PASS TLS maximum record write preserves buffered read\n");

    assert(tls_close(&cli) == TLS_OK);
    printf("PASS TLS 1.3 encrypted application write + close_notify\n");

    /* An anonymous client must answer CertificateRequest, and its Finished
     * transcript includes the empty Certificate message. */
    memset(&srv, 0, sizeof(srv)); srv.request_cert = 1;
    memcpy(srv.s_priv, bob_sk, 32); tls_x25519_base(srv.s_pub, srv.s_priv);
    tls_init_callbacks(&cli, &srv, mock_send, mock_recv);
    assert(tls_connect_with_random(&cli, "gemini.test", crnd, alice_sk) == TLS_OK);
    int off = 5 + ((srv.c2s.buf[3] << 8) | srv.c2s.buf[4]);
    unsigned char expected_cert[9] = {11, 0, 0, 4, 0, 0, 0, 0, 22};
    int clen = (srv.c2s.buf[off + 3] << 8) | srv.c2s.buf[off + 4];
    make_srv_nonce(srv.c_hs_iv, 0, nonce);
    assert(tls_aead_decrypt(srv.c_hs_key, nonce, srv.c2s.buf + off, 5,
                           srv.c2s.buf + off + 5, clen - 16,
                           srv.c2s.buf + off + 5 + clen - 16, decoded) == TLS_OK);
    assert(clen == 25 && !memcmp(decoded, expected_cert, 9));
    tls_sha256_update(&srv.tr, expected_cert, 8);
    off += 5 + clen;
    clen = (srv.c2s.buf[off + 3] << 8) | srv.c2s.buf[off + 4];
    make_srv_nonce(srv.c_hs_iv, 1, nonce);
    assert(tls_aead_decrypt(srv.c_hs_key, nonce, srv.c2s.buf + off, 5,
                           srv.c2s.buf + off + 5, clen - 16,
                           srv.c2s.buf + off + 5 + clen - 16, decoded) == TLS_OK);
    unsigned char digest[32], finished_key[32], expected_finished[32];
    tls_sha256_final(&srv.tr, digest);
    tls_hkdf_expand_label(srv.c_hs_secret, "finished", 0, 0, finished_key, 32);
    tls_hmac_sha256(finished_key, 32, digest, 32, expected_finished);
    assert(clen == 53 && decoded[0] == 20 && decoded[36] == 22);
    assert(!memcmp(decoded + 4, expected_finished, 32));
    unsigned char alert[2] = {2, 10};
    mock_srv_send_enc(&srv, srv.s_ap_key, srv.s_ap_iv, &srv.s_ap_seq, 21, alert, 2);
    assert(tls_read(&cli, rbuf, sizeof(rbuf)) == TLS_ERR_ALERT);
    assert(tls_close(&cli) == TLS_OK);
    printf("PASS TLS optional client CertificateRequest and fatal alert reporting\n");

    (void)pipe_send; (void)pipe_recv; (void)test_tls13_loopback;
    return 0;
}
