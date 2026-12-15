/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/* DNS A record lookup over UDP, RFC 1035 */

#include <string.h>
#include "net.h"

static u8 frame[ETH_FRAME + 4];
static u16 qid, qport;
static int done;                /* 0 waiting, 1 found, -1 failed */
static u8 answer[4];

static u16 get16(const u8 *p) { return ((u16)p[0] << 8) | p[1]; }

/* returns the offset after a (possibly compressed) name, or 0 */
static u16 skip_name(const u8 *m, u16 len, u16 off)
{
    while (off < len) {
        u8 c = m[off];
        if (c == 0)
            return off + 1;
        if ((c & 0xC0) == 0xC0)
            return off + 2 <= len ? off + 2 : 0;
        if (c & 0xC0)
            return 0;
        off += 1 + c;
    }
    return 0;
}

static void on_udp(const u8 *src_ip, u16 sport, u16 dport, const u8 *m, u16 len)
{
    u16 qd, an, off, i;

    if (sport != 53 || dport != qport || memcmp(src_ip, dns_ip, 4) != 0)
        return;
    if (len < 12 || get16(m) != qid || !(m[2] & 0x80))
        return;
    if ((m[3] & 0x0F) != 0) {
        done = -1;              /* RCODE: NXDOMAIN, SERVFAIL, ... */
        return;
    }
    qd = get16(m + 4);
    an = get16(m + 6);
    off = 12;
    for (i = 0; i < qd; i++) {
        off = skip_name(m, len, off);
        if (off == 0 || off + 4 > len)
            goto bad;
        off += 4;
    }
    for (i = 0; i < an; i++) {
        u16 type, rdlen;
        off = skip_name(m, len, off);
        if (off == 0 || off + 10 > len)
            goto bad;
        type = get16(m + off);
        rdlen = get16(m + off + 8);
        off += 10;
        if (off + rdlen > len)
            goto bad;
        if (type == 1 && get16(m + off - 8) == 1 && rdlen == 4) {
            memcpy(answer, m + off, 4);
            done = 1;
            return;
        }
        off += rdlen;           /* CNAME and others: the A record follows */
    }
bad:
    done = -1;
}

static u16 build_query(const char *name)
{
    u8 *d = frame + UDP_DATA;
    u8 *o = d + 12;
    const char *p = name;

    memset(d, 0, 12);
    d[0] = (u8)(qid >> 8);
    d[1] = (u8)qid;
    d[2] = 0x01;                /* RD */
    d[5] = 1;                   /* QDCOUNT */
    while (*p) {
        const char *dot = strchr(p, '.');
        u16 n = dot ? (u16)(dot - p) : (u16)strlen(p);
        if (n == 0 || n > 63 || (o - d) + n + 6 > 255)
            return 0;
        *o++ = (u8)n;
        memcpy(o, p, n);
        o += n;
        p += n;
        if (*p == '.')
            p++;
    }
    *o++ = 0;
    *o++ = 0; *o++ = 1;         /* QTYPE A */
    *o++ = 0; *o++ = 1;         /* QCLASS IN */
    return (u16)(o - d);
}

int dns_resolve(const char *name, u8 *ip)
{
    u8 mac[6];
    int tries;

    if (parse_ip(name, ip) == 0)
        return 0;
    if (dns_ip[0] == 0 || arp_resolve(dns_ip, mac) < 0)
        return -2;

    udp_listen(on_udp);
    for (tries = 0; tries < 3; tries++) {
        u16 n;
        u32 start;
        qid = (u16)(ticks() * 2654435761ul >> 16);
        qport = 1024 + (u16)(ticks() & 0x3FFF);
        n = build_query(name);
        if (n == 0)
            break;
        done = 0;
        udp_send(mac, dns_ip, qport, 53, frame, n);
        start = ticks();
        while (!done && ticks() - start < 2u * TICKS_PER_SEC)
            net_poll();
        if (done)
            break;
    }
    udp_listen(0);
    if (done == 1) {
        memcpy(ip, answer, 4);
        return 0;
    }
    return -1;
}
