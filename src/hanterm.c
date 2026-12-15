/*
   Copyright 2026 코드집사 (codejipsa)
   https://github.com/codejipsa/dos-hangul-telnet
   SPDX-License-Identifier: Apache-2.0
*/

/*
   HANTERM - telnet client that shows Korean (EUC-KR) on a VGA card
   Telnet: RFC 854/855, BINARY 856, ECHO 857, SGA 858, TTYPE 1091, NAWS 1073.
   With HANFONT.BIN next to the program and a VGA card, the screen is 80x30 in
   VGA mode 12h drawn by hgfx.c; otherwise, or with HANTEL_TEXT=1, it is 80x25
   text mode. Alt-X quits, Alt-E toggles local echo.
   CTELNET_DUMP=file writes the final screen as text when the program ends.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include <i86.h>
#include "app.h"
#include "hgfx.h"

#define HANTERM_VERSION "0.1.1"

#define COLS 80
#define MAXROWS 30

#define IAC  255
#define DONT 254
#define DO   253
#define WONT 252
#define WILL 251
#define SB   250
#define SE   240

#define OPT_BINARY 0
#define OPT_ECHO   1
#define OPT_SGA    3
#define OPT_TTYPE  24
#define OPT_NAWS   31

static u16 __far *vid;
static int mono;
static int cx, cy, wrap_pending;
static int rows = 25;
static int hg = 0;                  /* Hangul graphics screen active */
static int top = 0, bot = 24;
static int save_x, save_y;
static u8 attr = 0x07, fg = 7, bg = 0, bold = 0, blink = 0, rev = 0;
static int local_echo = 0;
static int sock;

/* ---------- screen ---------- */

static void set_cursor(void)
{
    union REGS r;
    if (hg) {
        hgfx_render(cx < COLS ? cx : COLS - 1, cy);
        return;
    }
    r.h.ah = 2;
    r.h.bh = 0;
    r.h.dh = (u8)cy;
    r.h.dl = (u8)(cx < COLS ? cx : COLS - 1);
    int86(0x10, &r, &r);
}

static void make_attr(void)
{
    u8 f = fg, b = bg;
    if (rev) {
        u8 t = f;
        f = b;
        b = t;
    }
    if (bold)
        f |= 8;
    attr = (u8)((b & 7) << 4 | (f & 15));
    if (blink)
        attr |= 0x80;
    if (mono) {
        /* MDA knows normal, bright, reverse, underline-less only */
        attr = rev ? 0x70 : (bold ? 0x0F : 0x07);
    }
}

static void fill(int x0, int y0, int x1, int y1)
{
    int x, y;
    u16 blank = ((u16)(attr & 0x70) << 8) | ' ';
    if (mono)
        blank = 0x0700 | ' ';
    for (y = y0; y <= y1; y++)
        for (x = (y == y0 ? x0 : 0); x <= (y == y1 ? x1 : COLS - 1); x++)
            vid[y * COLS + x] = blank;
}

static void scroll_up(int t, int b, int n)
{
    int y;
    if (n > b - t + 1)
        n = b - t + 1;
    for (y = t; y <= b - n; y++)
        _fmemmove(vid + y * COLS, vid + (y + n) * COLS, COLS * 2);
    fill(0, b - n + 1, COLS - 1, b);
}

static void scroll_down(int t, int b, int n)
{
    int y;
    if (n > b - t + 1)
        n = b - t + 1;
    for (y = b; y >= t + n; y--)
        _fmemmove(vid + y * COLS, vid + (y - n) * COLS, COLS * 2);
    fill(0, t, COLS - 1, t + n - 1);
}

static void line_feed(void)
{
    if (cy == bot)
        scroll_up(top, bot, 1);
    else if (cy < rows - 1)
        cy++;
}

static void put_char(u8 c)
{
    if (wrap_pending) {
        cx = 0;
        line_feed();
        wrap_pending = 0;
    }
    vid[cy * COLS + cx] = ((u16)attr << 8) | c;
    if (cx == COLS - 1)
        wrap_pending = 1;
    else
        cx++;
}

static void screen_init(const char *font)
{
    union REGS r;
    const char *txt = getenv("HANTEL_TEXT");
    if (!(txt && *txt == '1')) {
        u16 __far *sh = hgfx_init(font, COLS, MAXROWS);
        if (sh) {
            vid = sh;
            hg = 1;
            mono = 0;
            rows = MAXROWS;
            top = 0;
            bot = rows - 1;
            atexit(hgfx_end);
            make_attr();
            cx = cy = 0;
            set_cursor();
            return;
        }
    }
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    mono = (r.h.al == 7);
    vid = (u16 __far *)MK_FP(mono ? 0xB000 : 0xB800, 0);
    if (!mono && r.h.al != 3 && r.h.al != 2) {
        r.h.ah = 0;
        r.h.al = 3;
        int86(0x10, &r, &r);
    }
    make_attr();
    fill(0, 0, COLS - 1, rows - 1);
    cx = cy = 0;
    set_cursor();
}

static void status(const char *s)
{
    while (*s) {
        u8 c = (u8)*s++;
        if (c == '\n') {
            cx = 0;
            line_feed();
        } else
            put_char(c);
    }
    set_cursor();
}

static void dump_screen(void)
{
    const char *fn = getenv("CTELNET_DUMP");
    FILE *f;
    int x, y;
    if (!fn || !*fn || !(f = fopen(fn, "w")))
        return;
    for (y = 0; y < rows; y++) {
        char line[COLS + 1];
        int end = 0;
        for (x = 0; x < COLS; x++) {
            u8 c = (u8)vid[y * COLS + x];
            line[x] = c ? (char)c : ' ';
            if (c != ' ' && c != 0)
                end = x + 1;
        }
        line[end] = 0;
        fprintf(f, "%s\n", line);
    }
    fprintf(f, "cursor %d %d attr %02X\n", cy + 1, cx + 1, attr);
    fclose(f);
}

/* ---------- network output ---------- */

static void send_bytes(const u8 *b, u16 n)
{
    u16 off = 0;
    while (off < n) {
        int w = tcp_write(sock, b + off, n - off);
        if (w < 0)
            return;
        off += w;
        if (off < n)
            net_poll();
    }
}

static void send_str(const char *s) { send_bytes((const u8 *)s, (u16)strlen(s)); }

static void send_cmd(u8 cmd, u8 opt)
{
    u8 b[3];
    b[0] = IAC; b[1] = cmd; b[2] = opt;
    send_bytes(b, 3);
}

/* ---------- ANSI ---------- */

static enum { S_TEXT, S_ESC, S_CSI, S_SKIP } ast = S_TEXT;
static int par[8], npar, priv;

static int P(int i, int def) { return (i < npar && par[i] > 0) ? par[i] : def; }

static void clampxy(void)
{
    if (cx < 0) cx = 0;
    if (cx > COLS - 1) cx = COLS - 1;
    if (cy < 0) cy = 0;
    if (cy > rows - 1) cy = rows - 1;
    wrap_pending = 0;
}

static void sgr(void)
{
    static const u8 map[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };    /* ANSI order -> CGA order */
    int i;
    if (npar == 0)
        npar = 1, par[0] = 0;
    for (i = 0; i < npar; i++) {
        int p = par[i];
        if (p == 0) { fg = 7; bg = 0; bold = blink = rev = 0; }
        else if (p == 1) bold = 1;
        else if (p == 5) blink = 1;
        else if (p == 7) rev = 1;
        else if (p == 22) bold = 0;
        else if (p == 25) blink = 0;
        else if (p == 27) rev = 0;
        else if (p >= 30 && p <= 37) fg = map[p - 30];
        else if (p == 39) fg = 7;
        else if (p >= 40 && p <= 47) bg = map[p - 40];
        else if (p == 49) bg = 0;
        else if (p >= 90 && p <= 97) fg = map[p - 90] | 8;
        else if (p >= 100 && p <= 107) bg = map[p - 100];
    }
    make_attr();
}

static void csi(u8 f)
{
    int n;
    char rep[24];
    if (priv)
        return;                 /* DEC private modes (?25h, ?7h ...) are accepted and ignored */
    switch (f) {
    case 'A': cy -= P(0, 1); if (cy < top && cy + P(0, 1) >= top) cy = top; clampxy(); break;
    case 'B': cy += P(0, 1); if (cy > bot && cy - P(0, 1) <= bot) cy = bot; clampxy(); break;
    case 'C': cx += P(0, 1); clampxy(); break;
    case 'D': cx -= P(0, 1); clampxy(); break;
    case 'E': cy += P(0, 1); cx = 0; clampxy(); break;
    case 'F': cy -= P(0, 1); cx = 0; clampxy(); break;
    case 'G': cx = P(0, 1) - 1; clampxy(); break;
    case 'd': cy = P(0, 1) - 1; clampxy(); break;
    case 'H':
    case 'f': cy = P(0, 1) - 1; cx = P(1, 1) - 1; clampxy(); break;
    case 'J':
        n = npar ? par[0] : 0;
        if (n == 0) fill(cx, cy, COLS - 1, rows - 1);
        else if (n == 1) fill(0, 0, cx, cy);
        else { fill(0, 0, COLS - 1, rows - 1); if (n == 2) { cx = cy = 0; } }
        wrap_pending = 0;
        break;
    case 'K':
        n = npar ? par[0] : 0;
        if (n == 0) fill(cx, cy, COLS - 1, cy);
        else if (n == 1) fill(0, cy, cx, cy);
        else fill(0, cy, COLS - 1, cy);
        break;
    case 'L': if (cy >= top && cy <= bot) scroll_down(cy, bot, P(0, 1)); break;
    case 'M': if (cy >= top && cy <= bot) scroll_up(cy, bot, P(0, 1)); break;
    case 'S': scroll_up(top, bot, P(0, 1)); break;
    case 'T': scroll_down(top, bot, P(0, 1)); break;
    case '@':
        n = P(0, 1);
        if (n > COLS - cx) n = COLS - cx;
        _fmemmove(vid + cy * COLS + cx + n, vid + cy * COLS + cx, (COLS - cx - n) * 2);
        fill(cx, cy, cx + n - 1, cy);
        break;
    case 'P':
        n = P(0, 1);
        if (n > COLS - cx) n = COLS - cx;
        _fmemmove(vid + cy * COLS + cx, vid + cy * COLS + cx + n, (COLS - cx - n) * 2);
        fill(COLS - n, cy, COLS - 1, cy);
        break;
    case 'X':
        n = P(0, 1);
        if (n > COLS - cx) n = COLS - cx;
        fill(cx, cy, cx + n - 1, cy);
        break;
    case 'm': sgr(); break;
    case 'r':
        top = P(0, 1) - 1;
        bot = P(1, rows) - 1;
        if (top < 0 || bot > rows - 1 || top >= bot) { top = 0; bot = rows - 1; }
        cx = cy = 0;
        wrap_pending = 0;
        break;
    case 's': save_x = cx; save_y = cy; break;
    case 'u': cx = save_x; cy = save_y; clampxy(); break;
    case 'n':
        if (P(0, 0) == 6) {
            sprintf(rep, "\x1b[%d;%dR", cy + 1, cx + 1);
            send_str(rep);
        } else if (P(0, 0) == 5)
            send_str("\x1b[0n");
        break;
    case 'c': send_str("\x1b[?1;0c"); break;
    }
}

static void term_byte(u8 c)
{
    switch (ast) {
    case S_TEXT:
        switch (c) {
        case 0x1B: ast = S_ESC; return;
        case '\r': cx = 0; wrap_pending = 0; return;
        case '\n': case 0x0B: case 0x0C: line_feed(); wrap_pending = 0; return;
        case '\b': if (cx > 0) cx--; wrap_pending = 0; return;
        case '\t': cx = (cx + 8) & ~7; if (cx > COLS - 1) cx = COLS - 1; return;
        case 0x07: sound(880); delay(60); nosound(); return;
        case 0: return;
        }
        put_char(c);
        return;
    case S_ESC:
        if (c == '[') {
            ast = S_CSI;
            npar = 0;
            priv = 0;
            memset(par, 0, sizeof(par));
            return;
        }
        ast = S_TEXT;
        if (c == '7') { save_x = cx; save_y = cy; }
        else if (c == '8') { cx = save_x; cy = save_y; clampxy(); }
        else if (c == 'D') line_feed();
        else if (c == 'E') { cx = 0; line_feed(); }
        else if (c == 'M') { if (cy == top) scroll_down(top, bot, 1); else if (cy > 0) cy--; }
        else if (c == 'c') { fg = 7; bg = 0; bold = blink = rev = 0; make_attr(); top = 0; bot = rows - 1; fill(0, 0, COLS - 1, rows - 1); cx = cy = 0; }
        else if (c == '(' || c == ')' || c == '#') ast = S_SKIP;
        return;
    case S_SKIP:
        ast = S_TEXT;
        return;
    case S_CSI:
        if (c >= '0' && c <= '9') {
            if (npar == 0)
                npar = 1;
            if (par[npar - 1] < 1000)
                par[npar - 1] = par[npar - 1] * 10 + (c - '0');
        } else if (c == ';') {
            if (npar == 0)
                npar = 1;
            if (npar < 8)
                npar++;
        } else if (c == '?' || c == '>' || c == '=') {
            priv = 1;
        } else if (c >= 0x40 && c <= 0x7E) {
            ast = S_TEXT;
            csi(c);
        } else if (c < 0x20) {
            term_byte(c);       /* C0 controls are executed inside a sequence */
            ast = S_CSI;
        }
        return;
    }
}

/* ---------- telnet ---------- */

static enum { T_DATA, T_IAC, T_OPT, T_SB, T_SB_IAC, T_CR } tst = T_DATA;
static u8 tcmd;
static u8 sbbuf[32];
static int sblen;
static u8 us[256], him[256];    /* option state: 1 = enabled */

static void naws(void)
{
    u8 b[9] = { IAC, SB, OPT_NAWS, 0, COLS, 0, 0, IAC, SE };
    b[6] = (u8)rows;
    send_bytes(b, 9);
}

static void option(u8 cmd, u8 opt)
{
    int ok_us  = (opt == OPT_TTYPE || opt == OPT_NAWS || opt == OPT_BINARY || opt == OPT_SGA);
    int ok_him = (opt == OPT_ECHO || opt == OPT_SGA || opt == OPT_BINARY);
    switch (cmd) {
    case DO:
        if (ok_us) {
            if (!us[opt]) {
                us[opt] = 1;
                send_cmd(WILL, opt);
            }
            if (opt == OPT_NAWS)
                naws();
        } else
            send_cmd(WONT, opt);
        break;
    case DONT:
        if (us[opt]) {
            us[opt] = 0;
            send_cmd(WONT, opt);
        }
        break;
    case WILL:
        if (ok_him) {
            if (!him[opt]) {
                him[opt] = 1;
                send_cmd(DO, opt);
            }
            if (opt == OPT_ECHO)
                local_echo = 0;
        } else
            send_cmd(DONT, opt);
        break;
    case WONT:
        if (him[opt]) {
            him[opt] = 0;
            send_cmd(DONT, opt);
        }
        break;
    }
}

static void subneg(void)
{
    /* TTYPE SEND -> TTYPE IS "ANSI" */
    if (sblen >= 2 && sbbuf[0] == OPT_TTYPE && sbbuf[1] == 1) {
        static const u8 b[] = { IAC, SB, OPT_TTYPE, 0, 'A', 'N', 'S', 'I', IAC, SE };
        send_bytes(b, sizeof(b));
    }
}

static void net_byte(u8 c)
{
    switch (tst) {
    case T_DATA:
        if (c == IAC) { tst = T_IAC; return; }
        term_byte(c);
        if (c == '\r' && !him[OPT_BINARY])
            tst = T_CR;
        return;
    case T_CR:
        tst = T_DATA;
        if (c == 0)
            return;             /* CR NUL is a bare CR */
        net_byte(c);
        return;
    case T_IAC:
        tst = T_DATA;
        if (c == IAC) { term_byte(IAC); return; }
        if (c == DO || c == DONT || c == WILL || c == WONT) { tcmd = c; tst = T_OPT; return; }
        if (c == SB) { sblen = 0; tst = T_SB; return; }
        return;                 /* NOP, GA, AYT ... */
    case T_OPT:
        tst = T_DATA;
        option(tcmd, c);
        return;
    case T_SB:
        if (c == IAC) { tst = T_SB_IAC; return; }
        if (sblen < (int)sizeof(sbbuf))
            sbbuf[sblen++] = c;
        return;
    case T_SB_IAC:
        if (c == SE) { tst = T_DATA; subneg(); return; }
        if (sblen < (int)sizeof(sbbuf))
            sbbuf[sblen++] = c;
        tst = T_SB;
        return;
    }
}

/* ---------- keyboard ---------- */

static void send_key(int k)
{
    u8 a = (u8)k, sc = (u8)(k >> 8);
    static const struct { u8 sc; const char *seq; } ext[] = {
        { 0x48, "\x1b[A" }, { 0x50, "\x1b[B" }, { 0x4D, "\x1b[C" }, { 0x4B, "\x1b[D" },
        { 0x47, "\x1b[H" }, { 0x4F, "\x1b[F" }, { 0x49, "\x1b[5~" }, { 0x51, "\x1b[6~" },
        { 0x52, "\x1b[2~" }, { 0x53, "\x1b[3~" },
        { 0x3B, "\x1bOP" }, { 0x3C, "\x1bOQ" }, { 0x3D, "\x1bOR" }, { 0x3E, "\x1bOS" },
        { 0, 0 }
    };
    if (a == 0 || a == 0xE0) {
        int i;
        for (i = 0; ext[i].seq; i++)
            if (ext[i].sc == sc) {
                send_str(ext[i].seq);
                return;
            }
        return;
    }
    if (a == '\r') {
        send_str(him[OPT_BINARY] ? "\r" : "\r\n");
        if (local_echo) { term_byte('\r'); term_byte('\n'); }
        return;
    }
    if (a == IAC) {
        u8 b[2] = { IAC, IAC };
        send_bytes(b, 2);
    } else
        send_bytes(&a, 1);
    if (local_echo)
        term_byte(a);
}

static int usage(void)
{
    printf("HANTERM " HANTERM_VERSION " - telnet client with Korean (EUC-KR) on VGA\n" APP_CREDIT "\n\n"
           "  HANTERM host [port]     default port 23\n\n"
           "  Alt-X quit   Alt-E local echo on/off\n\n"
           "HANFONT.BIN must be in the same folder as HANTERM.EXE.\n"
           "Set HANTEL_TEXT=1 for plain text mode.\n");
    return 1;
}

int main(int argc, char **argv)
{
    static u8 buf[512];
    u16 port = 23;
    char line[96];
    int quit = 0, n, i;

    if (argc < 2)
        return usage();
    if (argc >= 3)
        port = (u16)atoi(argv[2]);
    if (app_net(1) < 0)
        return 2;

    {
        static char font[80];
        char *sl;
        strncpy(font, argv[0], sizeof(font) - 13);
        font[sizeof(font) - 13] = 0;
        sl = strrchr(font, '\\');
        if (sl)
            strcpy(sl + 1, "HANFONT.BIN");
        else
            strcpy(font, "HANFONT.BIN");
        screen_init(font);
    }
    status("HANTERM " HANTERM_VERSION "  " APP_CREDIT "\n");
    sprintf(line, "Connecting to %s:%u ...\n", argv[1], port);
    status(line);
    sock = app_connect(argv[1], port, 0);
    if (sock < 0)
        return 1;
    status("Connected. Alt-X quits.\n");

    while (!quit) {
        int dirty = 0;
        net_poll();
        app_break = 0;          /* Ctrl-C is a key for the remote side here */
        while ((n = tcp_read(sock, buf, sizeof(buf))) > 0) {
            for (i = 0; i < n; i++)
                net_byte(buf[i]);
            dirty = 1;
            net_poll();
        }
        while (key_ready()) {
            int k = key_read();
            if (k == 0x2D00) { quit = 1; break; }           /* Alt-X */
            if (k == 0x1200) {                              /* Alt-E */
                local_echo = !local_echo;
                continue;
            }
            send_key(k);
            dirty = 1;
        }
        if (dirty)
            set_cursor();
        n = tcp_state(sock);
        if (n != TCP_ESTABLISHED && tcp_avail(sock) == 0)
            break;
    }

    dump_screen();
    if (quit)
        tcp_close(sock);
    app_wait_closed(sock, 3);
    cx = 0;
    if (cy < rows - 1)
        cy++;
    else
        scroll_up(0, rows - 1, 1);
    fg = 7; bg = 0; bold = blink = rev = 0;
    make_attr();
    status(quit ? "Disconnected.\n" : "Connection closed by the remote host.\n");
    if (hg) {
        union REGS r;
        hgfx_end();
        hg = 0;
        r.h.ah = 2;
        r.h.bh = 0;
        r.h.dh = (u8)(cy - (rows - 25) < 0 ? 0 : cy - (rows - 25));   /* bottom 25 rows were copied */
        r.h.dl = 0;
        int86(0x10, &r, &r);
    }
    return 0;
}
