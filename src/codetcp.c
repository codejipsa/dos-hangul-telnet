/*
   Copyright 2026 코드집사 (codejipsa)
   https://github.com/codejipsa/dos-hangul-telnet
   SPDX-License-Identifier: Apache-2.0
*/

/* CODETCP - driver check, DHCP, DNS lookup, ping */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"

static void ip_print(const char *label, const u8 *a)
{
    printf("%-9s %u.%u.%u.%u\n", label, a[0], a[1], a[2], a[3]);
}

static void mac_print(void)
{
    printf("%-9s %02X:%02X:%02X:%02X:%02X:%02X\n", "MAC",
           my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5]);
}

static int usage(void)
{
    printf("CODETCP " CODETCP_VERSION " - small TCP/IP for DOS\n" APP_CREDIT "\n\n"
           "  CODETCP INFO              packet driver and MAC address\n"
           "  CODETCP DHCP              get an address, save it to CODETCP.CFG\n"
           "  CODETCP DNS name          look up an IPv4 address\n"
           "  CODETCP PING host [count] send ICMP echo requests\n\n"
           "Set CODETCP=path to keep the config file elsewhere,\n"
           "CODETCP_LOG=file to append messages to a file.\n");
    return 1;
}

static u8 ping_from[4];
static u16 ping_id, ping_seq;
static int ping_got;
static u8 ping_ttl;
static u8 frame[ETH_FRAME + 4];

static void on_echo(const u8 *src, u16 id, u16 seq, u8 ttl)
{
    if (id != ping_id || seq != ping_seq || memcmp(src, ping_from, 4) != 0)
        return;
    ping_ttl = ttl;
    ping_got = 1;
}

static int do_ping(const char *host, int count)
{
    u8 ip[4], mac[6];
    int i, ok = 0;

    if (dns_resolve(host, ip) < 0) {
        printf("Cannot resolve %s\n", host);
        return 1;
    }
    if (arp_resolve(ip, mac) < 0) {
        printf("No ARP reply for the next hop.\n");
        return 1;
    }
    memcpy(ping_from, ip, 4);
    ping_id = (u16)ticks();
    icmp_listen(on_echo);
    printf("PING %s (%u.%u.%u.%u)\n", host, ip[0], ip[1], ip[2], ip[3]);
    for (i = 1; i <= count && !app_break; i++) {
        u8 *ic = frame + ETH_HDR + IP_HDR;
        u16 n = 8 + 32, k;
        u32 start, dt;

        ping_seq = (u16)i;
        ping_got = 0;
        ic[0] = 8;
        ic[1] = 0;
        ic[2] = ic[3] = 0;
        ic[4] = (u8)(ping_id >> 8); ic[5] = (u8)ping_id;
        ic[6] = (u8)(ping_seq >> 8); ic[7] = (u8)ping_seq;
        for (k = 8; k < n; k++)
            ic[k] = (u8)('a' + (k - 8) % 23);
        k = cksum(ic, n, 0);
        ic[2] = (u8)(k >> 8);
        ic[3] = (u8)k;
        start = ticks();
        ip_send(mac, ip, IP_ICMP, frame, n);
        while (!ping_got && !app_break && ticks() - start < 2u * TICKS_PER_SEC)
            net_poll();
        dt = (ticks() - start) * 55;
        if (ping_got) {
            ok++;
            /* timer resolution is one BIOS tick (55 ms) */
            if (dt == 0)
                printf("Reply from %u.%u.%u.%u: seq=%d time<55 ms ttl=%u\n",
                       ip[0], ip[1], ip[2], ip[3], i, ping_ttl);
            else
                printf("Reply from %u.%u.%u.%u: seq=%d time=%lu ms ttl=%u\n",
                       ip[0], ip[1], ip[2], ip[3], i, dt, ping_ttl);
            while (!app_break && ticks() - start < TICKS_PER_SEC)
                net_poll();
        } else if (!app_break) {
            printf("Timeout: seq=%d\n", i);
        }
    }
    icmp_listen(0);
    printf("%d sent, %d received\n", i - 1, ok);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return usage();

    if (stricmp(argv[1], "INFO") == 0) {
        if (app_net(0) < 0)
            return 2;
        printf("%-9s INT %02Xh %s\n", "Driver", pkt_vector(), pkt_name());
        mac_print();
        return 0;
    }

    if (stricmp(argv[1], "DHCP") == 0) {
        if (app_net(0) < 0)
            return 2;
        mac_print();
        if (dhcp_run(1) < 0) {
            printf("DHCP failed.\n");
            return 1;
        }
        ip_print("IP", my_ip);
        ip_print("Netmask", netmask);
        ip_print("Gateway", gateway);
        ip_print("DNS", dns_ip);
        printf("%-9s %lu s\n", "Lease", dhcp_lease());
        if (cfg_save() < 0)
            printf("Cannot write %s\n", cfg_path());
        return 0;
    }

    if (stricmp(argv[1], "DNS") == 0 && argc >= 3) {
        u8 ip[4];
        int r;
        if (app_net(1) < 0)
            return 2;
        r = dns_resolve(argv[2], ip);
        if (r == -2) {
            printf("No DNS server reachable.\n");
            return 1;
        }
        if (r < 0) {
            printf("%s: not found\n", argv[2]);
            return 1;
        }
        printf("%s %u.%u.%u.%u\n", argv[2], ip[0], ip[1], ip[2], ip[3]);
        return 0;
    }

    if (stricmp(argv[1], "PING") == 0 && argc >= 3) {
        int count = argc >= 4 ? atoi(argv[3]) : 4;
        if (count < 1)
            count = 1;
        if (app_net(1) < 0)
            return 2;
        return do_ping(argv[2], count);
    }

    return usage();
}
