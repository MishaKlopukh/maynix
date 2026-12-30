#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../apps/browser_page.h"

static void url(const char *base, const char *ref, const char *expected) {
    char out[BR_URL];
    assert(br_url(base, ref, out) == 0);
    if (strcmp(out, expected)) fprintf(stderr, "%s + %s -> %s (expected %s)\n", base, ref, out, expected);
    assert(strcmp(out, expected) == 0);
}

int main(void) {
    char out[BR_URL], big[BR_URL + 1];
    int i;
    url("", "about:home", "about:home");
    url("", "example.test", "http://example.test/");
    url("", "http://example.test:8080/a", "http://example.test:8080/a");
    url("", "/etc/browser.html", "file:///etc/browser.html");
    url("http://host/a/b.html", "../c?q=1#here", "http://host/c?q=1");
    url("http://host/a/b.html", "./c", "http://host/a/c");
    url("http://host/a/b.html", "/x", "http://host/x");
    url("http://host", "x", "http://host/x");
    url("http://host/a?q=1", "?q=2", "http://host/a?q=2");
    url("http://host/a?q=1", "#part", "http://host/a?q=1");
    url("http://host/a", "//other/b", "http://other/b");
    url("file:///etc/browser.html", "../tmp/a.html", "file:///tmp/a.html");
    assert(br_url("", "https://host/", out) == 0 && strcmp(out, "https://host/") == 0);
    assert(br_url("https://host/a/b", "../c", out) == 0 && strcmp(out, "https://host/c") == 0);
    assert(br_url("", "https://", out) < 0);
    assert(!br_same("http://host/A", "http://host/a"));
    assert(br_url("http://host/", "javascript:alert(1)", out) < 0);
    memset(big, 'x', BR_URL); big[BR_URL] = 0;
    assert(br_url("", big, out) < 0);
    memcpy(big, "http://", 7); big[BR_URL - 1] = 0;
    assert(br_url("", big, out) < 0); /* no room for the default '/' */
    big[BR_URL - 2] = 0;
    assert(br_url("", big, out) == 0);
    br_copy(br_source, "<head><title>hidden</title></head><h1>Hello</h1><p>A &amp; B <a HREF='../next'>go</a> now</p><script>bad()</script><style>bad</style><!--bad--><pre>x\n y</pre>", BR_DOC);
    br_parse("http://host/a/b", 1);
    assert(strcmp(br_text, "Hello\nA & B go now\nx\n y\n") == 0);
    assert(br_nlinks == 1);
    assert(strcmp(br_links, "http://host/next") == 0);
    assert(br_marks[12] == 1 && br_marks[13] == 1 && br_marks[14] == 0);
    br_copy(br_source, "<p>&#65; &#x42; &lt; &gt; &quot; &apos;</p><a href='https://host'>secure</a>", BR_DOC);
    br_parse("http://host/", 1);
    assert(strcmp(br_text, "A B < > \" '\nsecure") == 0);
    assert(br_nlinks == 1);
    assert(strcmp(br_links, "https://host/") == 0);
    br_copy(br_source, "<b>literal</b>\r\ntext", BR_DOC);
    br_parse("http://host/", 0);
    assert(strcmp(br_text, "<b>literal</b>\ntext") == 0);
    /* Malformed/truncated tags and attributes must terminate within bounds. */
    br_copy(br_source, "visible<a href='unterminated", BR_DOC);
    br_parse("http://host/", 1);
    assert(strcmp(br_text, "visible") == 0);
    memset(br_source, 'x', BR_DOC - 1); br_source[BR_DOC - 1] = 0;
    br_parse("about:home", 1);
    assert(br_length == BR_DOC - 1 && br_text[BR_DOC - 1] == 0);
    br_length = 0; br_text[0] = 0; br_clipped = 0;
    for (i = 0; i < BR_DOC + 4; i++) br_emit('x', 0);
    assert(br_clipped && br_length == BR_DOC - 1);
    /* Exercise untrusted, malformed markup under ASan/UBSan as well. */
    {
        unsigned seed = 17;
        const char *alphabet = "abcXYZ<>/='\"&;#! \t\r\n0123456789";
        int run, j;
        for (run = 0; run < 2000; run++) {
            for (j = 0; j < 255; j++) {
                seed = seed * 1664525u + 1013904223u;
                br_source[j] = alphabet[(seed >> 16) % strlen(alphabet)];
            }
            br_source[255] = 0;
            br_parse("http://host/a/b", 1);
            assert(br_length < BR_DOC && br_nlinks <= BR_LINKS);
        }
    }
    puts("browser page tests: PASS");
    return 0;
}
