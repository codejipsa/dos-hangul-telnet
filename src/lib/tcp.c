/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/codejipsa-tcp
   SPDX-License-Identifier: Apache-2.0
*/

/*
   TCP, RFC 793 / RFC 1122 / RFC 6298 (subset)
   - fixed socket table, in-order receive only (out-of-order segments are
     dropped and answered with a duplicate ACK)
   - go-back-N retransmission with exponential backoff
   - tx buffer is linear: tx[0] is the first unacknowledged data byte
*/

#include <string.h>
#include "net.h"

#define TCP_HDR    20
#define F_FIN      0x01
#define F_SYN      0x02
#define F_RST      0x04
#define F_PSH      0x08
#define F_ACK      0x10

#define RTO_INIT   18           /* ticks, about 1 s */
#define RTO_MAX    110          /* about 6 s */
#define MAX_RETRY  8
#define TW_TICKS   36           /* TIME_WAIT, shortened to about 2 s */
#define FW2_TICKS  182          /* FIN_WAIT_2 limit, about 10 s (RFC 1122 4.2.2.20 allows one) */

#define SEQ_LT(a, b) ((long)((a) - (b)) < 0)
#define SEQ_LE(a, b) ((long)((a) - (b)) <= 0)

struct tcb {
    u8  state;
    u8  err;
    u8  fin_pending;
    u8  fin_done;
    u8  need_ack;
    u8  retries;
    u16 lport, rport;
    u8  rip[4], rmac[6];
    u32 iss, snd_una, snd_nxt, snd_max;
    u16 snd_wnd, mss;
    u32 rcv_nxt;
    u16 rto;
    u32 timer;                  /* retransmit or TIME_WAIT deadline, 0 = off */
    u16 rx_head, rx_len;
    u16 tx_len;
    u8  rx[TCP_RXSZ];
    u8  tx[TCP_TXSZ];
};

/* the table lives in its own far segment so DGROUP (64 KB) stays free for the programs */
static struct tcb __far tcbs[TCP_SOCKS];
static u8 frame[ETH_FRAME + 4];
static u16 next_port = 0;

static void put16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put32(u8 *p, u32 v) { put16(p, (u16)(v >> 16)); put16(p + 2, (u16)v); }
static u16  get16(const u8 *p)  { return ((u16)p[0] << 8) | p[1]; }
static u32  get32(const u8 *p)  { return ((u32)get16(p) << 16) | get16(p + 2); }

static u32 pseudo(const u8 *src, const u8 *dst, u16 len)
{
    /* add each word to the 32-bit sum on its own; u16 + u16 wraps where int is 16 bits */
    u32 s = 0;
    s += get16(src);
    s += get16(src + 2);
    s += get16(dst);
    s += get16(dst + 2);
    s += IP_TCP;
    s += len;
    return s;
}

static u16 rx_free(struct tcb __far *t) { return TCP_RXSZ - t->rx_len; }

static void segment(struct tcb __far *t, u32 seq, u8 flags, const u8 __far *data, u16 len)
{
    u8 *h = frame + ETH_HDR + IP_HDR;
    u16 hl = TCP_HDR;
    u8 rip[4], rmac[6];

    _fmemcpy(rip, t->rip, 4);
    _fmemcpy(rmac, t->rmac, 6);

    put16(h, t->lport);
    put16(h + 2, t->rport);
    put32(h + 4, seq);
    put32(h + 8, (flags & F_ACK) ? t->rcv_nxt : 0);
    put16(h + 14, rx_free(t));
    put16(h + 16, 0);
    put16(h + 18, 0);
    if (flags & F_SYN) {
        /* MSS option, kind 2 length 4 */
        h[20] = 2; h[21] = 4;
        put16(h + 22, ETH_MTU - IP_HDR - TCP_HDR);
        hl += 4;
    }
    h[12] = (u8)((hl / 4) << 4);
    h[13] = flags;
    if (len)
        _fmemcpy(h + hl, data, len);
    put16(h + 16, cksum(h, hl + len, pseudo(my_ip, rip, hl + len)));
    ip_send(rmac, rip, IP_TCP, frame, hl + len);
    if (flags & F_ACK)
        t->need_ack = 0;
}

static void sent_to(struct tcb __far *t, u32 nxt)
{
    t->snd_nxt = nxt;
    if (SEQ_LT(t->snd_max, nxt))
        t->snd_max = nxt;
}

static void arm(struct tcb __far *t)
{
    if (t->timer == 0)
        t->timer = ticks() + t->rto;
}

static void output(struct tcb __far *t)
{
    u32 base;
    u16 off;
    int sent = 0;

    if (t->state == TCP_SYN_SENT) {
        if (t->snd_nxt == t->snd_una) {
            segment(t, t->iss, F_SYN, 0, 0);
            sent_to(t, t->iss + 1);
        }
        arm(t);
        return;
    }
    if (t->state == TCP_SYN_RCVD) {
        if (t->snd_nxt == t->snd_una) {
            segment(t, t->iss, F_SYN | F_ACK, 0, 0);
            sent_to(t, t->iss + 1);
        }
        arm(t);
        return;
    }
    if (t->state < TCP_ESTABLISHED)
        return;

    base = t->snd_una;
    for (;;) {
        u32 limit = t->snd_una + t->snd_wnd;
        u16 n;
        off = (u16)(t->snd_nxt - base);
        if (off >= t->tx_len)
            break;
        if (!SEQ_LT(t->snd_nxt, limit))
            break;
        n = t->tx_len - off;
        if (n > t->mss)
            n = t->mss;
        if ((u32)n > limit - t->snd_nxt)
            n = (u16)(limit - t->snd_nxt);
        segment(t, t->snd_nxt, F_ACK | (off + n == t->tx_len ? F_PSH : 0), t->tx + off, n);
        sent_to(t, t->snd_nxt + n);
        sent = 1;
    }
    off = (u16)(t->snd_nxt - base);
    if (t->fin_pending && !t->fin_done && off == t->tx_len) {
        segment(t, t->snd_nxt, F_FIN | F_ACK, 0, 0);
        sent_to(t, t->snd_nxt + 1);
        sent = 1;
        if (t->state == TCP_ESTABLISHED)
            t->state = TCP_FIN_WAIT_1;
        else if (t->state == TCP_CLOSE_WAIT)
            t->state = TCP_LAST_ACK;
    }
    if (!sent && t->need_ack)
        segment(t, t->snd_nxt, F_ACK, 0, 0);
    if (t->snd_max != t->snd_una)
        arm(t);
}

static void drop(struct tcb __far *t, u8 err)
{
    t->state = TCP_CLOSED;
    t->err = err;
    t->timer = 0;
    t->tx_len = 0;
}

static void reset_reply(const u8 *src_mac, const u8 *ip, const u8 *h, u16 seglen)
{
    /* RFC 793 reset generation for segments that match no socket */
    static struct tcb __far tmp;   /* a tcb holds its buffers: too big for the stack or DGROUP */
    u8 flags = h[13];
    if (flags & F_RST)
        return;
    _fmemset(&tmp, 0, sizeof(tmp) - TCP_RXSZ - TCP_TXSZ);
    tmp.lport = get16(h + 2);
    tmp.rport = get16(h);
    _fmemcpy(tmp.rip, ip + 12, 4);
    _fmemcpy(tmp.rmac, src_mac, 6);
    tmp.rx_len = TCP_RXSZ;
    if (flags & F_ACK) {
        segment(&tmp, get32(h + 8), F_RST, 0, 0);
    } else {
        tmp.rcv_nxt = get32(h + 4) + seglen + ((flags & F_SYN) ? 1 : 0) + ((flags & F_FIN) ? 1 : 0);
        segment(&tmp, 0, F_RST | F_ACK, 0, 0);
    }
}

static void parse_mss(struct tcb __far *t, const u8 *h, u16 hl)
{
    u16 i = TCP_HDR;
    t->mss = 536;
    while (i < hl) {
        u8 k = h[i];
        if (k == 0)
            break;
        if (k == 1) {
            i++;
            continue;
        }
        if (i + 1 >= hl || h[i + 1] < 2 || i + h[i + 1] > hl)
            break;
        if (k == 2 && h[i + 1] == 4)
            t->mss = get16(h + i + 2);
        i += h[i + 1];
    }
    if (t->mss > ETH_MTU - IP_HDR - TCP_HDR)
        t->mss = ETH_MTU - IP_HDR - TCP_HDR;
    if (t->mss < 64)
        t->mss = 64;
}

static void ack_in(struct tcb __far *t, u32 ack, u16 win)
{
    u32 acked;
    u16 d;
    int fin_acked = 0;

    if (SEQ_LT(t->snd_una, ack) && SEQ_LE(ack, t->snd_max)) {
        acked = ack - t->snd_una;
        d = acked > t->tx_len ? t->tx_len : (u16)acked;
        if (d) {
            _fmemmove(t->tx, t->tx + d, t->tx_len - d);
            t->tx_len -= d;
        }
        if (acked > d)
            fin_acked = 1;
        t->snd_una = ack;
        if (SEQ_LT(t->snd_nxt, ack))
            t->snd_nxt = ack;   /* an ACK for data sent before a go-back */
        t->retries = 0;
        t->rto = RTO_INIT;
        t->timer = 0;
        if (t->snd_max != t->snd_una)
            arm(t);
    }
    if (SEQ_LE(ack, t->snd_max))
        t->snd_wnd = win;

    if (fin_acked) {
        t->fin_done = 1;
        if (t->state == TCP_FIN_WAIT_1) {
            t->state = TCP_FIN_WAIT_2;
            t->timer = ticks() + FW2_TICKS;
        }
        else if (t->state == TCP_CLOSING) {
            t->state = TCP_TIME_WAIT;
            t->timer = ticks() + TW_TICKS;
        } else if (t->state == TCP_LAST_ACK)
            drop(t, 0);
    }
}

void tcp_in(const u8 *src_mac, const u8 *ip, u16 hl_ip, u16 total)
{
    const u8 *h = ip + hl_ip;
    u16 n = total - hl_ip, hl, dlen, i;
    u32 seq, ack;
    u8 flags;
    struct tcb __far *t = 0, __far *lis = 0;

    if (n < TCP_HDR || cksum(h, n, pseudo(ip + 12, ip + 16, n)) != 0)
        return;
    hl = (h[12] >> 4) * 4;
    if (hl < TCP_HDR || hl > n)
        return;
    dlen = n - hl;
    flags = h[13];
    seq = get32(h + 4);
    ack = get32(h + 8);

    for (i = 0; i < TCP_SOCKS; i++) {
        struct tcb __far *c = &tcbs[i];
        if (c->state == TCP_CLOSED || c->lport != get16(h + 2))
            continue;
        if (c->state == TCP_LISTEN) {
            lis = c;
            continue;
        }
        if (c->rport == get16(h) && _fmemcmp(c->rip, ip + 12, 4) == 0) {
            t = c;
            break;
        }
    }
    if (!t && lis && (flags & (F_SYN | F_ACK | F_RST)) == F_SYN) {
        t = lis;
        t->rport = get16(h);
        _fmemcpy(t->rip, ip + 12, 4);
        _fmemcpy(t->rmac, src_mac, 6);
        parse_mss(t, h, hl);
        t->rcv_nxt = seq + 1;
        t->iss = ticks() * 64000ul;
        t->snd_una = t->snd_nxt = t->snd_max = t->iss;
        t->snd_wnd = get16(h + 14);
        t->state = TCP_SYN_RCVD;
        output(t);
        return;
    }
    if (!t) {
        /* a SYN for a port that is served but has no free listener is dropped,
           not reset, so the client retries (a full backlog behaves the same way) */
        if ((flags & (F_SYN | F_ACK | F_RST)) == F_SYN) {
            for (i = 0; i < TCP_SOCKS; i++)
                if (tcbs[i].state != TCP_CLOSED && tcbs[i].lport == get16(h + 2))
                    return;
        }
        reset_reply(src_mac, ip, h, dlen);
        return;
    }

    if (t->state == TCP_SYN_SENT) {
        if ((flags & F_ACK) && ack != t->iss + 1) {
            if (!(flags & F_RST))
                reset_reply(src_mac, ip, h, dlen);
            return;
        }
        if (flags & F_RST) {
            if (flags & F_ACK)
                drop(t, TCP_ERR_REFUSED);
            return;
        }
        if ((flags & F_SYN) && (flags & F_ACK)) {
            parse_mss(t, h, hl);
            t->rcv_nxt = seq + 1;
            t->snd_una = ack;
            t->snd_wnd = get16(h + 14);
            t->state = TCP_ESTABLISHED;
            t->timer = 0;
            t->retries = 0;
            t->rto = RTO_INIT;
            t->need_ack = 1;
            output(t);
        }
        return;
    }

    /* acceptability test, trimming already received bytes */
    if (SEQ_LT(seq, t->rcv_nxt)) {
        u32 dup = t->rcv_nxt - seq;
        if (flags & F_SYN) {
            dup--;
            seq++;
            flags &= ~F_SYN;
        }
        if (dup >= dlen) {
            if (!(flags & F_RST)) {
                if (!(dup == dlen && (flags & F_FIN))) {
                    t->need_ack = 1;
                    output(t);
                    return;
                }
            }
            dup = dlen;
        }
        seq += dup;
        dlen -= (u16)dup;
        hl += (u16)dup;         /* data now starts dup bytes later */
    } else if (seq != t->rcv_nxt) {
        if (!(flags & F_RST)) {
            t->need_ack = 1;
            output(t);
        }
        return;
    }

    if (flags & F_RST) {
        drop(t, TCP_ERR_RESET);
        return;
    }
    if (flags & F_SYN) {
        segment(t, t->snd_nxt, F_RST, 0, 0);
        drop(t, TCP_ERR_RESET);
        return;
    }
    if (!(flags & F_ACK))
        return;

    if (t->state == TCP_SYN_RCVD) {
        if (ack != t->iss + 1) {
            reset_reply(src_mac, ip, ip + hl_ip, 0);
            return;
        }
        t->snd_una = ack;
        t->state = TCP_ESTABLISHED;
        t->timer = 0;
        t->retries = 0;
        t->rto = RTO_INIT;
    }
    ack_in(t, ack, get16(ip + hl_ip + 14));
    if (t->state == TCP_CLOSED)
        return;

    if (dlen && (t->state == TCP_ESTABLISHED || t->state == TCP_FIN_WAIT_1 || t->state == TCP_FIN_WAIT_2)) {
        const u8 *d = ip + hl_ip + hl;
        u16 room = rx_free(t), take = dlen < room ? dlen : room, k;
        u16 pos = (t->rx_head + t->rx_len) % TCP_RXSZ;
        for (k = 0; k < take; k++) {
            t->rx[pos] = d[k];
            if (++pos == TCP_RXSZ)
                pos = 0;
        }
        t->rx_len += take;
        t->rcv_nxt += take;
        t->need_ack = 1;
        if (t->state == TCP_FIN_WAIT_2)
            t->timer = ticks() + FW2_TICKS;     /* half-closed and still receiving */
        if (take < dlen)
            flags &= ~F_FIN;    /* the FIN comes after bytes we dropped */
    }

    if ((flags & F_FIN) && t->state >= TCP_ESTABLISHED) {
        t->rcv_nxt++;
        t->need_ack = 1;
        switch (t->state) {
        case TCP_ESTABLISHED:
            t->state = TCP_CLOSE_WAIT;
            break;
        case TCP_FIN_WAIT_1:
            t->state = TCP_CLOSING;
            break;
        case TCP_FIN_WAIT_2:
            t->state = TCP_TIME_WAIT;
            t->timer = ticks() + TW_TICKS;
            break;
        }
    }
    output(t);
}

void tcp_timers(void)
{
    u32 now = ticks();
    int i;
    for (i = 0; i < TCP_SOCKS; i++) {
        struct tcb __far *t = &tcbs[i];
        if (t->state == TCP_CLOSED || t->state == TCP_LISTEN || t->timer == 0)
            continue;
        if (SEQ_LT(now, t->timer))
            continue;
        if (t->state == TCP_TIME_WAIT || t->state == TCP_FIN_WAIT_2) {
            drop(t, 0);
            continue;
        }
        if (++t->retries > MAX_RETRY) {
            drop(t, TCP_ERR_TIMEOUT);
            continue;
        }
        t->rto = t->rto * 2 > RTO_MAX ? RTO_MAX : t->rto * 2;
        t->timer = 0;
        /* go back to the first unacknowledged byte; a zero window gets a 1 byte probe */
        t->snd_nxt = t->snd_una;
        if (t->state >= TCP_ESTABLISHED && t->snd_wnd == 0 && t->tx_len) {
            segment(t, t->snd_nxt, F_ACK, t->tx, 1);
            sent_to(t, t->snd_nxt + 1);
            arm(t);
            continue;
        }
        output(t);
    }
}

static struct tcb __far *slot(void)
{
    int i, tw = -1, fw = -1;
    for (i = 0; i < TCP_SOCKS; i++) {
        if (tcbs[i].state == TCP_TIME_WAIT && (tw < 0 || SEQ_LT(tcbs[i].timer, tcbs[tw].timer)))
            tw = i;
        if (tcbs[i].state == TCP_FIN_WAIT_2 && (fw < 0 || SEQ_LT(tcbs[i].timer, tcbs[fw].timer)))
            fw = i;
        if (tcbs[i].state == TCP_CLOSED)
            break;
    }
    /* with no closed slot, reuse TIME_WAIT, then FIN_WAIT_2 (all our data is acknowledged) */
    if (i == TCP_SOCKS) {
        if (tw >= 0)
            i = tw;
        else if (fw >= 0)
            i = fw;
        else
            return 0;
    }
    _fmemset(&tcbs[i], 0, sizeof(tcbs[i]) - TCP_RXSZ - TCP_TXSZ);
    tcbs[i].rto = RTO_INIT;
    tcbs[i].mss = 536;
    return &tcbs[i];
}

int tcp_connect(const u8 *ip, u16 port)
{
    struct tcb __far *t;
    u8 mac[6];
    if (arp_resolve(ip, mac) < 0)
        return -1;
    t = slot();
    if (!t)
        return -2;
    if (next_port == 0)
        next_port = 1024 + (u16)(ticks() % 30000u);
    t->lport = next_port++;
    if (next_port < 1024)
        next_port = 1024;
    t->rport = port;
    _fmemcpy(t->rip, ip, 4);
    _fmemcpy(t->rmac, mac, 6);
    t->iss = ticks() * 64000ul;
    t->snd_una = t->snd_nxt = t->snd_max = t->iss;
    t->state = TCP_SYN_SENT;
    output(t);
    return (int)(t - tcbs);
}

int tcp_listen(u16 port)
{
    struct tcb __far *t = slot();
    if (!t)
        return -2;
    t->lport = port;
    t->state = TCP_LISTEN;
    return (int)(t - tcbs);
}

int tcp_read(int s, u8 *buf, u16 max)
{
    struct tcb __far *t = &tcbs[s];
    u16 n = t->rx_len < max ? t->rx_len : max, k;
    u16 before = rx_free(t);
    for (k = 0; k < n; k++) {
        buf[k] = t->rx[t->rx_head];
        if (++t->rx_head == TCP_RXSZ)
            t->rx_head = 0;
    }
    t->rx_len -= n;
    /* window update once at least one MSS has opened up (RFC 1122 4.2.3.3) */
    if (n && before < t->mss && rx_free(t) >= t->mss && t->state >= TCP_ESTABLISHED) {
        t->need_ack = 1;
        output(t);
    }
    return n;
}

int tcp_write(int s, const u8 *buf, u16 len)
{
    struct tcb __far *t = &tcbs[s];
    u16 room;
    if (t->state != TCP_ESTABLISHED && t->state != TCP_CLOSE_WAIT)
        return -1;
    if (t->fin_pending)
        return -1;
    room = TCP_TXSZ - t->tx_len;
    if (len > room)
        len = room;
    _fmemcpy(t->tx + t->tx_len, buf, len);
    t->tx_len += len;
    output(t);
    return len;
}

void tcp_close(int s)
{
    struct tcb __far *t = &tcbs[s];
    switch (t->state) {
    case TCP_LISTEN:
    case TCP_SYN_SENT:
        drop(t, 0);
        break;
    case TCP_SYN_RCVD:
    case TCP_ESTABLISHED:
    case TCP_CLOSE_WAIT:
        t->fin_pending = 1;
        if (t->state == TCP_SYN_RCVD) {
            segment(t, t->snd_nxt, F_RST, 0, 0);
            drop(t, 0);
        } else {
            output(t);
        }
        break;
    }
}

void tcp_abort(int s)
{
    struct tcb __far *t = &tcbs[s];
    if (t->state >= TCP_SYN_RCVD && t->state != TCP_TIME_WAIT)
        segment(t, t->snd_nxt, F_RST | F_ACK, 0, 0);
    drop(t, 0);
}

void tcp_shutdown_all(void)
{
    int i;
    for (i = 0; i < TCP_SOCKS; i++)
        if (tcbs[i].state != TCP_CLOSED)
            tcp_abort(i);
}

int tcp_state(int s)   { return tcbs[s].state; }
int tcp_error(int s)   { return tcbs[s].err; }
int tcp_unsent(int s)  { return tcbs[s].tx_len; }
int tcp_avail(int s)   { return tcbs[s].rx_len; }
int tcp_room(int s)    { return TCP_TXSZ - tcbs[s].tx_len; }
