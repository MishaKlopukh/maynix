#ifndef MAYNIX_LIBC_NET_H
#define MAYNIX_LIBC_NET_H

#include "../maynix/syscall.h"

int net_info(net_info_t *out);
int net_set_cfg(int ip, int netmask, int gateway, int dns, int loopback);
int net_arp_list(net_arp_entry_t *out, int max_entries);
int net_ping(int dst_ip, int seq, int timeout_polls);
int net_resolve(const char *hostname, int *out_ip);
int net_poll(void);
/* TCP buffered bytes, 0 while idle, -1 after EOF; -2 for invalid/non-TCP. */
int m_sock_avail(int fd);
int m_sock_cloexec(int fd);

int m_socket(int type);
int m_bind(int fd, int port);
int m_listen(int fd);
int m_accept(int fd, int *out_ip, int *out_port);
int m_connect(int fd, int dst_ip, int dst_port);
int m_sendto(int fd, const char *buf, int len, int dst_ip, int dst_port);
int m_recvfrom(int fd, char *buf, int max_len, int *out_ip, int *out_port, int nonblock);

int  net_parse_ip(const char *s, int *out_ip);
void net_fmt_ip(int ip, char *buf);

#endif
