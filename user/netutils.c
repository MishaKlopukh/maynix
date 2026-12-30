/* ============================================================================
 * MAYNIX Standalone Userspace Networking Utilities (user/netutils.c)
 *   Compiled per-command via `-DCMD_<NAME>` into individual standalone
 *   `/bin/<name>` MEX2 executables: ifconfig, arp, ping, nc, httpget, nettest.
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/net.h"

static void put_hex2(int b) {
    static const char *hex = "0123456789abcdef";
    u_putc(hex[(b >> 4) & 0xF]);
    u_putc(hex[b & 0xF]);
}

static void put_mac(int hi, int lo) {
    put_hex2((hi >> 8) & 0xFF); u_putc(':');
    put_hex2(hi & 0xFF);        u_putc(':');
    put_hex2((lo >> 24) & 0xFF); u_putc(':');
    put_hex2((lo >> 16) & 0xFF); u_putc(':');
    put_hex2((lo >> 8) & 0xFF);  u_putc(':');
    put_hex2(lo & 0xFF);
}

static int parse_int_arg(const char *s) {
    int v = 0, i = 0;
    while (s && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        i++;
    }
    return v;
}

#ifdef CMD_IFCONFIG
int main(void) {
    int ac = u_argc();
    int i;
    int ip = 0, mask = 0, gw = 0, dns = 0, lb = -1;
    for (i = 1; i < ac; i++) {
        const char *a = u_argv(i);
        if (strcmp(a, "loopback") == 0 && i + 1 < ac) {
            const char *v = u_argv(++i);
            lb = (strcmp(v, "on") == 0 || strcmp(v, "1") == 0) ? 1 : 0;
        } else if (strcmp(a, "ip") == 0 && i + 1 < ac) {
            net_parse_ip(u_argv(++i), &ip);
        } else if (strcmp(a, "netmask") == 0 && i + 1 < ac) {
            net_parse_ip(u_argv(++i), &mask);
        } else if (strcmp(a, "gw") == 0 && i + 1 < ac) {
            net_parse_ip(u_argv(++i), &gw);
        } else if (strcmp(a, "dns") == 0 && i + 1 < ac) {
            net_parse_ip(u_argv(++i), &dns);
        }
    }
    if (ip || mask || gw || dns || lb >= 0) {
        net_set_cfg(ip, mask, gw, dns, lb);
    }

    net_info_t ni;
    if (net_info(&ni) < 0) {
        u_puts("ifconfig: SYS_NET failed\n");
        return 1;
    }
    if (!ni.present) {
        u_puts("eth0: not present\n");
        return 0;
    }
    char s_ip[20], s_mask[20], s_gw[20], s_dns[20];
    net_fmt_ip(ni.ip, s_ip);
    net_fmt_ip(ni.netmask, s_mask);
    net_fmt_ip(ni.gateway, s_gw);
    net_fmt_ip(ni.dns, s_dns);

    u_puts("eth0: flags=");
    u_puts(ni.link_up ? "<UP" : "<DOWN");
    if (ni.loopback) u_puts(",LOOPBACK");
    u_puts(">\n");
    u_puts("  ether "); put_mac(ni.mac_hi, ni.mac_lo); u_putc('\n');
    u_printf("  inet %s  netmask %s  gw %s  dns %s\n", s_ip, s_mask, s_gw, s_dns);
    u_printf("  TX packets %d  RX packets %d  dropped %d\n", ni.tx_cnt, ni.rx_cnt, ni.drop_cnt);
    return 0;
}
#endif

#ifdef CMD_ARP
int main(void) {
    net_arp_entry_t ent[8];
    int n = net_arp_list(ent, 8);
    if (n <= 0) {
        u_puts("arp: table empty\n");
        return 0;
    }
    u_puts("ADDRESS          HWADDRESS\n");
    int i;
    char s_ip[20];
    for (i = 0; i < n; i++) {
        net_fmt_ip(ent[i].ip, s_ip);
        u_puts(s_ip);
        int len = strlen(s_ip);
        while (len++ < 17) u_putc(' ');
        put_mac(ent[i].mac_hi, ent[i].mac_lo);
        u_putc('\n');
    }
    return 0;
}
#endif

#ifdef CMD_PING
int main(void) {
    int ac = u_argc();
    int count = 3;
    const char *host = (const char *)0;
    int i;
    for (i = 1; i < ac; i++) {
        const char *a = u_argv(i);
        if (strcmp(a, "-c") == 0 && i + 1 < ac) {
            count = parse_int_arg(u_argv(++i));
            if (count < 1) count = 1;
        } else {
            host = a;
        }
    }
    if (!host) {
        u_puts("usage: ping [-c N] <host>\n");
        return 1;
    }
    int ip = 0;
    if (net_resolve(host, &ip) < 0) {
        u_printf("ping: cannot resolve %s\n", host);
        return 1;
    }
    char s_ip[20];
    net_fmt_ip(ip, s_ip);
    u_printf("PING %s (%s):\n", host, s_ip);
    int ok = 0;
    for (i = 1; i <= count; i++) {
        int rtt = net_ping(ip, i, 200);
        if (rtt >= 0) {
            u_printf("reply from %s: icmp_seq=%d cycles=%d\n", s_ip, i, rtt);
            ok++;
        } else {
            u_printf("request timeout for icmp_seq=%d\n", i);
        }
    }
    u_printf("%d transmitted, %d received\n", count, ok);
    return ok > 0 ? 0 : 1;
}
#endif

#ifdef CMD_NC
int main(void) {
    int ac = u_argc();
    int is_udp = 0;
    const char *host = (const char *)0;
    int port = 0;
    int i;
    for (i = 1; i < ac; i++) {
        const char *a = u_argv(i);
        if (strcmp(a, "-u") == 0) is_udp = 1;
        else if (!host) host = a;
        else port = parse_int_arg(a);
    }
    if (!host || port <= 0) {
        u_puts("usage: nc [-u] <host> <port>\n");
        return 1;
    }
    int ip = 0;
    if (net_resolve(host, &ip) < 0) {
        u_printf("nc: cannot resolve %s\n", host);
        return 1;
    }
    int fd = m_socket(is_udp ? SOCK_DGRAM : SOCK_STREAM);
    if (fd < 0) {
        u_puts("nc: socket failed\n");
        return 1;
    }
    if (m_connect(fd, ip, port) < 0) {
        u_puts("nc: connect failed\n");
        close(fd);
        return 1;
    }
    char buf[256];
    int n = read(STDIN_FILENO, buf, 255);
    if (n > 0) {
        if (is_udp) m_sendto(fd, buf, n, ip, port);
        else write(fd, buf, n);
    }
    for (i = 0; i < 4; i++) {
        int r = read(fd, buf, 255);
        if (r <= 0) break;
        write(STDOUT_FILENO, buf, r);
        if (is_udp) break;
    }
    close(fd);
    return 0;
}
#endif

#ifdef CMD_HTTPGET
int main(void) {
    int ac = u_argc();
    if (ac < 2) {
        u_puts("usage: httpget <host|url> [port] [path]\n");
        return 1;
    }
    char host_buf[128];
    char path_buf[128];
    const char *raw = u_argv(1);
    if (strncmp(raw, "http://", 7) == 0) raw += 7;
    int hi = 0, pi = 0;
    while (raw[hi] && raw[hi] != ':' && raw[hi] != '/' && hi < 127) {
        host_buf[hi] = raw[hi];
        hi++;
    }
    host_buf[hi] = 0;
    int port = 80;
    int i = hi;
    if (raw[i] == ':') {
        i++;
        port = parse_int_arg(raw + i);
        while (raw[i] >= '0' && raw[i] <= '9') i++;
    }
    if (raw[i] == '/') {
        while (raw[i] && pi < 127) path_buf[pi++] = raw[i++];
        path_buf[pi] = 0;
    } else {
        path_buf[0] = '/';
        path_buf[1] = 0;
    }
    if (ac >= 3) port = parse_int_arg(u_argv(2));
    const char *host = host_buf;
    const char *path = (ac >= 4) ? u_argv(3) : path_buf;
    if (port <= 0) port = 80;

    int ip = 0;
    if (net_resolve(host, &ip) < 0) {
        u_printf("httpget: cannot resolve %s\n", host);
        return 1;
    }
    int fd = m_socket(SOCK_STREAM);
    if (fd < 0) {
        u_puts("httpget: socket failed\n");
        return 1;
    }
    if (m_connect(fd, ip, port) < 0) {
        u_printf("httpget: connect %s:%d failed\n", host, port);
        close(fd);
        return 1;
    }

    char req[256];
    int n = snprintf(req, 256,
                     "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                     path, host);
    write(fd, req, n);

    char buf[256];
    int total = 0;
    for (;;) {
        int r = read(fd, buf, 255);
        if (r <= 0) break;
        buf[r] = 0;
        u_puts(buf);
        total += r;
    }
    close(fd);
    return total > 0 ? 0 : 1;
}
#endif

#ifdef CMD_NETTEST
static int make_ip4(int a, int b, int c, int d) {
    return (((a & 0xFF) << 24) | ((b & 0xFF) << 16) |
            ((c & 0xFF) << 8) | (d & 0xFF)) & 0xFFFFFFFF;
}

int main(void) {
    int ac = u_argc();
    int lb_mode = 0;
    if (ac >= 2 && strcmp(u_argv(1), "--loopback") == 0) lb_mode = 1;

    net_info_t ni;
    if (net_info(&ni) < 0 || !ni.present) {
        u_puts("nettest: FAIL eth0 not present\n");
        return 1;
    }
    u_puts("nettest: eth0 present "); put_mac(ni.mac_hi, ni.mac_lo); u_putc('\n');

    if (lb_mode) {
        /* Hardware L2 loopback self-test (for Verilator RTL) */
        net_set_cfg(0, 0, 0, 0, 1);
        int before_tx = 0, before_rx = 0;
        net_info(&ni);
        before_tx = ni.tx_cnt;
        before_rx = ni.rx_cnt;
        /* Send an ARP broadcast frame by pinging 10.0.2.2; in loopback it returns to RX */
        (void)net_ping(make_ip4(10, 0, 2, 2), 1, 20);
        net_info(&ni);
        net_set_cfg(0, 0, 0, 0, 0);
        if (ni.tx_cnt > before_tx && ni.rx_cnt > before_rx) {
            u_printf("nettest: HW loopback tx=%d rx=%d OK\n",
                     ni.tx_cnt - before_tx, ni.rx_cnt - before_rx);
            u_puts("nettest: ALL PASS\n");
            return 0;
        }
        u_printf("nettest: FAIL loopback tx=%d rx=%d\n", ni.tx_cnt, ni.rx_cnt);
        return 1;
    }

    int fails = 0;
    /* 1. Local loopback ping */
    if (net_ping(make_ip4(127, 0, 0, 1), 1, 50) >= 0) {
        u_puts("nettest: [1] loopback ping 127.0.0.1 OK\n");
    } else {
        u_puts("nettest: [1] FAIL loopback ping\n");
        fails++;
    }

    /* 2. Gateway ARP + ICMP ping */
    int gw = make_ip4(10, 0, 2, 2);
    if (net_ping(gw, 2, 200) >= 0) {
        u_puts("nettest: [2] gateway ping 10.0.2.2 OK\n");
    } else {
        u_puts("nettest: [2] FAIL gateway ping\n");
        fails++;
    }

    /* 3. DNS resolution */
    int dns_ip = 0;
    if (net_resolve("gateway", &dns_ip) == 0 && ((dns_ip ^ gw) & 0xFFFFFFFF) == 0) {
        u_puts("nettest: [3] DNS gateway -> 10.0.2.2 OK\n");
    } else {
        u_puts("nettest: [3] FAIL DNS gateway\n");
        fails++;
    }

    /* 4. UDP echo on 10.0.2.3:7 */
    int echo_ip = make_ip4(10, 0, 2, 3);
    int ufd = m_socket(SOCK_DGRAM);
    if (ufd >= 0) {
        const char *msg = "MAYN-UDP";
        char rbuf[64];
        m_sendto(ufd, msg, 8, echo_ip, 7);
        int sip = 0, sport = 0;
        int rn = m_recvfrom(ufd, rbuf, 63, &sip, &sport, 0);
        rbuf[rn > 0 ? rn : 0] = 0;
        if (rn == 8 && strcmp(rbuf, msg) == 0) {
            u_puts("nettest: [4] UDP echo 10.0.2.3:7 OK\n");
        } else {
            u_printf("nettest: [4] FAIL UDP echo rn=%d\n", rn);
            fails++;
        }
        close(ufd);
    } else {
        u_puts("nettest: [4] FAIL UDP socket\n");
        fails++;
    }

    /* 5. TCP echo on 10.0.2.3:7 */
    int tfd = m_socket(SOCK_STREAM);
    if (tfd >= 0 && m_connect(tfd, echo_ip, 7) == 0) {
        const char *tmsg = "MAYN-TCP";
        char rbuf[64];
        write(tfd, tmsg, 8);
        int rn = read(tfd, rbuf, 63);
        rbuf[rn > 0 ? rn : 0] = 0;
        if (rn == 8 && strcmp(rbuf, tmsg) == 0) {
            u_puts("nettest: [5] TCP echo 10.0.2.3:7 OK\n");
        } else {
            u_printf("nettest: [5] FAIL TCP echo rn=%d\n", rn);
            fails++;
        }
        close(tfd);
    } else {
        u_puts("nettest: [5] FAIL TCP connect 10.0.2.3:7\n");
        if (tfd >= 0) close(tfd);
        fails++;
    }

    /* 6. HTTP GET on 10.0.2.3:80 */
    int hfd = m_socket(SOCK_STREAM);
    if (hfd >= 0 && m_connect(hfd, echo_ip, 80) == 0) {
        const char *hreq = "GET / HTTP/1.0\r\nHost: 10.0.2.3\r\n\r\n";
        char hbuf[256];
        write(hfd, hreq, strlen(hreq));
        int total = 0;
        int k;
        for (k = 0; k < 6; k++) {
            int r = read(hfd, hbuf + total, 255 - total);
            if (r <= 0) break;
            total += r;
            if (total >= 255) break;
        }
        hbuf[total] = 0;
        if (strstr(hbuf, "200 OK") && strstr(hbuf, "Hello from MAYN")) {
            u_puts("nettest: [6] HTTP GET 10.0.2.3:80 OK\n");
        } else {
            u_printf("nettest: [6] FAIL HTTP GET len=%d\n", total);
            fails++;
        }
        close(hfd);
    } else {
        u_puts("nettest: [6] FAIL HTTP connect 10.0.2.3:80\n");
        if (hfd >= 0) close(hfd);
        fails++;
    }

    if (fails == 0) {
        u_puts("nettest: ALL PASS\n");
        return 0;
    }
    u_printf("nettest: %d FAILED\n", fails);
    return 1;
}
#endif
