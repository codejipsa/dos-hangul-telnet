# Copyright 2026 코드집사 (codejipsa)
# https://github.com/codejipsa/dos-hangul-telnet
# SPDX-License-Identifier: Apache-2.0
# Renders Wansung text from the font files alone (same arithmetic as the DOS program)
import sys
from pathlib import Path
from PIL import Image

han = Path("HANFONT.BIN").read_bytes()
eng = Path("ENGFONT.BIN").read_bytes()
ROWS = list(range(0xA1, 0xAD)) + list(range(0xB0, 0xC9))
LINES = [("파란누리 (PARANNURI)", (255, 255, 85)),
         ("─────────────────────────────", (85, 255, 255)),
         ("하늘사랑 : 안녕~ SINSUNG님! 와줘서 고마워용 ^^", (255, 255, 85)),
         ("SINSUNG : hi", (255, 255, 255)),
         ("별빛소년 : 하이루! 반가워요~ ㅋㅋ", (255, 255, 85)),
         ("1. 대화실 ................ GO CHAT", (255, 255, 255)),
         ("※ 전화요금 40원 ☎ 2400bps", (200, 200, 200))]
W, H = 640, 16 * (len(LINES) + 2)
img = Image.new("RGB", (W, H), (0, 0, 170))
px = img.load()
for row, (text, col) in enumerate(LINES):
    data = text.encode("euc-kr")
    x, y, i = 8, 16 * (row + 1), 0
    while i < len(data):
        b = data[i]
        if b >= 0xA1 and i + 1 < len(data):
            idx = ROWS.index(b) * 94 + data[i + 1] - 0xA1
            g, w, i = han[idx * 32: idx * 32 + 32], 16, i + 2
        else:
            g, w, i = eng[b * 16: b * 16 + 16], 8, i + 1
        for r in range(16):
            bits = int.from_bytes(g[r * (w // 8):(r + 1) * (w // 8)], "big")
            for c in range(w):
                if bits & (1 << (w - 1 - c)):
                    px[x + c, y + r] = col
        x += w
img.resize((W * 2, H * 2), Image.NEAREST).save(sys.argv[1])
