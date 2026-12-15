/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

#ifndef CODETCP_NET_H
#define CODETCP_NET_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned long  u32;

#define ETH_HDR     14
#define ETH_MTU     1500
#define ETH_FRAME   1514
#define ETH_ARP     0x0806
#define ETH_IP      0x0800

#define IP_HDR      20
#define UDP_HDR     8
#define IP_ICMP     1
#define IP_TCP      6
#define IP_UDP      17

/* 18.2 Hz BIOS tick, about 55 ms */
#define TICKS_PER_SEC 18

extern u8 my_mac[6];
extern u8 my_ip[4];
extern u8 netmask[4];
extern u8 gateway[4];
extern u8 dns_ip[4];
extern const u8 bcast_mac[6];

u16  ntohs(u16 v);
u32  ntohl(u32 v);
#define htons ntohs
#define htonl ntohl

u32  ticks(void);
u16  cksum(const void *data, u16 len, u32 sum);

/* pktdrv.c */
int  pkt_open(void);
int  pkt_open_ex(int all);
int  pkt_find(int from);
int  pkt_info(int vec, char *name, int max, int *cls, int *type, int *func);
int  pkt_set_mode(int mode);
int  pkt_stats(u32 *st);
void pkt_close(void);
const char *pkt_name(void);
int  pkt_vector(void);
int  pkt_send(u8 *frame, u16 len);
u8  *pkt_recv(u16 *len);
void pkt_done(void);

/* net.c */
int  eth_send(const u8 *dst, u16 type, u8 *frame, u16 payload);


int  ip_send(const u8 *dst_mac, const u8 *dst_ip, u8 proto, u8 *frame, u16 payload);
int  udp_send(const u8 *dst_mac, const u8 *dst_ip, u16 sport, u16 dport, u8 *frame, u16 payload);

/* payload area of an outgoing frame starts after these bytes */
#define UDP_DATA (ETH_HDR + IP_HDR + UDP_HDR)

typedef void (*icmp_handler)(const u8 *src_ip, u16 id, u16 seq, u8 ttl);
void icmp_listen(icmp_handler h);
int  ip_local(const u8 *ip);
int  arp_resolve(const u8 *ip, u8 *mac);

typedef void (*udp_handler)(const u8 *src_ip, u16 sport, u16 dport, const u8 *data, u16 len);
void udp_listen(udp_handler h);
void net_poll(void);

/* tcp.c */
#define TCP_SOCKS 6
#define TCP_RXSZ  2048
#define TCP_TXSZ  2048

enum {
    TCP_CLOSED, TCP_LISTEN, TCP_SYN_SENT, TCP_SYN_RCVD, TCP_ESTABLISHED,
    TCP_FIN_WAIT_1, TCP_FIN_WAIT_2, TCP_CLOSE_WAIT, TCP_CLOSING,
    TCP_LAST_ACK, TCP_TIME_WAIT
};
enum { TCP_ERR_NONE, TCP_ERR_REFUSED, TCP_ERR_RESET, TCP_ERR_TIMEOUT };

void tcp_in(const u8 *src_mac, const u8 *ip, u16 hl, u16 total);
void tcp_timers(void);
int  tcp_connect(const u8 *ip, u16 port);
int  tcp_listen(u16 port);
int  tcp_read(int s, u8 *buf, u16 max);
int  tcp_write(int s, const u8 *buf, u16 len);
void tcp_close(int s);
void tcp_abort(int s);
void tcp_shutdown_all(void);
int  tcp_state(int s);
int  tcp_error(int s);
int  tcp_unsent(int s);
int  tcp_avail(int s);
int  tcp_room(int s);

/* dhcp.c */
int  dhcp_run(int verbose);
u32  dhcp_lease(void);

/* dns.c */
int  dns_resolve(const char *name, u8 *ip);

/* cfg.c */
int  parse_ip(const char *s, u8 *ip);
int  cfg_load(void);
int  cfg_save(void);
const char *cfg_path(void);

#endif
