/* Measure actual MAYN cycles, including the selected hardware crypto path. */
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../libc/tls.c"
#include "../tests/tls_bench_fixture.h"
#include "../tests/x25519_field_vectors.h"

static unsigned char data[4096], encrypted[4096];
static unsigned char key[32], pub[32], shared[32], digest[32], tag[16];
static unsigned char nonce[12], aad[5] = {23, 3, 3, 0, 0};

static const unsigned char expected_pub[32] = {7,163,124,188,20,32,147,200,183,85,220,27,16,232,108,180,38,55,74,209,106,168,83,237,11,223,192,178,184,109,28,124};
static const unsigned char expected_shared[32] = {225,218,13,66,189,237,49,73,225,227,14,111,42,218,20,107,223,218,237,195,134,73,191,70,196,49,213,13,5,168,146,66};

static void report(const char *label, int start) {
    int elapsed = u_ticks() - start;
    puts(label); u_putint(elapsed); puts(" cycles\n");
}

static tls_conn_t bench_tls;
static int bench_tx, bench_rx;
static int replay_send(void *ctx, unsigned char *buf, int len) {
    int i;
    if (len > (int)sizeof(tls_bench_client) - bench_tx) return -1;
    for (i = 0; i < len; i++) if (buf[i] != tls_bench_client[bench_tx + i]) return -1;
    bench_tx += len;
    return len;
}
static int replay_recv(void *ctx, unsigned char *buf, int len) {
    int i, remaining = sizeof(tls_bench_server) - bench_rx;
    if (len > remaining) len = remaining;
    for (i = 0; i < len; i++) buf[i] = tls_bench_server[bench_rx + i];
    bench_rx += len;
    return len;
}

static int check_fields(void) {
    cfe_t a, b, out;
    unsigned char encoded[32];
    int i, op;
    crypto_hw_acquire();
    puts("cryptobench: field tile="); u_putint(crypto_field_hw_active()); puts("\n");
    for (i = 0; i < 8; i++) {
        cfe_decode(a, cfe_vectors[i][0]); cfe_reduce(a);
        cfe_decode(b, cfe_vectors[i][1]); cfe_reduce(b);
        for (op = 0; op < 3; op++) {
            cfe_copy(out, a);
            if (op == 0) cfe_mul(out, out, b);
            if (op == 1) cfe_sq(out, out);
            if (op == 2) cfe_mul121666(out, out);
            cfe_freeze(out); cfe_encode(encoded, out);
            if (!crypto_ct_memeq(encoded, cfe_vectors[i][op + 2], 32)) {
                puts("cryptobench: field vector FAIL\n"); return 1;
            }
        }
    }
    crypto_hw_release();
    puts("cryptobench: field vectors PASS\n");
    return 0;
}

int main(void) {
    int i, start;
    if (u_argc() > 1 && strcmp((const char *)u_argv(1), "--fields") == 0) return check_fields();
    int handshake_only = u_argc() > 1 && strcmp((const char *)u_argv(1), "--handshake") == 0;
    for (i = 0; i < 32; i++) key[i] = i + 1;
    for (i = 0; i < 4096; i++) data[i] = i & 255;
    puts("cryptobench: bitop="); u_putint(crypto_hw_acquire());
    puts(" field="); u_putint(crypto_field_hw_active()); puts("\n");
    if (!handshake_only) {
        start = u_ticks();
        crypto_x25519_base(pub, key);
        report("X25519 public key: ", start);
        if (!crypto_ct_memeq(pub, expected_pub, 32)) { puts("FAIL X25519 public key\n"); return 1; }
        start = u_ticks();
        crypto_x25519(shared, key, pub);
        report("X25519 shared secret: ", start);
        if (!crypto_ct_memeq(shared, expected_shared, 32)) { puts("FAIL X25519 shared secret\n"); return 1; }
        start = u_ticks();
        crypto_sha256(data, 4096, digest);
        report("SHA256 4096 bytes: ", start);
        start = u_ticks();
        crypto_aead_encrypt(key, nonce, aad, 5, data, 4096, encrypted, tag);
        report("TLS AEAD 4096 bytes: ", start);
        if (crypto_aead_decrypt(key, nonce, aad, 5, encrypted, 4096, tag, encrypted) != CRYPTO_OK)
            return 1;
        for (i = 0; i < 4096; i++) if (encrypted[i] != data[i]) return 1;
    }
    {
        unsigned char rnd[32], reply[32];
        for (i = 0; i < 32; i++) rnd[i] = i;
        tls_init_callbacks(&bench_tls, 0, replay_send, replay_recv);
        start = u_ticks();
        if (tls_connect_with_random(&bench_tls, "example.mayn", rnd, key) != TLS_OK) {
            puts("FAIL TLS replay handshake\n"); return 1;
        }
        report("TLS 1.3 replay handshake (no network): ", start);
        if (bench_tx != (int)sizeof(tls_bench_client) || tls_read(&bench_tls, reply, 32) != 14 ||
            !crypto_ct_memeq(reply, (const unsigned char *)"cryptobench ok", 14)) return 1;
    }
    crypto_hw_release();
    puts("cryptobench: PASS\n");
    return 0;
}
