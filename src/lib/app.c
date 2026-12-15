/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <signal.h>
#include <bios.h>
#include <string.h>
#include "app.h"

volatile int app_break = 0;

static void on_break(int sig)
{
    app_break = 1;
    signal(sig, on_break);
}

/* the driver keeps calling our upcall until the handles are released */
static void net_down(void)
{
    tcp_shutdown_all();
    pkt_close();
}

void msg(const char *fmt, ...)
{
    va_list ap;
    const char *log = getenv("CODETCP_LOG");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (log && *log) {
        FILE *f = fopen(log, "a");
        if (f) {
            va_start(ap, fmt);
            vfprintf(f, fmt, ap);
            va_end(ap);
            fclose(f);
        }
    }
}

const char *tcp_err_text(int e)
{
    switch (e) {
    case TCP_ERR_REFUSED: return "connection refused";
    case TCP_ERR_RESET:   return "connection reset";
    case TCP_ERR_TIMEOUT: return "timed out";
    }
    return "closed";
}

void ip_str(char *buf, const u8 *ip)
{
    sprintf(buf, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

int app_net(int need_ip)
{
    int r = pkt_open();
    if (r == -1)
        msg("No packet driver found (INT 60h-80h).\n");
    else if (r == -2)
        msg("Packet driver refused access_type.\n");
    else if (r == -3)
        msg("Packet driver did not return a MAC address.\n");
    if (r < 0)
        return -1;
    atexit(net_down);
    signal(SIGINT, on_break);
    signal(SIGBREAK, on_break);
    if (!need_ip)
        return 0;
    if (cfg_load() == 0)
        return 0;
    if (dhcp_run(0) < 0) {
        msg("No address: DHCP failed.\n");
        return -1;
    }
    cfg_save();
    return 0;
}

int app_connect(const char *host, u16 port, u8 *ip_out)
{
    u8 ip[4];
    char a[16];
    int s, st;
    u32 start;

    if (dns_resolve(host, ip) < 0) {
        msg("Cannot resolve %s\n", host);
        return -1;
    }
    if (ip_out)
        memcpy(ip_out, ip, 4);
    s = tcp_connect(ip, port);
    if (s < 0) {
        msg("Cannot connect: %s\n", s == -1 ? "no ARP reply" : "no free socket");
        return -1;
    }
    start = ticks();
    while ((st = tcp_state(s)) == TCP_SYN_SENT && !app_break &&
           ticks() - start < 20u * TICKS_PER_SEC)
        net_poll();
    if (st != TCP_ESTABLISHED) {
        ip_str(a, ip);
        msg("Connect to %s:%u failed: %s\n", a, port,
            st == TCP_SYN_SENT ? "timed out" : tcp_err_text(tcp_error(s)));
        tcp_abort(s);
        return -1;
    }
    return s;
}

int app_wait_closed(int s, int secs)
{
    u32 t0 = ticks();
    while (tcp_state(s) != TCP_CLOSED && tcp_state(s) != TCP_TIME_WAIT &&
           ticks() - t0 < (u32)secs * TICKS_PER_SEC)
        net_poll();
    return tcp_state(s) == TCP_CLOSED || tcp_state(s) == TCP_TIME_WAIT ? 0 : -1;
}

int key_ready(void) { return _bios_keybrd(_KEYBRD_READY) != 0; }
int key_read(void)  { return _bios_keybrd(_KEYBRD_READ); }
