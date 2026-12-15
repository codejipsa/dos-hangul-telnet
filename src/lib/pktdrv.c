/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/* client side of the FTP Software Packet Driver Specification 1.09 */

#include <dos.h>
#include <string.h>
#include "net.h"

#define NSLOT  8
#define SLOTSZ 1536

#pragma aux rx_upcall "*"
#pragma aux rx_state  "*"
#pragma aux rx_len    "*"
#pragma aux rx_buf    "*"

extern void __far rx_upcall(void);
extern volatile u8 rx_state[NSLOT];
extern volatile u16 rx_len[NSLOT];
extern u8 rx_buf[NSLOT * SLOTSZ];

static int vec = 0;
static int h_ip = -1, h_arp = -1;
static u16 rx_get = 0;
static char drv_name[32];
static u8 type_ip[2]  = { 0x08, 0x00 };
static u8 type_arp[2] = { 0x08, 0x06 };

static int find_driver(void)
{
    int v;
    for (v = 0x60; v <= 0x80; v++) {
        u8 __far *p = (u8 __far *)_dos_getvect(v);
        if (p != 0 && _fmemcmp(p + 3, "PKT DRVR", 8) == 0)
            return v;
    }
    return 0;
}

static int access_type(u8 *type, u16 typelen)
{
    union REGS r;
    struct SREGS s;
    void (__far *up)(void) = rx_upcall;

    segread(&s);
    r.h.ah = 2;             /* access_type */
    r.h.al = 1;             /* class 1: DIX Ethernet */
    r.x.bx = 0xFFFF;        /* any interface type */
    r.h.dl = 0;
    r.x.si = (u16)type;
    r.x.cx = typelen;
    s.es = FP_SEG(up);
    r.x.di = FP_OFF(up);
    int86x(vec, &r, &r, &s);
    if (r.x.cflag)
        return -1;
    return r.x.ax;
}

static void release_type(int h)
{
    union REGS r;
    if (h < 0)
        return;
    r.h.ah = 3;
    r.x.bx = h;
    int86(vec, &r, &r);
}

static void read_info(void)
{
    union REGS r;
    struct SREGS s;
    u8 __far *p;
    int i;

    segread(&s);
    r.h.ah = 1;
    r.h.al = 255;
    r.x.bx = h_ip;
    int86x(vec, &r, &r, &s);
    drv_name[0] = 0;
    if (r.x.cflag)
        return;
    p = (u8 __far *)MK_FP(s.ds, r.x.si);
    for (i = 0; i < (int)sizeof(drv_name) - 1 && p[i]; i++)
        drv_name[i] = p[i];
    drv_name[i] = 0;
}

static int get_address(void)
{
    union REGS r;
    struct SREGS s;

    segread(&s);
    s.es = s.ds;
    r.h.ah = 6;
    r.x.bx = h_ip;
    r.x.di = (u16)my_mac;
    r.x.cx = 6;
    int86x(vec, &r, &r, &s);
    return r.x.cflag ? -1 : 0;
}

/* all != 0 takes every frame type with one handle (typelen 0), for packet capture */
int pkt_open_ex(int all)
{
    vec = find_driver();
    if (vec == 0)
        return -1;
    if (all) {
        h_ip = access_type(type_ip, 0);
        h_arp = -1;
        if (h_ip < 0) {
            pkt_close();
            return -2;
        }
    } else {
        h_ip = access_type(type_ip, 2);
        h_arp = access_type(type_arp, 2);
        if (h_ip < 0 || h_arp < 0) {
            pkt_close();
            return -2;
        }
    }
    read_info();
    if (get_address() < 0) {
        pkt_close();
        return -3;
    }
    return 0;
}

int pkt_open(void) { return pkt_open_ex(0); }

int pkt_find(int from)
{
    int v;
    for (v = from; v <= 0x80; v++) {
        u8 __far *p = (u8 __far *)_dos_getvect(v);
        if (p != 0 && _fmemcmp(p + 3, "PKT DRVR", 8) == 0)
            return v;
    }
    return 0;
}

/* extended driver functions; drivers without them return an error */
int pkt_set_mode(int mode)
{
    union REGS r;
    r.h.ah = 20;
    r.x.bx = h_ip;
    r.x.cx = mode;
    int86(vec, &r, &r);
    return r.x.cflag ? -1 : 0;
}

int pkt_stats(u32 *st)
{
    union REGS r;
    struct SREGS s;
    u32 __far *p;
    int i;
    segread(&s);
    r.h.ah = 24;
    r.x.bx = h_ip;
    int86x(vec, &r, &r, &s);
    if (r.x.cflag)
        return -1;
    p = (u32 __far *)MK_FP(s.ds, r.x.si);
    for (i = 0; i < 7; i++)
        st[i] = p[i];
    return 0;
}

int pkt_info(int v, char *name, int max, int *cls, int *type, int *func)
{
    union REGS r;
    struct SREGS s;
    u8 __far *p;
    int i;
    segread(&s);
    r.h.ah = 1;
    r.h.al = 255;
    r.x.bx = 0;
    int86x(v, &r, &r, &s);
    if (r.x.cflag)
        return -1;
    *cls = r.h.ch;
    *type = r.x.dx;
    *func = r.h.al;
    p = (u8 __far *)MK_FP(s.ds, r.x.si);
    for (i = 0; i < max - 1 && p[i]; i++)
        name[i] = p[i];
    name[i] = 0;
    return 0;
}

void pkt_close(void)
{
    if (vec == 0)
        return;
    release_type(h_ip);
    release_type(h_arp);
    h_ip = h_arp = -1;
    vec = 0;
}

const char *pkt_name(void)  { return drv_name; }
int pkt_vector(void)        { return vec; }

int pkt_send(u8 *frame, u16 len)
{
    union REGS r;
    struct SREGS s;

    /* Ethernet minimum frame is 60 bytes without FCS */
    if (len < 60) {
        memset(frame + len, 0, 60 - len);
        len = 60;
    }
    segread(&s);
    r.h.ah = 4;
    r.x.si = (u16)frame;
    r.x.cx = len;
    int86x(vec, &r, &r, &s);
    return r.x.cflag ? -1 : 0;
}

u8 *pkt_recv(u16 *len)
{
    if (rx_state[rx_get] != 2)
        return 0;
    *len = rx_len[rx_get];
    return rx_buf + rx_get * SLOTSZ;
}

void pkt_done(void)
{
    rx_state[rx_get] = 0;
    rx_get = (rx_get + 1) & (NSLOT - 1);
}
