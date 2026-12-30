#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/ssh_crypto.h"
static int hex(int c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; }
int main(int argc, char **argv) {
    ssh_rsa_t k; unsigned char key[1152], em[256], out[256], check[256], e[3] = {1,0,1};
    char text[2306]; FILE *f; int i;
    if (argc != 2 || !(f = fopen(argv[1], "rb"))) return 1;
    if (fread(text, 1, 2304, f) != 2304) return 1;
    fclose(f);
    for (i = 0; i < 1152; i++) key[i] = hex(text[i * 2]) * 16 + hex(text[i * 2 + 1]);
    for (i = 0; i < 256; i++) em[i] = i & 255;
    if (ssh_rsa_init(&k, key) || ssh_rsa_pow(&k, em, key + 256, 256, out) || ssh_rsa_pow(&k, out, e, 3, check)) return 2;
    if (memcmp(em, check, 256)) return 3;
    if (ssh_rsa_crt(key + 512, em, check) || memcmp(out, check, 256)) return 4;
    for (i = 0; i < 256; i++) printf("%02x", out[i]);
    puts("");
    return 0;
}
