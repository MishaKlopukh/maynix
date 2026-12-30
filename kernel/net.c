#include "net.h"
#include "../drivers/eth.h"
#include "../include/maynix/hw.h"
#include "../include/libc/string.h"

#define ETH_TYPE_IPV4 0x0800
#define ETH_TYPE_ARP  0x0806

#define IP_PROTO_ICMP 1
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

#define TCP_ST_CLOSED      0
#define TCP_ST_LISTEN      1
#define TCP_ST_SYN_SENT    2
#define TCP_ST_SYN_RCVD    3
#define TCP_ST_ESTABLISHED 4
#define TCP_ST_CLOSE_WAIT  5
#define TCP_ST_FIN_WAIT    6

#define NET_SOCK_RX_WORDS 256
#define NET_SOCK_RX_BYTES 1024

/* Network interface config */
static int g_net_mac_hi;
static int g_net_mac_lo;
static int g_net_ip;
static int g_net_mask;
static int g_net_gw;
static int g_net_dns;
static int g_net_ip_id;
static int g_net_ephem_port;

/* ARP cache */
static int g_arp_valid[NET_ARP_MAX];
static int g_arp_ip[NET_ARP_MAX];
static int g_arp_mac_hi[NET_ARP_MAX];
static int g_arp_mac_lo[NET_ARP_MAX];

/* Ping state */
static int g_ping_wait;
static int g_ping_id;
static int g_ping_seq;
static int g_ping_got;
static int g_ping_from;
static int g_ping_t0;
static int g_ping_rtt;

/* Frame staging buffers (4 bytes/word big-endian, matching Tile 0xC00) */
static int g_net_tx[ETH_BUF_WORDS];
static int g_net_rx[ETH_BUF_WORDS];
static int g_net_l4[380]; /* up to 1520 bytes */

/* Socket table */
static int g_sk_used[NET_MAX_SOCKS];
static int g_sk_type[NET_MAX_SOCKS];
static int g_sk_state[NET_MAX_SOCKS];
static int g_sk_lport[NET_MAX_SOCKS];
static int g_sk_rip[NET_MAX_SOCKS];
static int g_sk_rport[NET_MAX_SOCKS];
static int g_sk_seq[NET_MAX_SOCKS];
static int g_sk_ack[NET_MAX_SOCKS];
static int g_sk_eof[NET_MAX_SOCKS];
static int g_sk_parent[NET_MAX_SOCKS]; /* for accepted sockets */
static int g_sk_accepted[NET_MAX_SOCKS];

static int g_sk_rx_head[NET_MAX_SOCKS];
static int g_sk_rx_tail[NET_MAX_SOCKS];
static int g_sk_rx_cnt[NET_MAX_SOCKS];
static int g_sk_rx_buf[NET_MAX_SOCKS * NET_SOCK_RX_WORDS];

/* --------------------------------------------------------------------------
 * Packed big-endian byte/halfword/word helpers (32-bit & 64-bit safe)
 * -------------------------------------------------------------------------- */

static int u32_eq(int a, int b) {
    return (((a ^ b) & 0xFFFFFFFF) == 0);
}

static int rd_b(const int *buf, int off) {
    int sh = (3 - (off & 3)) << 3;
    return (buf[off >> 2] >> sh) & 0xFF;
}

static void wr_b(int *buf, int off, int val) {
    int idx = off >> 2;
    int sh = (3 - (off & 3)) << 3;
    int mask = (0xFF << sh) & 0xFFFFFFFF;
    buf[idx] = ((buf[idx] & ~mask) | ((val & 0xFF) << sh)) & 0xFFFFFFFF;
}

static int rd_16(const int *buf, int off) {
    return ((rd_b(buf, off) << 8) | rd_b(buf, off + 1)) & 0xFFFF;
}

static void wr_16(int *buf, int off, int val) {
    wr_b(buf, off, (val >> 8) & 0xFF);
    wr_b(buf, off + 1, val & 0xFF);
}

static int rd_32(const int *buf, int off) {
    int b0 = rd_b(buf, off) & 0xFF;
    int b1 = rd_b(buf, off + 1) & 0xFF;
    int b2 = rd_b(buf, off + 2) & 0xFF;
    int b3 = rd_b(buf, off + 3) & 0xFF;
    return ((b0 << 24) | (b1 << 16) | (b2 << 8) | b3) & 0xFFFFFFFF;
}

static void wr_32(int *buf, int off, int val) {
    wr_b(buf, off, (val >> 24) & 0xFF);
    wr_b(buf, off + 1, (val >> 16) & 0xFF);
    wr_b(buf, off + 2, (val >> 8) & 0xFF);
    wr_b(buf, off + 3, val & 0xFF);
}

static void wr_mac(int *buf, int off, int hi, int lo) {
    wr_16(buf, off, hi);
    wr_32(buf, off + 2, lo);
}

static int rd_mac_hi(const int *buf, int off) {
    return rd_16(buf, off);
}

static int rd_mac_lo(const int *buf, int off) {
    return rd_32(buf, off + 2);
}

static int make_ip(int a, int b, int c, int d) {
    return (((a & 0xFF) << 24) | ((b & 0xFF) << 16) |
            ((c & 0xFF) << 8) | (d & 0xFF)) & 0xFFFFFFFF;
}

static int is_loopback_ip(int ip) {
    return ((ip >> 24) & 0xFF) == 127 || u32_eq(ip, g_net_ip);
}

static int checksum_fold(int sum) {
    while ((sum >> 16) != 0) {
        sum = (sum & 0xFFFF) + ((sum >> 16) & 0xFFFF);
    }
    return (~sum) & 0xFFFF;
}

static int ip_csum(const int *buf, int off, int len) {
    int sum = 0;
    int i = 0;
    while (i + 1 < len) {
        sum += rd_16(buf, off + i);
        i += 2;
    }
    if (i < len) {
        sum += (rd_b(buf, off + i) << 8);
    }
    return checksum_fold(sum);
}

static int l4_csum(int src_ip, int dst_ip, int proto, const int *buf, int off, int len) {
    int sum = 0;
    sum += (src_ip >> 16) & 0xFFFF;
    sum += src_ip & 0xFFFF;
    sum += (dst_ip >> 16) & 0xFFFF;
    sum += dst_ip & 0xFFFF;
    sum += proto & 0xFF;
    sum += len & 0xFFFF;
    int i = 0;
    while (i + 1 < len) {
        sum += rd_16(buf, off + i);
        i += 2;
    }
    if (i < len) {
        sum += (rd_b(buf, off + i) << 8);
    }
    return checksum_fold(sum);
}

/* --------------------------------------------------------------------------
 * Socket RX byte ring helpers (packed 4 bytes/word)
 * -------------------------------------------------------------------------- */

static int sk_rx_avail(int sid) {
    return g_sk_rx_cnt[sid];
}

static int sk_rx_free(int sid) {
    return NET_SOCK_RX_BYTES - g_sk_rx_cnt[sid];
}

static void sk_rx_push_b(int sid, int b) {
    if (g_sk_rx_cnt[sid] >= NET_SOCK_RX_BYTES) return;
    int *ring = &g_sk_rx_buf[sid * NET_SOCK_RX_WORDS];
    int pos = g_sk_rx_head[sid];
    wr_b(ring, pos, b);
    g_sk_rx_head[sid] = (pos + 1) & (NET_SOCK_RX_BYTES - 1);
    g_sk_rx_cnt[sid]++;
}

static int sk_rx_pop_b(int sid) {
    if (g_sk_rx_cnt[sid] <= 0) return -1;
    int *ring = &g_sk_rx_buf[sid * NET_SOCK_RX_WORDS];
    int pos = g_sk_rx_tail[sid];
    int b = rd_b(ring, pos);
    g_sk_rx_tail[sid] = (pos + 1) & (NET_SOCK_RX_BYTES - 1);
    g_sk_rx_cnt[sid]--;
    return b;
}

static void sk_rx_clear(int sid) {
    g_sk_rx_head[sid] = 0;
    g_sk_rx_tail[sid] = 0;
    g_sk_rx_cnt[sid] = 0;
    g_sk_eof[sid] = 0;
}

static void sk_push_dgram(int sid, int src_ip, int src_port, const int *buf, int off, int len) {
    if (len < 0) return;
    if (len + 8 > sk_rx_free(sid)) return;
    sk_rx_push_b(sid, (len >> 8) & 0xFF);
    sk_rx_push_b(sid, len & 0xFF);
    sk_rx_push_b(sid, (src_ip >> 24) & 0xFF);
    sk_rx_push_b(sid, (src_ip >> 16) & 0xFF);
    sk_rx_push_b(sid, (src_ip >> 8) & 0xFF);
    sk_rx_push_b(sid, src_ip & 0xFF);
    sk_rx_push_b(sid, (src_port >> 8) & 0xFF);
    sk_rx_push_b(sid, src_port & 0xFF);
    int i;
    for (i = 0; i < len; i++) {
        sk_rx_push_b(sid, rd_b(buf, off + i));
    }
}

/* --------------------------------------------------------------------------
 * ARP cache & resolution
 * -------------------------------------------------------------------------- */

static void arp_update(int ip, int mac_hi, int mac_lo) {
    int i;
    for (i = 0; i < NET_ARP_MAX; i++) {
        if (g_arp_valid[i] && u32_eq(g_arp_ip[i], ip)) {
            g_arp_mac_hi[i] = mac_hi & 0xFFFF;
            g_arp_mac_lo[i] = mac_lo & 0xFFFFFFFF;
            return;
        }
    }
    for (i = 0; i < NET_ARP_MAX; i++) {
        if (!g_arp_valid[i]) {
            g_arp_valid[i] = 1;
            g_arp_ip[i] = ip & 0xFFFFFFFF;
            g_arp_mac_hi[i] = mac_hi & 0xFFFF;
            g_arp_mac_lo[i] = mac_lo & 0xFFFFFFFF;
            return;
        }
    }
    /* Evict slot 0 */
    g_arp_valid[0] = 1;
    g_arp_ip[0] = ip & 0xFFFFFFFF;
    g_arp_mac_hi[0] = mac_hi & 0xFFFF;
    g_arp_mac_lo[0] = mac_lo & 0xFFFFFFFF;
}

static int arp_lookup(int ip, int *out_hi, int *out_lo) {
    int i;
    for (i = 0; i < NET_ARP_MAX; i++) {
        if (g_arp_valid[i] && u32_eq(g_arp_ip[i], ip)) {
            if (out_hi) *out_hi = g_arp_mac_hi[i];
            if (out_lo) *out_lo = g_arp_mac_lo[i];
            return 1;
        }
    }
    return 0;
}

static int route_next_hop(int dst_ip) {
    if (((dst_ip ^ g_net_ip) & g_net_mask & 0xFFFFFFFF) == 0) {
        return dst_ip;
    }
    return g_net_gw;
}

static void send_eth_frame(int dst_hi, int dst_lo, int eth_type, int payload_len) {
    wr_mac(g_net_tx, 0, dst_hi, dst_lo);
    wr_mac(g_net_tx, 6, g_net_mac_hi, g_net_mac_lo);
    wr_16(g_net_tx, 12, eth_type);
    int flen = 14 + payload_len;
    if (flen < 60) {
        int i;
        for (i = flen; i < 60; i++) wr_b(g_net_tx, i, 0);
        flen = 60;
    }
    eth_send_words(g_net_tx, flen);
}

static void send_arp_packet(int oper, int dst_hi, int dst_lo, int tpa) {
    wr_16(g_net_tx, 14, 1);            /* HTYPE = Ethernet */
    wr_16(g_net_tx, 16, ETH_TYPE_IPV4);/* PTYPE = IPv4 */
    wr_b(g_net_tx, 18, 6);             /* HLEN */
    wr_b(g_net_tx, 19, 4);             /* PLEN */
    wr_16(g_net_tx, 20, oper);
    wr_mac(g_net_tx, 22, g_net_mac_hi, g_net_mac_lo);
    wr_32(g_net_tx, 28, g_net_ip);
    wr_mac(g_net_tx, 32, (oper == 1) ? 0 : dst_hi, (oper == 1) ? 0 : dst_lo);
    wr_32(g_net_tx, 38, tpa);
    send_eth_frame(dst_hi, dst_lo, ETH_TYPE_ARP, 28);
}

static int arp_resolve(int ip, int *out_hi, int *out_lo) {
    if (arp_lookup(ip, out_hi, out_lo)) return 1;
    if (!eth_present()) return 0;
    int tries;
    for (tries = 0; tries < 5; tries++) {
        send_arp_packet(1, 0xFFFF, 0xFFFFFFFF, ip);
        int p;
        for (p = 0; p < 80; p++) {
            net_poll();
            if (arp_lookup(ip, out_hi, out_lo)) return 1;
        }
    }
    return 0;
}

static int send_ipv4_l4(int dst_ip, int proto, int l4_len) {
    if (l4_len < 0 || 20 + l4_len > 1500) return -1;
    int nh = route_next_hop(dst_ip);
    int dhi = 0, dlo = 0;
    if (!arp_resolve(nh, &dhi, &dlo)) return -1;

    wr_b(g_net_tx, 14 + 0, 0x45);
    wr_b(g_net_tx, 14 + 1, 0x00);
    wr_16(g_net_tx, 14 + 2, 20 + l4_len);
    g_net_ip_id = (g_net_ip_id + 1) & 0xFFFF;
    wr_16(g_net_tx, 14 + 4, g_net_ip_id);
    wr_16(g_net_tx, 14 + 6, 0);
    wr_b(g_net_tx, 14 + 8, 64);
    wr_b(g_net_tx, 14 + 9, proto);
    wr_16(g_net_tx, 14 + 10, 0);
    wr_32(g_net_tx, 14 + 12, g_net_ip);
    wr_32(g_net_tx, 14 + 16, dst_ip);
    wr_16(g_net_tx, 14 + 10, ip_csum(g_net_tx, 14, 20));
    int i;
    for (i = 0; i < l4_len; i++) {
        wr_b(g_net_tx, 14 + 20 + i, rd_b(g_net_l4, i));
    }
    send_eth_frame(dhi, dlo, ETH_TYPE_IPV4, 20 + l4_len);
    return l4_len;
}

static int send_udp_seg(int dst_ip, int src_port, int dst_port, int payload_len) {
    int ulen = 8 + payload_len;
    wr_16(g_net_l4, 0, src_port);
    wr_16(g_net_l4, 2, dst_port);
    wr_16(g_net_l4, 4, ulen);
    wr_16(g_net_l4, 6, 0);
    int csum = l4_csum(g_net_ip, dst_ip, IP_PROTO_UDP, g_net_l4, 0, ulen);
    if (csum == 0) csum = 0xFFFF;
    wr_16(g_net_l4, 6, csum);
    return send_ipv4_l4(dst_ip, IP_PROTO_UDP, ulen);
}

static int send_tcp_seg_w(int dst_ip, int src_port, int dst_port,
                          int seq, int ack, int flags, int win, int payload_len) {
    int tlen = 20 + payload_len;
    wr_16(g_net_l4, 0, src_port);
    wr_16(g_net_l4, 2, dst_port);
    wr_32(g_net_l4, 4, seq);
    wr_32(g_net_l4, 8, ack);
    wr_b(g_net_l4, 12, 0x50); /* 20-byte header */
    wr_b(g_net_l4, 13, flags & 0xFF);
    wr_16(g_net_l4, 14, win & 0xFFFF);
    wr_16(g_net_l4, 16, 0);
    wr_16(g_net_l4, 18, 0);
    int csum = l4_csum(g_net_ip, dst_ip, IP_PROTO_TCP, g_net_l4, 0, tlen);
    wr_16(g_net_l4, 16, csum);
    return send_ipv4_l4(dst_ip, IP_PROTO_TCP, tlen);
}

static int send_tcp_seg(int dst_ip, int src_port, int dst_port,
                        int seq, int ack, int flags, int payload_len) {
    return send_tcp_seg_w(dst_ip, src_port, dst_port, seq, ack, flags,
                          NET_SOCK_RX_BYTES, payload_len);
}

/* --------------------------------------------------------------------------
 * Packet RX handlers
 * -------------------------------------------------------------------------- */

static void handle_arp(int off, int len) {
    if (len < 28) return;
    int oper = rd_16(g_net_rx, off + 6);
    int sha_hi = rd_mac_hi(g_net_rx, off + 8);
    int sha_lo = rd_mac_lo(g_net_rx, off + 8);
    int spa = rd_32(g_net_rx, off + 14);
    int tpa = rd_32(g_net_rx, off + 24);
    arp_update(spa, sha_hi, sha_lo);
    if (oper == 1 && u32_eq(tpa, g_net_ip)) {
        send_arp_packet(2, sha_hi, sha_lo, spa);
    }
}

static void handle_icmp(int src_ip, int off, int len) {
    if (len < 8) return;
    int type = rd_b(g_net_rx, off + 0);
    int code = rd_b(g_net_rx, off + 1);
    if (type == 8 && code == 0) {
        /* Echo Request -> send Echo Reply */
        if (len > 1400) return;
        int i;
        for (i = 0; i < len; i++) wr_b(g_net_l4, i, rd_b(g_net_rx, off + i));
        wr_b(g_net_l4, 0, 0);
        wr_b(g_net_l4, 1, 0);
        wr_16(g_net_l4, 2, 0);
        wr_16(g_net_l4, 2, ip_csum(g_net_l4, 0, len));
        send_ipv4_l4(src_ip, IP_PROTO_ICMP, len);
    } else if (type == 0 && code == 0 && g_ping_wait) {
        int id = rd_16(g_net_rx, off + 4);
        int seq = rd_16(g_net_rx, off + 6);
        if (id == (g_ping_id & 0xFFFF) && seq == (g_ping_seq & 0xFFFF)) {
            g_ping_got = 1;
            g_ping_from = src_ip;
            g_ping_rtt = hw_cycles() - g_ping_t0;
        }
    }
}

static void handle_udp(int src_ip, int off, int len) {
    if (len < 8) return;
    int sport = rd_16(g_net_rx, off + 0);
    int dport = rd_16(g_net_rx, off + 2);
    int ulen  = rd_16(g_net_rx, off + 4);
    if (ulen < 8 || ulen > len) return;
    int plen = ulen - 8;
    int i;
    for (i = 0; i < NET_MAX_SOCKS; i++) {
        if (g_sk_used[i] && g_sk_type[i] == SOCK_DGRAM && g_sk_lport[i] == dport) {
            sk_push_dgram(i, src_ip, sport, g_net_rx, off + 8, plen);
            return;
        }
    }
}

static void handle_tcp(int src_ip, int off, int len) {
    if (len < 20) return;
    int sport = rd_16(g_net_rx, off + 0);
    int dport = rd_16(g_net_rx, off + 2);
    int seq   = rd_32(g_net_rx, off + 4);
    int ack   = rd_32(g_net_rx, off + 8);
    int hlen  = ((rd_b(g_net_rx, off + 12) >> 4) & 0xF) * 4;
    int flags = rd_b(g_net_rx, off + 13);
    if (hlen < 20 || hlen > len) return;
    int plen  = len - hlen;
    (void)ack;

    int sid = -1;
    int listener = -1;
    int i;
    for (i = 0; i < NET_MAX_SOCKS; i++) {
        if (!g_sk_used[i] || g_sk_type[i] != SOCK_STREAM) continue;
        if (g_sk_lport[i] == dport && g_sk_state[i] != TCP_ST_LISTEN &&
            u32_eq(g_sk_rip[i], src_ip) && g_sk_rport[i] == sport) {
            sid = i;
            break;
        }
        if (g_sk_lport[i] == dport && g_sk_state[i] == TCP_ST_LISTEN) {
            listener = i;
        }
    }

    if (sid < 0 && listener >= 0 && (flags & TCP_SYN)) {
        /* Allocate child socket for incoming connection */
        int cid = net_sock_open(SOCK_STREAM);
        if (cid >= 0) {
            g_sk_lport[cid] = dport;
            g_sk_rip[cid] = src_ip & 0xFFFFFFFF;
            g_sk_rport[cid] = sport;
            g_sk_ack[cid] = (seq + 1) & 0xFFFFFFFF;
            g_sk_seq[cid] = (0x20000000 + hw_cycles()) & 0xFFFFFFFF;
            g_sk_state[cid] = TCP_ST_ESTABLISHED;
            g_sk_parent[cid] = listener;
            g_sk_accepted[cid] = 0;
            send_tcp_seg(src_ip, dport, sport, g_sk_seq[cid], g_sk_ack[cid], TCP_SYN | TCP_ACK, 0);
            g_sk_seq[cid] = (g_sk_seq[cid] + 1) & 0xFFFFFFFF;
        }
        return;
    }

    if (sid < 0) return;

    if (flags & TCP_RST) {
        g_sk_eof[sid] = 1;
        g_sk_state[sid] = TCP_ST_CLOSED;
        return;
    }

    if (g_sk_state[sid] == TCP_ST_SYN_SENT) {
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)) {
            g_sk_seq[sid] = (g_sk_seq[sid] + 1) & 0xFFFFFFFF;
            g_sk_ack[sid] = (seq + 1) & 0xFFFFFFFF;
            g_sk_state[sid] = TCP_ST_ESTABLISHED;
            send_tcp_seg(src_ip, dport, sport, g_sk_seq[sid], g_sk_ack[sid], TCP_ACK, 0);
        }
        return;
    }

    if (plen > 0) {
        if (u32_eq(seq, g_sk_ack[sid])) {
            int j;
            int fit = sk_rx_free(sid);
            if (plen < fit) fit = plen;
            for (j = 0; j < fit; j++) {
                sk_rx_push_b(sid, rd_b(g_net_rx, off + hlen + j));
            }
            g_sk_ack[sid] = (g_sk_ack[sid] + fit) & 0xFFFFFFFF;
        }
        send_tcp_seg_w(src_ip, dport, sport, g_sk_seq[sid], g_sk_ack[sid],
                       TCP_ACK, sk_rx_free(sid), 0);
    }

    if (flags & TCP_FIN) {
        if (u32_eq((seq + plen) & 0xFFFFFFFF, g_sk_ack[sid])) {
            g_sk_ack[sid] = (g_sk_ack[sid] + 1) & 0xFFFFFFFF;
        }
        g_sk_eof[sid] = 1;
        send_tcp_seg_w(src_ip, dport, sport, g_sk_seq[sid], g_sk_ack[sid],
                       TCP_ACK, sk_rx_free(sid), 0);
        if (g_sk_state[sid] == TCP_ST_FIN_WAIT) {
            g_sk_state[sid] = TCP_ST_CLOSED;
        } else {
            g_sk_state[sid] = TCP_ST_CLOSE_WAIT;
        }
    }
}

void net_poll(void) {
    if (!eth_present()) return;
    int count;
    for (count = 0; count < 16; count++) {
        int flen = eth_recv_words(g_net_rx, ETH_MAX_FRAME);
        if (flen <= 0) break;
        if (flen < 14) continue;
        int etype = rd_16(g_net_rx, 12);
        if (etype == ETH_TYPE_ARP) {
            handle_arp(14, flen - 14);
        } else if (etype == ETH_TYPE_IPV4) {
            if (flen < 34) continue;
            int ver_ihl = rd_b(g_net_rx, 14);
            if (((ver_ihl >> 4) & 0xF) != 4) continue;
            int ihl = (ver_ihl & 0xF) * 4;
            int tot = rd_16(g_net_rx, 16);
            if (ihl < 20 || tot < ihl || 14 + tot > flen) continue;
            int proto = rd_b(g_net_rx, 23);
            int src_ip = rd_32(g_net_rx, 26);
            int dst_ip = rd_32(g_net_rx, 30);
            if (!u32_eq(dst_ip, g_net_ip) && !u32_eq(dst_ip, 0xFFFFFFFF)) continue;
            int l4_off = 14 + ihl;
            int l4_len = tot - ihl;
            if (proto == IP_PROTO_ICMP) handle_icmp(src_ip, l4_off, l4_len);
            else if (proto == IP_PROTO_UDP) handle_udp(src_ip, l4_off, l4_len);
            else if (proto == IP_PROTO_TCP) handle_tcp(src_ip, l4_off, l4_len);
        }
    }
}

/* --------------------------------------------------------------------------
 * Public Kernel Net API
 * -------------------------------------------------------------------------- */

void net_init(void) {
    eth_init();
    eth_get_mac(&g_net_mac_hi, &g_net_mac_lo);
    g_net_ip   = make_ip(10, 0, 2, 15);
    g_net_mask = make_ip(255, 255, 255, 0);
    g_net_gw   = make_ip(10, 0, 2, 2);
    g_net_dns  = make_ip(10, 0, 2, 3);
    g_net_ip_id = 1;
    g_net_ephem_port = 49152;
    g_ping_wait = 0;
    int i;
    for (i = 0; i < NET_ARP_MAX; i++) g_arp_valid[i] = 0;
    for (i = 0; i < NET_MAX_SOCKS; i++) {
        g_sk_used[i] = 0;
        g_sk_state[i] = TCP_ST_CLOSED;
        g_sk_parent[i] = -1;
        g_sk_accepted[i] = 0;
        sk_rx_clear(i);
    }
}

int net_get_info(net_info_t *out) {
    if (!out) return -1;
    int st = eth_status();
    out->present  = eth_present();
    out->link_up  = (st & ETH_STAT_LINK_UP) ? 1 : 0;
    out->loopback = eth_get_loopback();
    out->mac_hi   = g_net_mac_hi;
    out->mac_lo   = g_net_mac_lo;
    out->ip       = g_net_ip;
    out->netmask  = g_net_mask;
    out->gateway  = g_net_gw;
    out->dns      = g_net_dns;
    eth_stats(&out->tx_cnt, &out->rx_cnt, &out->drop_cnt);
    return 0;
}

int net_set_cfg(int ip, int netmask, int gateway, int dns, int loopback) {
    if (ip != 0)      g_net_ip = ip & 0xFFFFFFFF;
    if (netmask != 0) g_net_mask = netmask & 0xFFFFFFFF;
    if (gateway != 0) g_net_gw = gateway & 0xFFFFFFFF;
    if (dns != 0)     g_net_dns = dns & 0xFFFFFFFF;
    if (loopback >= 0) eth_set_loopback(loopback ? 1 : 0);
    return 0;
}

int net_arp_list(net_arp_entry_t *out, int max_entries) {
    if (!out || max_entries <= 0) return 0;
    int i, n = 0;
    for (i = 0; i < NET_ARP_MAX && n < max_entries; i++) {
        if (g_arp_valid[i]) {
            out[n].valid  = 1;
            out[n].ip     = g_arp_ip[i];
            out[n].mac_hi = g_arp_mac_hi[i];
            out[n].mac_lo = g_arp_mac_lo[i];
            n++;
        }
    }
    return n;
}

int net_ping(int dst_ip, int seq, int timeout_polls) {
    if (is_loopback_ip(dst_ip)) {
        return 1; /* 1-cycle local loopback */
    }
    if (!eth_present()) return -1;
    if (timeout_polls <= 0) timeout_polls = 200;

    g_ping_id = 0x4D59; /* 'MY' */
    g_ping_seq = seq & 0xFFFF;
    g_ping_got = 0;
    g_ping_wait = 1;
    g_ping_t0 = hw_cycles();

    wr_b(g_net_l4, 0, 8); /* Echo Request */
    wr_b(g_net_l4, 1, 0);
    wr_16(g_net_l4, 2, 0);
    wr_16(g_net_l4, 4, g_ping_id);
    wr_16(g_net_l4, 6, g_ping_seq);
    /* 16 bytes payload */
    int i;
    for (i = 0; i < 16; i++) wr_b(g_net_l4, 8 + i, 0x41 + i);
    wr_16(g_net_l4, 2, ip_csum(g_net_l4, 0, 24));

    if (send_ipv4_l4(dst_ip, IP_PROTO_ICMP, 24) < 0) {
        g_ping_wait = 0;
        return -1;
    }

    int p;
    for (p = 0; p < timeout_polls; p++) {
        net_poll();
        if (g_ping_got) {
            g_ping_wait = 0;
            int rtt = g_ping_rtt;
            if (rtt < 0) rtt = 0;
            return rtt;
        }
    }
    g_ping_wait = 0;
    return -1;
}

static int parse_ipv4_str(const char *s, int *out_ip) {
    int parts[4];
    int pi = 0, val = 0, has_d = 0;
    int i = 0;
    while (1) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            if (val > 255) return 0;
            has_d = 1;
        } else if (c == '.' || c == '\0') {
            if (!has_d || pi >= 4) return 0;
            parts[pi++] = val;
            val = 0;
            has_d = 0;
            if (c == '\0') break;
        } else {
            return 0;
        }
        i++;
    }
    if (pi != 4) return 0;
    *out_ip = make_ip(parts[0], parts[1], parts[2], parts[3]);
    return 1;
}

int net_dns_resolve(const char *hostname, int *out_ip) {
    if (!hostname || !hostname[0] || !out_ip) return -1;
    if (parse_ipv4_str(hostname, out_ip)) return 0;
    if (k_strcmp(hostname, "localhost") == 0) {
        *out_ip = make_ip(127, 0, 0, 1);
        return 0;
    }
    if (!eth_present()) return -1;

    int sid = net_sock_open(SOCK_DGRAM);
    if (sid < 0) return -1;
    int lport = g_net_ephem_port++;
    if (g_net_ephem_port > 65000) g_net_ephem_port = 49152;
    g_sk_lport[sid] = lport;

    int txid = (0x1234 + lport) & 0xFFFF;
    int pos = 8;
    wr_16(g_net_l4, pos + 0, txid);
    wr_16(g_net_l4, pos + 2, 0x0100); /* RD=1 */
    wr_16(g_net_l4, pos + 4, 1);      /* QDCOUNT=1 */
    wr_16(g_net_l4, pos + 6, 0);
    wr_16(g_net_l4, pos + 8, 0);
    wr_16(g_net_l4, pos + 10, 0);
    pos += 12;

    /* Encode QNAME labels */
    int i = 0;
    while (hostname[i]) {
        int lstart = i;
        while (hostname[i] && hostname[i] != '.') i++;
        int llen = i - lstart;
        if (llen <= 0 || llen > 63 || pos + llen + 6 > 400) {
            net_sock_close(sid);
            return -1;
        }
        wr_b(g_net_l4, pos++, llen);
        int k;
        for (k = 0; k < llen; k++) wr_b(g_net_l4, pos++, hostname[lstart + k]);
        if (hostname[i] == '.') i++;
    }
    wr_b(g_net_l4, pos++, 0);
    wr_16(g_net_l4, pos, 1); pos += 2; /* TYPE A */
    wr_16(g_net_l4, pos, 1); pos += 2; /* CLASS IN */

    if (send_udp_seg(g_net_dns, lport, 53, pos - 8) < 0) {
        net_sock_close(sid);
        return -1;
    }

    int p;
    for (p = 0; p < 1000; p++) {
        eth_poll_wait();
        net_poll();
        if (sk_rx_avail(sid) >= 8) {
            /* Read packed datagram header + payload directly from socket ring */
            int dlen = (sk_rx_pop_b(sid) << 8);
            dlen |= sk_rx_pop_b(sid);
            int k;
            for (k = 0; k < 6; k++) (void)sk_rx_pop_b(sid); /* skip ip+port */
            if (dlen > 512) dlen = 512;
            for (k = 0; k < dlen; k++) wr_b(g_net_l4, k, sk_rx_pop_b(sid));
            int rtx = rd_16(g_net_l4, 0);
            int ancount = rd_16(g_net_l4, 6);
            if (rtx != txid || ancount < 1) {
                net_sock_close(sid);
                return -1;
            }
            /* Skip question section */
            int qp = 12;
            while (qp < dlen) {
                int lab = rd_b(g_net_l4, qp++);
                if (lab == 0) break;
                if ((lab & 0xC0) != 0) { qp++; break; }
                qp += lab;
            }
            qp += 4;
            /* Read first answer */
            int a;
            for (a = 0; a < ancount && qp + 12 <= dlen; a++) {
                int nl = rd_b(g_net_l4, qp);
                if ((nl & 0xC0) == 0xC0) qp += 2;
                else {
                    while (qp < dlen && rd_b(g_net_l4, qp) != 0) qp += rd_b(g_net_l4, qp) + 1;
                    qp++;
                }
                if (qp + 10 > dlen) break;
                int rtype = rd_16(g_net_l4, qp);
                int rdlen = rd_16(g_net_l4, qp + 8);
                qp += 10;
                if (rtype == 1 && rdlen == 4 && qp + 4 <= dlen) {
                    *out_ip = rd_32(g_net_l4, qp);
                    net_sock_close(sid);
                    return 0;
                }
                qp += rdlen;
            }
            net_sock_close(sid);
            return -1;
        }
    }
    net_sock_close(sid);
    return -1;
}

int net_sock_open(int type) {
    if (type != SOCK_DGRAM && type != SOCK_STREAM) return -1;
    int i;
    for (i = 0; i < NET_MAX_SOCKS; i++) {
        if (!g_sk_used[i]) {
            g_sk_used[i] = 1;
            g_sk_type[i] = type;
            g_sk_state[i] = TCP_ST_CLOSED;
            g_sk_lport[i] = g_net_ephem_port++;
            if (g_net_ephem_port > 65000) g_net_ephem_port = 49152;
            g_sk_rip[i] = 0;
            g_sk_rport[i] = 0;
            g_sk_seq[i] = 0;
            g_sk_ack[i] = 0;
            g_sk_parent[i] = -1;
            g_sk_accepted[i] = 0;
            sk_rx_clear(i);
            return i;
        }
    }
    return -1;
}

int net_sock_close(int sid) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (g_sk_state[sid] == TCP_ST_LISTEN) {
        int i;
        g_sk_used[sid] = 0;
        for (i = 0; i < NET_MAX_SOCKS; i++) {
            if (g_sk_used[i] && g_sk_parent[i] == sid) {
                if (!g_sk_accepted[i]) net_sock_close(i);
                else g_sk_parent[i] = -1;
            }
        }
    }
    if (g_sk_type[sid] == SOCK_STREAM &&
        (g_sk_state[sid] == TCP_ST_ESTABLISHED || g_sk_state[sid] == TCP_ST_CLOSE_WAIT)) {
        send_tcp_seg(g_sk_rip[sid], g_sk_lport[sid], g_sk_rport[sid],
                     g_sk_seq[sid], g_sk_ack[sid], TCP_FIN | TCP_ACK, 0);
        g_sk_seq[sid] = (g_sk_seq[sid] + 1) & 0xFFFFFFFF;
    }
    g_sk_used[sid] = 0;
    g_sk_state[sid] = TCP_ST_CLOSED;
    g_sk_parent[sid] = -1;
    sk_rx_clear(sid);
    return 0;
}

int net_sock_bind(int sid, int port) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (port < 1 || port > 65535) return -1;
    int i;
    for (i = 0; i < NET_MAX_SOCKS; i++) {
        if (i != sid && g_sk_used[i] && g_sk_type[i] == g_sk_type[sid] && g_sk_lport[i] == port) return -1;
    }
    g_sk_lport[sid] = port;
    return 0;
}

int net_sock_listen(int sid) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (g_sk_type[sid] != SOCK_STREAM) return -1;
    g_sk_state[sid] = TCP_ST_LISTEN;
    return 0;
}

int net_sock_accept(int sid, int *out_ip, int *out_port) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (g_sk_state[sid] != TCP_ST_LISTEN) return -1;
    int p;
    for (p = 0; p < 500; p++) {
        net_poll();
        int i;
        for (i = 0; i < NET_MAX_SOCKS; i++) {
            if (g_sk_used[i] && g_sk_parent[i] == sid && !g_sk_accepted[i]) {
                g_sk_accepted[i] = 1;
                if (out_ip) *out_ip = g_sk_rip[i];
                if (out_port) *out_port = g_sk_rport[i];
                return i;
            }
        }
    }
    return -1;
}

int net_sock_connect(int sid, int dst_ip, int dst_port) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    g_sk_rip[sid] = dst_ip & 0xFFFFFFFF;
    g_sk_rport[sid] = dst_port & 0xFFFF;
    if (g_sk_type[sid] == SOCK_DGRAM) return 0;

    if (!eth_present()) return -1;
    g_sk_seq[sid] = (0x10000000 + hw_cycles() + sid * 4096) & 0xFFFFFFFF;
    g_sk_ack[sid] = 0;
    g_sk_state[sid] = TCP_ST_SYN_SENT;
    sk_rx_clear(sid);

    int tries;
    for (tries = 0; tries < 3; tries++) {
        if (send_tcp_seg(g_sk_rip[sid], g_sk_lport[sid], g_sk_rport[sid],
                         g_sk_seq[sid], 0, TCP_SYN, 0) < 0) {
            g_sk_state[sid] = TCP_ST_CLOSED;
            return -1;
        }
        int p;
        for (p = 0; p < 1000; p++) {
            eth_poll_wait();
            net_poll();
            if (g_sk_state[sid] == TCP_ST_ESTABLISHED) {
                return 0;
            }
            if (g_sk_state[sid] == TCP_ST_CLOSED) return -1;
        }
    }
    g_sk_state[sid] = TCP_ST_CLOSED;
    return -1;
}

int net_sock_sendto(int sid, const char *buf, int len, int dst_ip, int dst_port) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (!buf || len < 0) return -1;
    if (g_sk_type[sid] == SOCK_STREAM) {
        return net_sock_write(sid, buf, len);
    }
    if (len > 1000) len = 1000;
    int i;
    for (i = 0; i < len; i++) wr_b(g_net_l4, 8 + i, buf[i] & 0xFF);
    if (send_udp_seg(dst_ip, g_sk_lport[sid], dst_port, len) < 0) return -1;
    return len;
}

int net_sock_recvfrom(int sid, char *buf, int max_len, int *out_ip, int *out_port, int nonblock) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (!buf || max_len <= 0) return -1;
    if (g_sk_type[sid] == SOCK_STREAM) {
        if (out_ip) *out_ip = g_sk_rip[sid];
        if (out_port) *out_port = g_sk_rport[sid];
        return net_sock_read(sid, buf, max_len);
    }
    int polls = nonblock ? 4 : 3000;
    int p;
    for (p = 0; p < polls; p++) {
        if (!nonblock) eth_poll_wait();
        net_poll();
        if (sk_rx_avail(sid) >= 8) {
            int dlen = (sk_rx_pop_b(sid) << 8);
            dlen |= sk_rx_pop_b(sid);
            int sip = (sk_rx_pop_b(sid) << 24);
            sip |= (sk_rx_pop_b(sid) << 16);
            sip |= (sk_rx_pop_b(sid) << 8);
            sip |= sk_rx_pop_b(sid);
            sip &= 0xFFFFFFFF;
            int sport = (sk_rx_pop_b(sid) << 8);
            sport |= sk_rx_pop_b(sid);
            if (out_ip) *out_ip = sip;
            if (out_port) *out_port = sport;
            int n = 0;
            int i;
            for (i = 0; i < dlen; i++) {
                int b = sk_rx_pop_b(sid);
                if (b < 0) break;
                if (n < max_len) buf[n++] = (char)b;
            }
            return n;
        }
    }
    return 0;
}

int net_sock_avail(int sid) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -2;
    if (g_sk_type[sid] != SOCK_STREAM) return -2;
    net_poll();
    int n = sk_rx_avail(sid);
    if (n > 0) return n;
    if (g_sk_eof[sid] || g_sk_state[sid] == TCP_ST_CLOSED) return -1;
    return 0;
}

int net_sock_read(int sid, char *buf, int len) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (!buf || len <= 0) return 0;
    if (g_sk_type[sid] == SOCK_DGRAM) {
        return net_sock_recvfrom(sid, buf, len, (int *)0, (int *)0, 0);
    }
    int p;
    for (p = 0; p < 3000; p++) {
        eth_poll_wait();
        net_poll();
        if (sk_rx_avail(sid) > 0) {
            int was_low = (sk_rx_free(sid) < 512);
            int n = 0;
            while (n < len && sk_rx_avail(sid) > 0) {
                int b = sk_rx_pop_b(sid);
                if (b < 0) break;
                buf[n++] = (char)b;
            }
            if (was_low && g_sk_state[sid] == TCP_ST_ESTABLISHED && sk_rx_free(sid) >= 512) {
                send_tcp_seg_w(g_sk_rip[sid], g_sk_lport[sid], g_sk_rport[sid],
                               g_sk_seq[sid], g_sk_ack[sid], TCP_ACK,
                               sk_rx_free(sid), 0);
            }
            return n;
        }
        if (g_sk_eof[sid] || g_sk_state[sid] == TCP_ST_CLOSED) {
            return 0; /* EOF */
        }
    }
    return 0;
}

int net_sock_write(int sid, const char *buf, int len) {
    if (sid < 0 || sid >= NET_MAX_SOCKS || !g_sk_used[sid]) return -1;
    if (!buf || len <= 0) return 0;
    if (g_sk_type[sid] == SOCK_DGRAM) {
        return net_sock_sendto(sid, buf, len, g_sk_rip[sid], g_sk_rport[sid]);
    }
    if (g_sk_state[sid] != TCP_ST_ESTABLISHED && g_sk_state[sid] != TCP_ST_CLOSE_WAIT) {
        return -1;
    }
    int sent = 0;
    while (sent < len) {
        int chunk = len - sent;
        if (chunk > 1024) chunk = 1024;
        int i;
        for (i = 0; i < chunk; i++) wr_b(g_net_l4, 20 + i, buf[sent + i] & 0xFF);
        if (send_tcp_seg_w(g_sk_rip[sid], g_sk_lport[sid], g_sk_rport[sid],
                           g_sk_seq[sid], g_sk_ack[sid], TCP_PSH | TCP_ACK,
                           sk_rx_free(sid), chunk) < 0) {
            return sent > 0 ? sent : -1;
        }
        g_sk_seq[sid] = (g_sk_seq[sid] + chunk) & 0xFFFFFFFF;
        sent += chunk;
        net_poll();
    }
    return sent;
}
