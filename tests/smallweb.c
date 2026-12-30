#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../apps/smallweb_protocol.h"

static void url(const char *base, const char *ref, const char *expected) {
    char out[BR_URL];
    assert(br_url(base, ref, out) == 0);
    assert(strcmp(out, expected) == 0);
}
int main(void) {
    char out[BR_URL];
    int i;
    url("", "gemini://host", "gemini://host/");
    url("gemini://host/a/b", "../c", "gemini://host/c");
    url("gemini://host/a", "//elsewhere/b", "gemini://elsewhere/b");
    url("gemini://host/a", "?query", "gemini://host/a?query");
    url("", "gopher://host/1/a/../b//c%23d", "gopher://host/1/a/../b//c%23d");
    assert(br_url("", "gemini://", out) < 0);
    assert(br_url("", "gopher://", out) < 0);
    br_copy(br_source, "# Hello\r\n\n=> ../next Next page\n=>gopher://other/1\n```art\n=> no link\n  art\n```\nlast\033[2J\n", BR_DOC);
    sw_parse("gemini://host/a/b", 3);
    assert(br_nlinks == 2);
    assert(!strcmp(br_links, "gemini://host/next"));
    assert(!strcmp(br_links + BR_URL, "gopher://other/1"));
    assert(strstr(br_text, "# Hello\n\nNext page\n"));
    assert(strstr(br_text, "=> no link\n  art\n"));
    assert(strstr(br_text, "last?[2J"));
    assert(!strstr(br_text, "```"));
    br_copy(br_source,
        "iWelcome\tfake\t(NULL)\t0\r\n"
        "1Menu\t/a/../b//c?#%\thost\t7070\r\n"
        "0Text\treadme\thost\t70\r\n"
        "7Search\tfind\thost\t70\r\n"
        "hGemini\tURL:gemini://capsule/\thost\t70\r\n"
        "9Binary\tfile\thost\t70\r\n"
        "bad malformed\r\n.\r\nignored\r\n", BR_DOC);
    sw_parse("gopher://host/1", 1);
    assert(br_nlinks == 4);
    assert(!strcmp(br_links, "gopher://host:7070/1/a/../b//c%3F%23%25"));
    assert(!strcmp(br_links + BR_URL, "gopher://host:70/0readme"));
    assert(!strcmp(br_links + 2 * BR_URL, "gopher://host:70/7find"));
    assert(!strcmp(br_links + 3 * BR_URL, "gemini://capsule/"));
    assert(!strstr(br_text, "ignored"));
    br_copy(br_source, "First\r\n..dot\r\n.\r\nignored", BR_DOC);
    sw_parse("gopher://host/0text", 2);
    assert(!strcmp(br_text, "First\n.dot\n"));
    br_source[0] = 0;
    for (i = 0; i < 20; i++) strcat(br_source, "=> /next link\n");
    sw_parse("gemini://host/", 3);
    assert(br_nlinks == BR_LINKS);
    assert(sw_hex('F') == 15 && sw_hex('q') < 0);
    puts("smallweb: protocol parser tests PASS");
    return 0;
}
