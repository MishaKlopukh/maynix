/* Host throughput benchmark: cc -O3 tests/bench_crypto.c libc/crypto.c -o /tmp/bench_crypto */
#include "../include/libc/crypto.h"
#include <stdio.h>
#include <time.h>

int main(void) {
    unsigned char key[32] = {0}, nonce[12] = {0}, aad[5] = {23, 3, 3, 0, 0};
    unsigned char data[4096] = {0}, out[4096], tag[32];
    const int iterations = 10000;
    int mode, i;
    for (i = 0; i < 32; i++) key[i] = (unsigned char)(i * 7 + 1);
    for (i = 0; i < 4096; i++) data[i] = (unsigned char)i;
    for (mode = 0; mode < 4; mode++) {
        clock_t start = clock();
        for (i = 0; i < iterations; i++) {
            if (mode == 0) crypto_sha256(data, sizeof(data), tag);
            if (mode == 1) crypto_chacha20_xor(key, 1, nonce, data, out, sizeof(data));
            if (mode == 2) crypto_poly1305_mac(key, data, sizeof(data), tag);
            if (mode == 3) crypto_aead_encrypt(key, nonce, aad, sizeof(aad), data, sizeof(data), out, tag);
        }
        printf("%s: %.2f MiB/s\n", mode == 0 ? "SHA256" : mode == 1 ? "ChaCha20" :
               mode == 2 ? "Poly1305" : "TLS AEAD",
               (double)iterations * sizeof(data) / (1024 * 1024) /
               ((double)(clock() - start) / CLOCKS_PER_SEC));
    }
    {
        clock_t start = clock();
        for (i = 0; i < 200; i++) crypto_x25519_base(tag, key);
        printf("X25519: %.3f ms/operation\n",
               (double)(clock() - start) * 1000 / CLOCKS_PER_SEC / 200);
    }
    return 0;
}
