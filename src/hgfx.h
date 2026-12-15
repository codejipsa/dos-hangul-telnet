/*
   Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
   https://github.com/codejipsa/dos-hangul-telnet
   SPDX-License-Identifier: Apache-2.0
*/

/*
   Hangul screen for VGA mode 12h (640x480, 16 colors).
   The terminal writes char/attribute pairs into a RAM shadow buffer laid out
   like the text mode frame buffer. hgfx_render redraws only the rows that
   changed: KS X 1001 (EUC-KR) double byte characters with a 16x16 font,
   everything else with the VGA ROM 8x16 font.
*/

#ifndef HGFX_H
#define HGFX_H

#include "net.h"

/* Shadow buffer, or 0 when the font file, memory or a VGA card is missing. */
u16 __far *hgfx_init(const char *font_path, u16 cols, u16 rows);

/* Redraw changed rows; cx < 0 hides the cursor. */
void hgfx_render(int cx, int cy);

/* Back to text mode with the bottom 25 rows copied to the text screen. */
void hgfx_end(void);

#endif
