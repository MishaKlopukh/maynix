/* Local protocol fixtures for tools/test_smallweb.sh (host only). */
#include <arpa/inet.h>
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <openssl/ssl.h>

static int listener(int *port) {
    struct sockaddr_in a;
    socklen_t len = sizeof(a);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    memset(&a, 0, sizeof(a)); a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(fd, (struct sockaddr *)&a, sizeof(a)) == 0);
    assert(listen(fd, 16) == 0);
    assert(getsockname(fd, (struct sockaddr *)&a, &len) == 0);
    *port = ntohs(a.sin_port); return fd;
}
static void request(int fd, SSL_CTX *ctx) {
    SSL *tls = NULL;
    char buf[2048];
    const char *reply;
    int n = 0, rc;
    alarm(30);
    if (ctx) {
        tls = SSL_new(ctx); assert(tls);
        SSL_set_fd(tls, fd); assert(SSL_accept(tls) == 1);
    }
    while (n < (int)sizeof(buf) - 1) {
        rc = tls ? SSL_read(tls, buf + n, 1) : (int)read(fd, buf + n, 1);
        assert(rc == 1); n++;
        if (n >= 2 && buf[n - 2] == '\r' && buf[n - 1] == '\n') break;
    }
    buf[n] = 0;
    if (!ctx) {
        if (!strcmp(buf, "\r\n")) reply = "iGopher fixture\tfake\t(NULL)\t0\r\n0Read me\ttext\t10.0.2.2\t70\r\n.\r\n";
        else if (!strcmp(buf, "text\r\n")) reply = "Gopher text fixture\r\n..dot\r\n.\r\n";
        else { assert(!strcmp(buf, "find\tmaynix\r\n")); reply = "iSearch fixture\tfake\t(NULL)\t0\r\n.\r\n"; }
    } else {
        assert(!strncmp(buf, "gemini://10.0.2.2:", 17));
        if (strstr(buf, "/redirect\r\n")) reply = "30 /next\r\n";
        else if (strstr(buf, "/input\r\n")) reply = "10 Search prompt\r\n";
        else if (strstr(buf, "/failure\r\n")) reply = "51 Not found fixture\r\n";
        else reply = "20 text/gemini\r\n# Gemini fixture\n=> /next Next capsule\n```\n=> literal\n```\n";
    }
    printf("request: %s", buf); fflush(stdout);
    if (tls) {
        assert(SSL_write(tls, reply, 1) == 1);
        assert(SSL_write(tls, reply + 1, (int)strlen(reply) - 1) == (int)strlen(reply) - 1);
        SSL_shutdown(tls); SSL_free(tls);
    } else {
        assert(write(fd, reply, 1) == 1);
        assert(write(fd, reply + 1, strlen(reply) - 1) == (int)strlen(reply) - 1);
    }
    close(fd);
}
int main(int argc, char **argv) {
    int gp, gm, a, b;
    FILE *ports;
    SSL_CTX *ctx;
    assert(argc == 4);
    signal(SIGPIPE, SIG_IGN); signal(SIGCHLD, SIG_IGN);
    ctx = SSL_CTX_new(TLS_server_method()); assert(ctx);
    assert(SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION));
    assert(SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION));
    assert(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    assert(SSL_CTX_set1_groups_list(ctx, "X25519"));
    /* Public Gemini servers commonly request, but do not require, a client identity. */
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    assert(SSL_CTX_use_certificate_file(ctx, argv[1], SSL_FILETYPE_PEM) == 1);
    assert(SSL_CTX_use_PrivateKey_file(ctx, argv[2], SSL_FILETYPE_PEM) == 1);
    a = listener(&gp); b = listener(&gm);
    ports = fopen(argv[3], "w"); assert(ports);
    fprintf(ports, "%d %d\n", gp, gm); fclose(ports);
    for (;;) {
        fd_set set;
        int source, fd;
        FD_ZERO(&set); FD_SET(a, &set); FD_SET(b, &set);
        if (select((a > b ? a : b) + 1, &set, NULL, NULL, NULL) < 0) continue;
        source = FD_ISSET(a, &set) ? a : b;
        fd = accept(source, NULL, NULL);
        assert(fd >= 0);
        if (fork() == 0) { close(a); close(b); request(fd, source == b ? ctx : NULL); _exit(0); }
        close(fd);
    }
}
