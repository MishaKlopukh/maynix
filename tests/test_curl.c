#include "../user/curl_http.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_url_parsing(void) {
    curl_url_t u;
    char fmt[512];

    assert(curl_parse_url("http://10.0.2.3/", &u) == 0);
    assert(u.scheme == CURL_SCHEME_HTTP);
    assert(strcmp(u.host, "10.0.2.3") == 0);
    assert(strcmp(u.host_hdr, "10.0.2.3") == 0);
    assert(u.port == 80);
    assert(strcmp(u.path, "/") == 0);

    assert(curl_parse_url("https://example.com:8443/a/../b/./c?x=1&y=2#frag", &u) == 0);
    assert(u.scheme == CURL_SCHEME_HTTPS);
    assert(strcmp(u.host, "example.com") == 0);
    assert(strcmp(u.host_hdr, "example.com:8443") == 0);
    assert(u.port == 8443);
    assert(strcmp(u.path, "/b/c?x=1&y=2") == 0);
    curl_format_url(&u, fmt, sizeof(fmt));
    assert(strcmp(fmt, "https://example.com:8443/b/c?x=1&y=2") == 0);

    /* Scheme-less URL defaults to HTTP */
    assert(curl_parse_url("10.0.2.3:8080/status", &u) == 0);
    assert(u.scheme == CURL_SCHEME_HTTP);
    assert(u.port == 8080);
    assert(strcmp(u.path, "/status") == 0);

    /* Query-only path after host */
    assert(curl_parse_url("http://example.com?foo=bar", &u) == 0);
    assert(strcmp(u.path, "/?foo=bar") == 0);

    /* Local file URL */
    assert(curl_parse_url("file:///etc/hostname#ignored", &u) == 0);
    assert(u.scheme == CURL_SCHEME_FILE);
    assert(strcmp(u.path, "/etc/hostname") == 0);

    /* Reject unsupported/malformed URLs */
    assert(curl_parse_url("ftp://example.com/file", &u) == -1);
    assert(curl_parse_url("http://", &u) == -1);
    assert(curl_parse_url("http://host:99999/", &u) == -1);
    assert(curl_parse_url("file://relative/path", &u) == -1);

    printf("PASS curl URL parsing\n");
}

static void test_redirects(void) {
    curl_url_t base, next;
    assert(curl_parse_url("https://example.com/dir/page.html?old=1", &base) == 0);

    /* Relative sibling */
    assert(curl_resolve_redirect(&base, "next.html", &next) == 0);
    assert(next.scheme == CURL_SCHEME_HTTPS);
    assert(strcmp(next.host, "example.com") == 0);
    assert(strcmp(next.path, "/dir/next.html") == 0);

    /* Relative parent */
    assert(curl_resolve_redirect(&base, "../other/x?a=2", &next) == 0);
    assert(strcmp(next.path, "/other/x?a=2") == 0);

    /* Origin-relative */
    assert(curl_resolve_redirect(&base, "/login", &next) == 0);
    assert(strcmp(next.path, "/login") == 0);

    /* Scheme-relative inherits scheme */
    assert(curl_resolve_redirect(&base, "//cdn.example.com/app.js", &next) == 0);
    assert(next.scheme == CURL_SCHEME_HTTPS);
    assert(strcmp(next.host, "cdn.example.com") == 0);
    assert(strcmp(next.path, "/app.js") == 0);

    /* Absolute URL */
    assert(curl_resolve_redirect(&base, "http://10.0.2.3:8080/final", &next) == 0);
    assert(next.scheme == CURL_SCHEME_HTTP);
    assert(strcmp(next.host, "10.0.2.3") == 0);
    assert(next.port == 8080);
    assert(strcmp(next.path, "/final") == 0);

    printf("PASS curl redirect resolution\n");
}

static void test_headers(void) {
    const char *raw =
        "HTTP/1.1 302 Found\r\n"
        "Location: /new/place\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Transfer-Encoding: gzip, Chunked\r\n"
        "Content-Length: 42\r\n"
        "\r\n"
        "body";
    int hend = curl_find_header_end(raw, (int)strlen(raw));
    assert(hend > 0);
    assert(strcmp(raw + hend, "body") == 0);

    curl_resp_hdr_t rh;
    assert(curl_parse_headers(raw, hend, &rh) == 0);
    assert(rh.status_code == 302);
    assert(strcmp(rh.location, "/new/place") == 0);
    assert(strcmp(rh.content_type, "text/html; charset=utf-8") == 0);
    assert(rh.chunked == 1);
    assert(rh.has_content_length == 1 && rh.content_length == 42);

    /* LF-only header separator */
    const char *lf = "HTTP/1.0 200 OK\nContent-Length: 5\n\nhello";
    hend = curl_find_header_end(lf, (int)strlen(lf));
    assert(hend > 0);
    assert(curl_parse_headers(lf, hend, &rh) == 0);
    assert(rh.status_code == 200);
    assert(rh.has_content_length == 1 && rh.content_length == 5);
    assert(strcmp(lf + hend, "hello") == 0);

    printf("PASS curl HTTP header parsing\n");
}

static void test_chunked_decoder(void) {
    const char *wire =
        "5\r\nHello\r\n"
        "7;ext=val\r\n, MAYN!\r\n"
        "0\r\n"
        "X-Trailer: done\r\n"
        "\r\n";
    int wlen = (int)strlen(wire);

    /* Feed all at once */
    curl_chunk_dec_t cd;
    curl_chunk_init(&cd);
    char out[128];
    int n = curl_chunk_decode(&cd, wire, wlen, out, sizeof(out));
    assert(n == 12);
    out[n] = 0;
    assert(strcmp(out, "Hello, MAYN!") == 0);
    assert(cd.state == CURL_CHK_DONE);

    /* Feed 1 byte at a time to stress split boundaries */
    curl_chunk_init(&cd);
    int total = 0;
    for (int i = 0; i < wlen; i++) {
        int got = curl_chunk_decode(&cd, wire + i, 1, out + total, (int)sizeof(out) - total);
        assert(got >= 0);
        total += got;
    }
    out[total] = 0;
    assert(total == 12 && strcmp(out, "Hello, MAYN!") == 0);
    assert(cd.state == CURL_CHK_DONE);

    /* Malformed chunk header */
    curl_chunk_init(&cd);
    assert(curl_chunk_decode(&cd, "Z\r\nbad\r\n", 8, out, sizeof(out)) == -1);

    printf("PASS curl chunked decoder\n");
}

static void test_remote_name(void) {
    char out[64];
    curl_remote_name("/", out, sizeof(out));
    assert(strcmp(out, "index.html") == 0);
    curl_remote_name("/a/b/file.txt?v=2", out, sizeof(out));
    assert(strcmp(out, "file.txt") == 0);
    curl_remote_name("/dir/", out, sizeof(out));
    assert(strcmp(out, "index.html") == 0);
    printf("PASS curl remote name\n");
}

int main(void) {
    test_url_parsing();
    test_redirects();
    test_headers();
    test_chunked_decoder();
    test_remote_name();
    printf("test_curl: ALL PASS\n");
    return 0;
}