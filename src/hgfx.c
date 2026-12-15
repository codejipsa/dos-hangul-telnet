/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/dos-hangul-telnet
   SPDX-License-Identifier: Apache-2.0
*/

#include <dos.h>
#include <i86.h>
#include <conio.h>
#include <string.h>
#include <fcntl.h>
#include <malloc.h>
#include "hgfx.h"

#define FONT_BYTES 111296ul     /* 37 rows x 94 characters x 32 bytes */

static u16 font_seg;
static u8 __far *rom_font;
static u8 __far *shadow;
static u8 __far *prev;
static u16 cols = 80, rows = 30;
static int last_x = -1, last_y = -1;
static int active;

/* INT 10h AX=1130h BH=6: ES:BP -> VGA ROM 8x16 font */
extern u8 __far *rom_font_ptr(void);
#pragma aux rom_font_ptr = \
    "push bp"       \
    "mov ax, 1130h" \
    "mov bh, 6"     \
    "int 10h"       \
    "mov ax, bp"    \
    "mov dx, es"    \
    "pop bp"        \
    value [dx ax]   \
    modify [bx cx es];

static void set_mode(u16 mode)
{
    union REGS r;
    r.x.ax = mode;
    int86(0x10, &r, &r);
}

static int is_vga(void)
{
    /* INT 10h AX=1A00h: AL=1Ah when the display combination call exists (VGA/MCGA) */
    union REGS r;
    r.x.ax = 0x1A00;
    int86(0x10, &r, &r);
    return r.h.al == 0x1A && (r.h.bl == 7 || r.h.bl == 8);
}

/* Paragraph aligned memory from the C runtime heap; returns a segment or 0. */
static u16 alloc_paras(u32 bytes)
{
    void __huge *p = halloc((long)(bytes + 16), 1);
    u32 lin;
    if (p == 0)
        return 0;
    lin = ((u32)FP_SEG(p) << 4) + FP_OFF(p);
    return (u16)((lin + 15) >> 4);
}

static int load_font(const char *name)
{
    int fh;
    u16 seg;
    u32 done = 0;
    if (_dos_open(name, O_RDONLY, &fh))
        return -1;
    seg = alloc_paras(FONT_BYTES);
    if (seg == 0) {
        _dos_close(fh);
        return -1;
    }
    while (done < FONT_BYTES) {
        unsigned chunk = (FONT_BYTES - done > 32768ul) ? 32768u : (unsigned)(FONT_BYTES - done);
        unsigned got = 0;
        _dos_read(fh, MK_FP(seg + (unsigned)(done >> 4), 0), chunk, &got);
        if (got == 0)
            break;
        done += got;
    }
    _dos_close(fh);
    if (done != FONT_BYTES)
        return -1;
    font_seg = seg;
    return 0;
}

u16 __far *hgfx_init(const char *font_path, u16 c, u16 r)
{
    u16 bytes, i, s1, s2;
    if (!is_vga() || load_font(font_path) < 0)
        return 0;
    cols = c;
    rows = r;
    bytes = cols * rows * 2;
    s1 = alloc_paras(bytes);
    s2 = alloc_paras(bytes);
    if (s1 == 0 || s2 == 0)
        return 0;
    shadow = (u8 __far *)MK_FP(s1, 0);
    prev = (u8 __far *)MK_FP(s2, 0);
    for (i = 0; i < bytes; i += 2) {
        shadow[i] = ' ';
        shadow[i + 1] = 7;
    }
    _fmemset(prev, 0xFF, bytes);        /* forces a full first paint */
    rom_font = rom_font_ptr();

    set_mode(0x12);
    outp(0x3C4, 2); outp(0x3C5, 0x0F);  /* map mask: all planes */
    outp(0x3CE, 3); outp(0x3CF, 0x00);  /* data rotate: replace */
    outp(0x3CE, 5); outp(0x3CF, 0x02);  /* write mode 2 */
    active = 1;
    last_x = last_y = -1;
    return (u16 __far *)shadow;
}

static int is_lead(u8 c)  { return (c >= 0xA1 && c <= 0xAC) || (c >= 0xB0 && c <= 0xC8); }
static int is_trail(u8 c) { return c >= 0xA1 && c <= 0xFE; }

/* One 8 pixel byte in write mode 2: background through a full bit mask, then foreground bits. */
static void put8(u8 __far *p, u8 bits, u8 fg, u8 bg)
{
    volatile u8 t;
    outp(0x3CF, 0xFF);
    t = *p;
    *p = bg;
    if (bits) {
        outp(0x3CF, bits);
        t = *p;
        *p = fg;
    }
    (void)t;
}

static void draw_row(u16 y, int cx)
{
    u8 __far *row = shadow + y * cols * 2;
    u8 __far *vbase = (u8 __far *)MK_FP(0xA000, y * 16 * 80);
    u16 x = 0, r;

    while (x < cols) {
        u8 ch = row[x * 2], a = row[x * 2 + 1];
        u8 fg = a & 0x0F, bg = (a >> 4) & 0x07;

        if (x + 1 < cols && is_lead(ch) && is_trail(row[x * 2 + 2])) {
            u16 ri = (ch <= 0xAC) ? (ch - 0xA1) : (ch - 0xB0 + 12);
            u16 idx = ri * 94 + (row[x * 2 + 2] - 0xA1);
            u8 __far *g = (u8 __far *)MK_FP(font_seg + idx * 2, 0);
            int cur = (cx == (int)x || cx == (int)(x + 1));
            for (r = 0; r < 16; r++) {
                u8 __far *p = vbase + r * 80 + x;
                u8 b0 = g[r * 2], b1 = g[r * 2 + 1];
                if (cur && r >= 14)
                    b0 = b1 = 0xFF;
                put8(p, b0, fg, bg);
                put8(p + 1, b1, fg, bg);
            }
            x += 2;
        } else {
            u8 __far *g = rom_font + ch * 16;
            int cur = (cx == (int)x);
            for (r = 0; r < 16; r++) {
                u8 b = g[r];
                if (cur && r >= 14)
                    b = 0xFF;
                put8(vbase + r * 80 + x, b, fg, bg);
            }
            x++;
        }
    }
}

void hgfx_render(int cx, int cy)
{
    u16 y, line = cols * 2;
    int moved = (cx != last_x) || (cy != last_y);
    if (!active)
        return;
    outp(0x3CE, 8);                     /* leave the index on the bit mask register */
    for (y = 0; y < rows; y++) {
        u8 __far *row = shadow + y * line;
        u8 __far *prow = prev + y * line;
        if (_fmemcmp(row, prow, line) != 0 || (moved && ((int)y == cy || (int)y == last_y))) {
            draw_row(y, (int)y == cy ? cx : -1);
            _fmemcpy(prow, row, line);
        }
    }
    last_x = cx;
    last_y = cy;
}

void hgfx_end(void)
{
    u16 first;
    if (!active)
        return;
    active = 0;
    set_mode(0x03);
    first = rows > 25 ? rows - 25 : 0;
    _fmemcpy(MK_FP(0xB800, 0), shadow + first * cols * 2, (rows - first) * cols * 2);
}
