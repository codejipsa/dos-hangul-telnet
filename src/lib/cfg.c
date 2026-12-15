/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/* CODETCP.CFG keeps the DHCP result so other commands skip DHCP */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"

const char *cfg_path(void)
{
    const char *e = getenv("CODETCP");
    return (e && *e) ? e : "CODETCP.CFG";
}

int parse_ip(const char *s, u8 *ip)
{
    int i;
    for (i = 0; i < 4; i++) {
        unsigned v = 0, digits = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (*s++ - '0');
            if (++digits > 3)
                return -1;
        }
        if (digits == 0 || v > 255)
            return -1;
        ip[i] = (u8)v;
        if (i < 3 && *s++ != '.')
            return -1;
    }
    return *s ? -1 : 0;
}

static int line(FILE *f, const char *key, const u8 *ip)
{
    return fprintf(f, "%s %u.%u.%u.%u\n", key, ip[0], ip[1], ip[2], ip[3]) < 0 ? -1 : 0;
}

int cfg_save(void)
{
    FILE *f = fopen(cfg_path(), "w");
    int r = 0;
    if (!f)
        return -1;
    r |= line(f, "IP", my_ip);
    r |= line(f, "NETMASK", netmask);
    r |= line(f, "GATEWAY", gateway);
    r |= line(f, "DNS", dns_ip);
    if (fclose(f) != 0)
        r = -1;
    return r;
}

int cfg_load(void)
{
    char buf[80], key[16], val[32];
    FILE *f = fopen(cfg_path(), "r");
    int have = 0;
    if (!f)
        return -1;
    while (fgets(buf, sizeof(buf), f)) {
        u8 *dst = 0;
        if (sscanf(buf, "%15s %31s", key, val) != 2)
            continue;
        if (stricmp(key, "IP") == 0) dst = my_ip;
        else if (stricmp(key, "NETMASK") == 0) dst = netmask;
        else if (stricmp(key, "GATEWAY") == 0) dst = gateway;
        else if (stricmp(key, "DNS") == 0) dst = dns_ip;
        if (dst && parse_ip(val, dst) == 0)
            have |= (dst == my_ip) ? 1 : (dst == netmask) ? 2 : 0;
    }
    fclose(f);
    return have == 3 ? 0 : -1;
}
