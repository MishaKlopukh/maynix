#include <assert.h>
#include <string.h>
#include "../user/telnet_proto.h"
int main(void) {
    telnet_t t;
    char b[4];
    tn_init(&t, 1);
    assert(tn_feed(&t, TN_IAC) == -1);
    assert(tn_feed(&t, TN_WILL) == -1);
    assert(tn_feed(&t, TN_NAWS) == -1);
    assert(t.nr == 3 && (t.reply[1] & 255) == TN_DO);
    t.nr = 0;
    assert(tn_feed(&t, TN_IAC) == -1);
    assert(tn_feed(&t, 250) == -1);
    assert(tn_feed(&t, TN_NAWS) == -1);
    assert(tn_feed(&t, 0) == -1);
    assert(tn_feed(&t, 120) == -1);
    assert(tn_feed(&t, 0) == -1);
    assert(tn_feed(&t, 40) == -1);
    assert(tn_feed(&t, TN_IAC) == -1);
    assert(tn_feed(&t, 240) == -1);
    assert(t.cols == 120 && t.rows == 40 && t.resized);
    assert(tn_feed(&t, 'a') == 'a');
    assert(tn_feed(&t, 13) == 10);
    assert(tn_feed(&t, 10) == -1);
    assert(tn_feed(&t, 13) == 10);
    assert(tn_feed(&t, 0) == -1);
    assert(tn_feed(&t, TN_IAC) == -1);
    assert(tn_feed(&t, TN_IAC) == TN_IAC);
    assert(tn_encode(&t, TN_IAC, b) == 2 && (b[1] & 255) == TN_IAC);
    assert(tn_encode(&t, 10, b) == 2 && b[0] == 13 && b[1] == 10);
    assert(tn_encode(&t, 13, b) == 2 && b[1] == 0);
    tn_feed(&t, TN_IAC); tn_feed(&t, TN_DO); tn_feed(&t, TN_ECHO);
    assert(t.local[TN_ECHO] == 1 && t.nr == 3);
    t.nr = 0;
    tn_feed(&t, TN_IAC); tn_feed(&t, TN_DO); tn_feed(&t, TN_ECHO);
    assert(t.nr == 0); /* no negotiation loop */
    tn_feed(&t, TN_IAC); tn_feed(&t, TN_WILL); tn_feed(&t, 99);
    assert(t.nr == 3 && (t.reply[1] & 255) == TN_DONT);
    tn_init(&t, 0);
    assert(tn_feed(&t, 13) == 13);
    assert(tn_feed(&t, 10) == 10);
    tn_feed(&t, TN_IAC); tn_feed(&t, TN_DO); tn_feed(&t, TN_NAWS);
    assert(t.local[TN_NAWS] == 1 && t.resized);
    return 0;
}
