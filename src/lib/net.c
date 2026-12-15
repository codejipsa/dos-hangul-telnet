/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

#include <dos.h>
#include <string.h>
#include "net.h"

u8 my_mac[6];
u8 my_ip[4];
u8 netmask[4];
u8 gateway[4];
u8 dns_ip[4];
const u8 bcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static udp_handler udp_cb = 0;
static icmp_handler icmp_cb = 0;
static u16 ip_id = 1;

#define ARP_N 8
static struct { u8 ip[4]; u8 mac[6]; u8 used; } arp_tab[ARP_N];
static int arp_next = 0;

u16 ntohs(u16 v) { return (u16)((v << 8) | (v >> 8)); }

u32 ntohl(u32 v)
{
    return ((v & 0xFFul) << 24) | ((v & 0xFF00ul) << 8) |
           ((v >> 8) & 0xFF00ul) | (v >> 24);
}

u32 ticks(void)
{
    return *(volatile u32 __far *)MK_FP(0x40, 0x6C);
}

/* RFC 1071 one's complement sum; sum carries a pseudo header */
u16 cksum(const void *data, u16 len, u32 sum)
{
    const u8 *p = (const u8 *)data;
    while (len > 1) {
        sum += ((u16)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (u16)p[0] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

static void put16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static u16  get16(const u8 *p)  { return ((u16)p[0] << 8) | p[1]; }

int eth_send(const u8 *dst, u16 type, u8 *frame, u16 payload)
{
    memcpy(frame, dst, 6);
    memcpy(frame + 6, my_mac, 6);
    put16(frame + 12, type);
    return pkt_send(frame, ETH_HDR + payload);
}

int ip_send(const u8 *dst_mac, const u8 *dst_ip, u8 proto, u8 *frame, u16 payload)
{
    u8 *ip = frame + ETH_HDR;
    u16 total = IP_HDR + payload;

    ip[0] = 0x45;
    ip[1] = 0;
    put16(ip + 2, total);
    put16(ip + 4, ip_id++);
    put16(ip + 6, 0x4000);      /* DF */
    ip[8] = 64;
    ip[9] = proto;
    put16(ip + 10, 0);
    memcpy(ip + 12, my_ip, 4);
    memcpy(ip + 16, dst_ip, 4);
    put16(ip + 10, cksum(ip, IP_HDR, 0));
    return eth_send(dst_mac, ETH_IP, frame, total);
}

int udp_send(const u8 *dst_mac, const u8 *dst_ip, u16 sport, u16 dport, u8 *frame, u16 payload)
{
    u8 *udp = frame + ETH_HDR + IP_HDR;
    u16 len = UDP_HDR + payload;

    put16(udp, sport);
    put16(udp + 2, dport);
    put16(udp + 4, len);
    put16(udp + 6, 0);          /* UDP checksum is optional on IPv4 */
    return ip_send(dst_mac, dst_ip, IP_UDP, frame, len);
}

void udp_listen(udp_handler h)   { udp_cb = h; }
void icmp_listen(icmp_handler h) { icmp_cb = h; }

static u8 txbuf[ETH_FRAME + 4];

static int arp_find(const u8 *ip)
{
    int i;
    for (i = 0; i < ARP_N; i++)
        if (arp_tab[i].used && memcmp(arp_tab[i].ip, ip, 4) == 0)
            return i;
    return -1;
}

static void arp_store(const u8 *ip, const u8 *mac)
{
    int i = arp_find(ip);
    if (i < 0) {
        i = arp_next;
        arp_next = (arp_next + 1) % ARP_N;
    }
    memcpy(arp_tab[i].ip, ip, 4);
    memcpy(arp_tab[i].mac, mac, 6);
    arp_tab[i].used = 1;
}

static void arp_send(u16 op, const u8 *dst_mac, const u8 *tha, const u8 *tpa)
{
    u8 *r = txbuf + ETH_HDR;
    put16(r, 1);
    put16(r + 2, ETH_IP);
    r[4] = 6;
    r[5] = 4;
    put16(r + 6, op);
    memcpy(r + 8, my_mac, 6);
    memcpy(r + 14, my_ip, 4);
    memcpy(r + 18, tha, 6);
    memcpy(r + 24, tpa, 4);
    eth_send(dst_mac, ETH_ARP, txbuf, 28);
}

int ip_local(const u8 *ip)
{
    int i;
    for (i = 0; i < 4; i++)
        if ((ip[i] & netmask[i]) != (my_ip[i] & netmask[i]))
            return 0;
    return 1;
}

/* next hop is the target itself on the local subnet, otherwise the gateway */
int arp_resolve(const u8 *ip, u8 *mac)
{
    static const u8 zero_mac[6] = { 0, 0, 0, 0, 0, 0 };
    const u8 *hop = ip;
    int i, tries;

    if (ip[0] == 255 && ip[1] == 255 && ip[2] == 255 && ip[3] == 255) {
        memcpy(mac, bcast_mac, 6);
        return 0;
    }
    if (!ip_local(ip))
        hop = gateway;
    for (tries = 0; tries < 3; tries++) {
        u32 start;
        if ((i = arp_find(hop)) >= 0) {
            memcpy(mac, arp_tab[i].mac, 6);
            return 0;
        }
        arp_send(1, bcast_mac, zero_mac, hop);
        start = ticks();
        while (ticks() - start < TICKS_PER_SEC) {
            net_poll();
            if ((i = arp_find(hop)) >= 0) {
                memcpy(mac, arp_tab[i].mac, 6);
                return 0;
            }
        }
    }
    return -1;
}

static void arp_in(const u8 *a, u16 len)
{
    if (len < 28 || get16(a) != 1 || get16(a + 2) != ETH_IP || a[4] != 6 || a[5] != 4)
        return;
    if (my_ip[0] == 0 || memcmp(a + 24, my_ip, 4) != 0)
        return;
    arp_store(a + 14, a + 8);
    if (get16(a + 6) == 1) {
        u8 *r = txbuf + ETH_HDR;
        put16(r, 1);
        put16(r + 2, ETH_IP);
        r[4] = 6;
        r[5] = 4;
        put16(r + 6, 2);
        memcpy(r + 8, my_mac, 6);
        memcpy(r + 14, my_ip, 4);
        memcpy(r + 18, a + 8, 6);
        memcpy(r + 24, a + 14, 4);
        eth_send(a + 8, ETH_ARP, txbuf, 28);
    }
}

static void icmp_in(const u8 *src_mac, const u8 *ip, u16 hl, u16 total)
{
    const u8 *ic = ip + hl;
    u16 n = total - hl;
    if (n < 8 || cksum(ic, n, 0) != 0)
        return;
    if (ic[0] == 8 && n <= ETH_MTU - IP_HDR) {
        /* echo request -> echo reply with the same identifier, sequence and data */
        u8 *r = txbuf + ETH_HDR + IP_HDR;
        memcpy(r, ic, n);
        r[0] = 0;
        put16(r + 2, 0);
        put16(r + 2, cksum(r, n, 0));
        ip_send(src_mac, ip + 12, IP_ICMP, txbuf, n);
    } else if (ic[0] == 0 && icmp_cb) {
        icmp_cb(ip + 12, get16(ic + 4), get16(ic + 6), ip[8]);
    }
}

/* IP reassembly (RFC 791, RFC 815): one datagram at a time, up to RS_MAX bytes,
   8-byte blocks tracked in a bitmap, abandoned after RS_TICKS */
#define RS_MAX   4096
#define RS_TICKS (15 * TICKS_PER_SEC)

static u8  rs_buf[IP_HDR + RS_MAX];
static u8  rs_map[RS_MAX / 64];
static u8  rs_src[4], rs_proto, rs_active;
static u16 rs_id, rs_total;
static u32 rs_time;

static void ip_in(const u8 *src_mac, const u8 *ip, u16 len);

static void reassemble(const u8 *src_mac, const u8 *ip, u16 hl, u16 total)
{
    u16 fr = get16(ip + 6);
    u16 off = (fr & 0x1FFF) * 8, n = total - hl, b, last;
    int mf = (fr & 0x2000) != 0;

    if (!rs_active || memcmp(rs_src, ip + 12, 4) != 0 || rs_id != get16(ip + 4) ||
        rs_proto != ip[9] || ticks() - rs_time > RS_TICKS) {
        memset(rs_map, 0, sizeof(rs_map));
        memcpy(rs_src, ip + 12, 4);
        rs_id = get16(ip + 4);
        rs_proto = ip[9];
        rs_total = 0;
        rs_time = ticks();
        rs_active = 1;
        memcpy(rs_buf, ip, IP_HDR);
    }
    if ((long)off + n > RS_MAX || (mf && (n & 7))) {
        rs_active = 0;          /* too big for the buffer, or a malformed middle fragment */
        return;
    }
    memcpy(rs_buf + IP_HDR + off, ip + hl, n);
    for (b = off / 8; b < (off + n + 7) / 8; b++)
        rs_map[b >> 3] |= (u8)(1 << (b & 7));
    if (!mf)
        rs_total = off + n;
    if (!rs_total)
        return;
    last = (rs_total + 7) / 8;
    for (b = 0; b < last; b++)
        if (!(rs_map[b >> 3] & (1 << (b & 7))))
            return;
    rs_active = 0;
    rs_buf[0] = 0x45;
    put16(rs_buf + 2, IP_HDR + rs_total);
    put16(rs_buf + 6, 0);
    put16(rs_buf + 10, 0);
    put16(rs_buf + 10, cksum(rs_buf, IP_HDR, 0));
    ip_in(src_mac, rs_buf, IP_HDR + rs_total);
}

static void ip_in(const u8 *src_mac, const u8 *ip, u16 len)
{
    u16 hl, total;
    if (len < IP_HDR || (ip[0] >> 4) != 4)
        return;
    hl = (ip[0] & 0x0F) * 4;
    total = get16(ip + 2);
    if (hl < IP_HDR || total > len || total < hl)
        return;
    if (cksum(ip, hl, 0) != 0)
        return;
    if ((get16(ip + 6) & 0x3FFF) != 0) {
        if (memcmp(ip + 16, my_ip, 4) == 0 || my_ip[0] == 0)
            reassemble(src_mac, ip, hl, total);
        return;
    }
    if (memcmp(ip + 16, my_ip, 4) != 0 && ip[16] != 255 && my_ip[0] != 0)
        return;
    if (ip[9] == IP_ICMP)
        icmp_in(src_mac, ip, hl, total);
    else if (ip[9] == IP_TCP && my_ip[0] != 0)
        tcp_in(src_mac, ip, hl, total);
    else if (ip[9] == IP_UDP && udp_cb && total - hl >= UDP_HDR) {
        const u8 *u = ip + hl;
        u16 ulen = get16(u + 4);
        if (ulen < UDP_HDR || ulen > total - hl)
            return;
        udp_cb(ip + 12, get16(u), get16(u + 2), u + UDP_HDR, ulen - UDP_HDR);
    }
}

void net_poll(void)
{
    u16 len;
    u8 *f;
    while ((f = pkt_recv(&len)) != 0) {
        if (len >= ETH_HDR) {
            u16 type = get16(f + 12);
            if (type == ETH_ARP)
                arp_in(f + ETH_HDR, len - ETH_HDR);
            else if (type == ETH_IP)
                ip_in(f + 6, f + ETH_HDR, len - ETH_HDR);
        }
        pkt_done();
    }
    tcp_timers();
}
