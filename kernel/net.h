#ifndef MAYNIX_KERNEL_NET_H
#define MAYNIX_KERNEL_NET_H

#include "../include/maynix/syscall.h"

#define NET_MAX_SOCKS 6
#define NET_ARP_MAX   8

void net_init(void);
void net_poll(void);
int  net_get_info(net_info_t *out);
int  net_set_cfg(int ip, int netmask, int gateway, int dns, int loopback);
int  net_arp_list(net_arp_entry_t *out, int max_entries);
int  net_ping(int dst_ip, int seq, int timeout_polls);
int  net_dns_resolve(const char *hostname, int *out_ip);

int  net_sock_open(int type);
int  net_sock_close(int sid);
int  net_sock_bind(int sid, int port);
int  net_sock_listen(int sid);
int  net_sock_accept(int sid, int *out_ip, int *out_port);
int  net_sock_connect(int sid, int dst_ip, int dst_port);
int  net_sock_sendto(int sid, const char *buf, int len, int dst_ip, int dst_port);
int  net_sock_recvfrom(int sid, char *buf, int max_len, int *out_ip, int *out_port, int nonblock);
int  net_sock_read(int sid, char *buf, int len);
int  net_sock_avail(int sid);
int  net_sock_write(int sid, const char *buf, int len);

#endif
