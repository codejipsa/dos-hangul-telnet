/* Test helper: draws a fixed EUC-KR screen with hgfx.c, saves the four VGA planes to VGA.BIN. */
#include <stdio.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include "hgfx.h"

static void put(u16 __far *v, int x, int y, const char *s, u8 a)
{
    while (*s)
        v[y * 80 + x++] = ((u16)a << 8) | (u8)*s++;
}

int main(void)
{
    static const char t1[] = "\xc6\xc4\xb6\xf5\xb4\xa9\xb8\xae (PARANNURI)";      /* 파란누리 */
    static const char t2[] = "\xc7\xcf\xb4\xc3\xbb\xe7\xb6\xfb : \xbe\xc8\xb3\xe7~";   /* 하늘사랑 : 안녕~ */
    static const char t3[] = "\xa6\xa1\xa6\xa1\xa6\xa1 box \xa1\xd8";                   /* ──── box ※ */
    u16 __far *v = hgfx_init("HANFONT.BIN", 80, 30);
    static u8 buf[80 * 16 * 6];         /* top 6 text rows of one plane */
    FILE *f;
    int p;
    if (!v) {
        printf("hgfx_init failed\n");
        return 1;
    }
    put(v, 0, 0, t1, 0x1E);
    put(v, 2, 2, t2, 0x0F);
    put(v, 2, 4, t3, 0x0B);
    hgfx_render(-1, -1);
    f = fopen("VGA.BIN", "wb");
    for (p = 0; p < 4; p++) {
        outp(0x3CE, 4);
        outp(0x3CF, p);                 /* read map select */
        _fmemcpy(buf, MK_FP(0xA000, 0), sizeof(buf));  /* small model: fwrite needs a near buffer */
        fwrite(buf, 1, sizeof(buf), f);
    }
    fclose(f);
    hgfx_end();
    return 0;
}
