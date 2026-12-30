/* RFC 854/855 streaming Telnet codec. No packet-boundary assumptions. */
#ifndef MAYNIX_TELNET_PROTO_H
#define MAYNIX_TELNET_PROTO_H
#define TN_IAC 255
#define TN_WILL 251
#define TN_WONT 252
#define TN_DO 253
#define TN_DONT 254
#define TN_BINARY 0
#define TN_ECHO 1
#define TN_SGA 3
#define TN_NAWS 31

typedef struct {
    int server, state, verb, opt, subn, cr;
    int local[256], remote[256];
    int sub[4], cols, rows, resized;
    char reply[16];
    int nr;
} telnet_t;

static void tn_reply(telnet_t *t, int verb, int opt) {
    if (t->nr + 3 > 16) return;
    t->reply[t->nr++] = (char)TN_IAC;
    t->reply[t->nr++] = verb;
    t->reply[t->nr++] = opt;
}
static void tn_init(telnet_t *t, int server) {
    int i;
    t->server = server; t->state = 0; t->cr = 0; t->nr = 0;
    t->verb = 0; t->opt = 0; t->subn = 0;
    t->cols = 80; t->rows = 24; t->resized = 0;
    for (i = 0; i < 256; i++) { t->local[i] = 0; t->remote[i] = 0; }
}
/* Returns a decoded byte, or -1 for protocol traffic. Drain reply after
 * every call. States survive arbitrary TCP fragmentation, including SB. */
static int tn_feed(telnet_t *t, int c) {
    c &= 255;
    if (t->state == 1) {
        t->state = 0;
        if (c == TN_IAC) return c;
        if (c >= TN_WILL && c <= TN_DONT) { t->verb = c; t->state = 2; }
        else if (c == 250) { t->state = 3; t->subn = 0; }
        else if (t->server && c == 244) return 3; /* Interrupt Process */
        return -1;
    }
    if (t->state == 2) {
        int yes;
        t->state = 0;
        if (t->verb == TN_DO || t->verb == TN_DONT) {
            yes = t->verb == TN_DO && (c == TN_BINARY || c == TN_SGA ||
                  (t->server && c == TN_ECHO) || (!t->server && c == TN_NAWS));
            if (t->local[c] != (yes ? 1 : -1)) {
                if (t->verb == TN_DO || t->local[c] == 1)
                    tn_reply(t, yes ? TN_WILL : TN_WONT, c);
                t->local[c] = yes ? 1 : -1;
                if (yes && c == TN_NAWS) t->resized = 1;
            }
        } else {
            yes = t->verb == TN_WILL && (c == TN_BINARY || c == TN_SGA ||
                  (!t->server && c == TN_ECHO) || (t->server && c == TN_NAWS));
            if (t->remote[c] != (yes ? 1 : -1)) {
                if (t->verb == TN_WILL || t->remote[c] == 1)
                    tn_reply(t, yes ? TN_DO : TN_DONT, c);
                t->remote[c] = yes ? 1 : -1;
            }
        }
        return -1;
    }
    if (t->state == 3) { t->opt = c; t->state = 4; return -1; }
    if (t->state == 4) {
        if (c == TN_IAC) t->state = 5;
        else { if (t->subn < 4) t->sub[t->subn] = c; if (t->subn < 5) t->subn++; }
        return -1;
    }
    if (t->state == 5) {
        t->state = 4;
        if (c == TN_IAC) { if (t->subn < 4) t->sub[t->subn] = c; if (t->subn < 5) t->subn++; }
        else if (c == 240) {
            if (t->server && t->opt == TN_NAWS && t->subn == 4 && t->remote[TN_NAWS] == 1) {
                int cols = t->sub[0] * 256 + t->sub[1];
                int rows = t->sub[2] * 256 + t->sub[3];
                if (cols > 0 && rows > 0) { t->cols = cols; t->rows = rows; t->resized = 1; }
            }
            t->state = 0;
        } else t->state = 0;
        return -1;
    }
    if (c == TN_IAC) { t->state = 1; return -1; }
    if (t->remote[TN_BINARY] != 1 && t->cr) {
        t->cr = 0;
        if (c == 0 || (c == 10 && t->server)) return -1;
    }
    if (t->remote[TN_BINARY] != 1 && c == 13) {
        t->cr = 1;
        return t->server ? 10 : 13;
    }
    return c;
}
static int tn_encode(telnet_t *t, int c, char *out) {
    int n = 0;
    c &= 255;
    if (t->local[TN_BINARY] != 1 && c == 10) out[n++] = 13;
    out[n++] = c;
    if (c == TN_IAC) out[n++] = (char)TN_IAC;
    else if (t->local[TN_BINARY] != 1 && c == 13) out[n++] = 0;
    return n;
}
#endif
