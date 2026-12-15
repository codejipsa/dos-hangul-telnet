/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/* DHCP client, RFC 2131 / RFC 2132 (DISCOVER, OFFER, REQUEST, ACK) */

#include <stdio.h>
#include <string.h>
#include "net.h"

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68
#define DHCP_FIXED       236
#define DHCP_MAGIC       0x63825363ul

#define DISCOVER 1
#define OFFER    2
#define REQUEST  3
#define ACK      5
#define NAK      6

static u8 frame[ETH_FRAME + 4];
static u32 xid;
static int want;                /* message type being waited for */
static int got;                 /* message type received, 0 while waiting */
static u8 offer_ip[4];
static u8 server_id[4];
static u8 o_mask[4], o_router[4], o_dns[4];
static u32 lease;

static const u8 zero_ip[4]  = { 0, 0, 0, 0 };
static const u8 bcast_ip[4] = { 255, 255, 255, 255 };

static u32 get32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static void on_udp(const u8 *src_ip, u16 sport, u16 dport, const u8 *d, u16 len)
{
    const u8 *o, *end;
    int type = 0;

    (void)src_ip;
    if (sport != DHCP_SERVER_PORT || dport != DHCP_CLIENT_PORT)
        return;
    if (len < DHCP_FIXED + 4 || d[0] != 2 || get32(d + 4) != xid)
        return;
    if (memcmp(d + 28, my_mac, 6) != 0 || get32(d + DHCP_FIXED) != DHCP_MAGIC)
        return;

    memset(o_mask, 0, 4);
    memset(o_router, 0, 4);
    memset(o_dns, 0, 4);
    o = d + DHCP_FIXED + 4;
    end = d + len;
    while (o < end && *o != 255) {
        u8 code = o[0], l;
        if (code == 0) {
            o++;
            continue;
        }
        if (o + 2 > end || o + 2 + o[1] > end)
            break;
        l = o[1];
        switch (code) {
        case 53: if (l >= 1) type = o[2]; break;
        case 54: if (l >= 4) memcpy(server_id, o + 2, 4); break;
        case 1:  if (l >= 4) memcpy(o_mask, o + 2, 4); break;
        case 3:  if (l >= 4) memcpy(o_router, o + 2, 4); break;
        case 6:  if (l >= 4) memcpy(o_dns, o + 2, 4); break;
        case 51: if (l >= 4) lease = get32(o + 2); break;
        }
        o += 2 + l;
    }
    if (type == NAK) {
        got = NAK;
        return;
    }
    if (type != want)
        return;
    memcpy(offer_ip, d + 16, 4);
    got = type;
}

static void send_msg(int type)
{
    u8 *d = frame + UDP_DATA;
    u8 *o;

    memset(d, 0, DHCP_FIXED);
    d[0] = 1;                   /* BOOTREQUEST */
    d[1] = 1;                   /* Ethernet */
    d[2] = 6;
    d[4] = (u8)(xid >> 24);
    d[5] = (u8)(xid >> 16);
    d[6] = (u8)(xid >> 8);
    d[7] = (u8)xid;
    d[10] = 0x80;               /* broadcast flag: no unicast reply before we own an address */
    memcpy(d + 28, my_mac, 6);
    o = d + DHCP_FIXED;
    *o++ = 0x63; *o++ = 0x82; *o++ = 0x53; *o++ = 0x63;
    *o++ = 53; *o++ = 1; *o++ = (u8)type;
    *o++ = 61; *o++ = 7; *o++ = 1;
    memcpy(o, my_mac, 6); o += 6;
    if (type == REQUEST) {
        *o++ = 50; *o++ = 4; memcpy(o, offer_ip, 4); o += 4;
        *o++ = 54; *o++ = 4; memcpy(o, server_id, 4); o += 4;
    }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;
    *o++ = 255;
    udp_send(bcast_mac, bcast_ip, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, frame, (u16)(o - d));
}

/* send, then poll up to secs seconds for the wanted reply */
static int exchange(int type, int reply, int secs)
{
    u32 start;
    want = reply;
    got = 0;
    send_msg(type);
    start = ticks();
    while (ticks() - start < (u32)secs * TICKS_PER_SEC) {
        net_poll();
        if (got)
            return got;
    }
    return 0;
}

int dhcp_run(int verbose)
{
    int tries, r;

    memcpy(my_ip, zero_ip, 4);
    xid = ((u32)my_mac[2] << 24 | (u32)my_mac[3] << 16 | (u32)my_mac[4] << 8 | my_mac[5]) ^ ticks();
    udp_listen(on_udp);

    for (tries = 0; tries < 4; tries++) {
        if (verbose)
            printf("DHCP: DISCOVER\n");
        if (exchange(DISCOVER, OFFER, 2 << tries) != OFFER)
            continue;
        if (verbose)
            printf("DHCP: OFFER %u.%u.%u.%u from %u.%u.%u.%u\n",
                   offer_ip[0], offer_ip[1], offer_ip[2], offer_ip[3],
                   server_id[0], server_id[1], server_id[2], server_id[3]);
        if (verbose)
            printf("DHCP: REQUEST\n");
        r = exchange(REQUEST, ACK, 4);
        if (r == ACK) {
            memcpy(my_ip, offer_ip, 4);
            memcpy(netmask, o_mask, 4);
            memcpy(gateway, o_router, 4);
            memcpy(dns_ip, o_dns, 4);
            udp_listen(0);
            return 0;
        }
        if (verbose)
            printf("DHCP: %s\n", r == NAK ? "NAK" : "no ACK");
    }
    udp_listen(0);
    return -1;
}

u32 dhcp_lease(void) { return lease; }
