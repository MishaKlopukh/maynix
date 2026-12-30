#define SSH_HOST_TEST 1
#define main remote_main
#include "../user/ssh.c"
#undef main
#include <assert.h>
static void packet_case(int corrupt) {
    int pair[2], n, total = 0, result = 0;
    unsigned char packet[256];
    ssh_buf_t b;
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    memset(&ss, 0, sizeof(ss)); ss.fd = pair[0]; ss.txcrypt = 1;
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 94); sb_u32(&b, 0); sb_text(&b, "fragmented-data");
    assert(ssh_send(&b) == 0);
    n = (int)read(pair[1], packet, sizeof(packet)); assert(n > 32);
    if (corrupt) packet[n - 1] ^= 1;
    memset(&ss, 0, sizeof(ss)); ss.fd = pair[0]; ss.rxcrypt = 1;
    for (int i = 0; i < n; i++) {
        assert(write(pair[1], packet + i, 1) == 1);
        result = ssh_recv(&b);
        if (i < n - 1) assert(result == 0);
        if (result > 0) total++;
    }
    if (corrupt) assert(result == -1 && total == 0);
    else {
        assert(total == 1 && sg_byte(&b) == 94 && sg_u32(&b) == 0);
        assert(sg_text(&b, "fragmented-data") && !b.bad && b.at == b.n);
    }
    close(pair[0]); close(pair[1]);
}
int main(void) {
    packet_case(0); packet_case(1);
    /* Untrusted SSH string lengths are rejected without moving beyond input. */
    unsigned char bad[] = {255,255,255,255}; int n; ssh_buf_t b;
    sb_init(&b, bad, 4); b.n = 4; sg_string(&b, &n); assert(b.bad && !n);
    return 0;
}
