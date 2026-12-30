/* Host-only SSH credential provisioning. Uses the system OpenSSL executable
 * for RSA key generation; all packed credentials are unique per invocation. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../libc/crypto.c"

static void fail(const char *s) { perror(s); exit(1); }
static void path(char *out, size_t cap, const char *dir, const char *name) {
    if (snprintf(out, cap, "%s/%s", dir, name) >= (int)cap) { errno = ENAMETOOLONG; fail(dir); }
}
static void putfile(const char *name, const void *data, size_t n) {
    int fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) fail(name);
    const unsigned char *p = data;
    while (n) { ssize_t w = write(fd, p, n); if (w <= 0) fail(name); p += w; n -= (size_t)w; }
    if (close(fd)) fail(name);
}
static void hexfile(const char *name, const unsigned char *bytes, int n) {
    const char *hex = "0123456789abcdef"; char out[2306];
    if (n > 1152) exit(1);
    for (int i = 0; i < n; i++) { out[i * 2] = hex[bytes[i] >> 4]; out[i * 2 + 1] = hex[bytes[i] & 15]; }
    out[n * 2] = '\n'; putfile(name, out, (size_t)n * 2 + 1);
}
static void run(char **args) {
    pid_t pid = fork(); int status;
    if (pid < 0) fail("fork");
    if (!pid) { execvp(args[0], args); perror(args[0]); _exit(127); }
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) { fprintf(stderr, "OpenSSL command failed\n"); exit(1); }
}
static unsigned char *der(unsigned char **cursor, unsigned char *end, int tag, size_t *len) {
    unsigned char *p = *cursor;
    if (end - p < 2 || *p++ != tag) goto bad;
    *len = *p++;
    if (*len & 128) {
        size_t count = *len & 127; *len = 0;
        if (!count || count > 4 || (size_t)(end - p) < count) goto bad;
        while (count--) *len = (*len << 8) | *p++;
    }
    if (*len > (size_t)(end - p)) goto bad;
    *cursor = p + *len; return p;
bad:
    fprintf(stderr, "Invalid PKCS#1 RSA DER from OpenSSL\n"); exit(1);
}
static void public_blob(const unsigned char *n, unsigned char *blob) {
    static const unsigned char prefix[23] = {0,0,0,7,'s','s','h','-','r','s','a',0,0,0,3,1,0,1,0,0,1,1,0};
    memcpy(blob, prefix, 23); memcpy(blob + 23, n, 256);
}
static void pubfile(const char *name, const unsigned char *blob) {
    static const char *abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char out[400]; int at = 0;
    memcpy(out, "ssh-rsa ", 8); at = 8;
    for (int i = 0; i < 279; i += 3) {
        unsigned int v = ((unsigned int)blob[i] << 16) | ((unsigned int)blob[i + 1] << 8) | blob[i + 2];
        out[at++] = abc[(v >> 18) & 63]; out[at++] = abc[(v >> 12) & 63]; out[at++] = abc[(v >> 6) & 63]; out[at++] = abc[v & 63];
    }
    memcpy(out + at, " maynix\n", 8); at += 8; putfile(name, out, (size_t)at);
}
static void newkey(const char *dir, const char *name, unsigned char pin[32]) {
    char pem[4096], tmp[4096], dst[4096], base[64];
    unsigned char data[2048], key[1152] = {0}, blob[279], *p, *seq, *v, *end;
    size_t len, size; FILE *f;
    snprintf(base, sizeof(base), "%s.pem", name); path(pem, sizeof(pem), dir, base);
    path(tmp, sizeof(tmp), dir, ".private.der");
    char *gen[] = {"openssl", "genrsa", "-traditional", "-out", pem, "2048", NULL}; run(gen);
    char *conv[] = {"openssl", "rsa", "-in", pem, "-traditional", "-outform", "DER", "-out", tmp, NULL}; run(conv);
    f = fopen(tmp, "rb"); if (!f) fail(tmp);
    size = fread(data, 1, sizeof(data), f); fclose(f); unlink(tmp);
    p = data; seq = der(&p, data + size, 48, &len); end = seq + len; p = seq;
    der(&p, end, 2, &len); /* version */
    v = der(&p, end, 2, &len);
    if (len != 257 || v[0] || !(v[1] & 128)) { fprintf(stderr, "Expected RSA-2048 modulus\n"); exit(1); }
    memcpy(key, v + 1, 256);
    v = der(&p, end, 2, &len);
    if (len != 3 || v[0] != 1 || v[1] || v[2] != 1) exit(1);
    v = der(&p, end, 2, &len);
    if (len == 257 && v[0] == 0) { v++; len--; }
    if (len > 256) exit(1);
    memcpy(key + 512 - len, v, len);
    for (int i = 0; i < 5; i++) {
        v = der(&p, end, 2, &len);
        if (len == 129 && v[0] == 0) { v++; len--; }
        if (len > 128) exit(1);
        memcpy(key + 512 + (i + 1) * 128 - len, v, len);
    }
    snprintf(base, sizeof(base), "%s.key", name); path(dst, sizeof(dst), dir, base); hexfile(dst, key, 1152);
    public_blob(key, blob); crypto_sha256(blob, 279, pin);
    snprintf(base, sizeof(base), "%s.pub", name); path(dst, sizeof(dst), dir, base); pubfile(dst, blob);
    memset(key, 0, sizeof(key)); memset(data, 0, sizeof(data));
}
int main(int argc, char **argv) {
    unsigned char host[32], identity[32]; char dst[4096];
    if (argc != 2) { fprintf(stderr, "usage: ssh_provision NEW_DIRECTORY\n"); return 1; }
    umask(077);
    if (mkdir(argv[1], 0700)) fail(argv[1]);
    newkey(argv[1], "ssh", host); newkey(argv[1], "identity", identity);
    path(dst, sizeof(dst), argv[1], "ssh.pin"); hexfile(dst, host, 32);
    path(dst, sizeof(dst), argv[1], "ssh.auth"); hexfile(dst, identity, 32);
    printf("Host SHA256 hex pin: "); for (int i = 0; i < 32; i++) printf("%02x", host[i]);
    printf("\nNative keys and OpenSSH PEM identities created in %s\n", argv[1]);
    return 0;
}
