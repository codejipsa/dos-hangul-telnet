# dos-hangul-telnet

**English** | [한국어](README.ko.md)

A telnet client for DOS that shows **Korean (Hangul)** on a plain VGA card,
with its own small TCP/IP stack.

DOS text mode has no Hangul glyphs, so Korean from a telnet server shows up as
random symbols. HANTERM switches to VGA graphics mode (640x480) and draws every
screen cell itself: EUC-KR (KS X 1001) double byte characters with a 16x16
Hangul font, everything else with the VGA ROM 8x16 font. The result looks like
the Korean BBS terminals of the early 90s.

A short video of it running on DOS is on the [codejipsa YouTube channel](https://www.youtube.com/@codejipsa).

## Usage

Copy `bin/HANTERM.EXE` and `bin/HANFONT.BIN` into the same folder on the DOS
machine. Load the packet driver for your network card, then:

```
NE2000 0x60 3 0x300           (example: the packet driver for your card)
HANTERM your.bbs.server 23
```

The first run asks a DHCP server for an address and saves it to `CODETCP.CFG`.
`CODETCP.EXE` is included for checking the network: `CODETCP INFO`,
`CODETCP DHCP`, `CODETCP PING host`, `CODETCP DNS name`.

- The server has to send EUC-KR (KS X 1001, "wansung").
- The screen is 80x30 and the size is reported to the server (NAWS).
- Alt-X quits, Alt-E toggles local echo.
- `HANTEL_TEXT=1` falls back to 80x25 text mode.

Limitations: display only, there is no Hangul input method yet. Needs a VGA card.

## How it works

- `src/hanterm.c`: telnet (RFC 854, option negotiation, terminal type ANSI,
  window size) and an ANSI terminal that writes character/attribute pairs into
  a RAM shadow buffer laid out like the text mode frame buffer.
- `src/hgfx.c`: compares the shadow buffer with what is on screen and redraws
  only the rows that changed, in VGA mode 12h. A lead byte (A1-AC or B0-C8)
  followed by a trail byte (A1-FE) is drawn as one 16 pixel wide character.
- `src/lib`: [codejipsa-tcp](https://github.com/codejipsa/codejipsa-tcp), a small
  TCP/IP stack for DOS (packet driver, ARP, IP, UDP, DHCP, DNS, TCP).

## Building

Open Watcom 2.0 on Windows:

```
set WATCOM=C:\WATCOM
build.cmd
```

The programs are written to `bin\`.

## The font

`dosfont/HANFONT.BIN` is made from [GNU Unifont](https://unifoundry.com/unifont/)
by `dosfont/mkfont.py`:

```
python mkfont.py unifont-18.0.02.hex.gz .
```

Layout: KS X 1001 rows A1-AC (symbols) then B0-C8 (2,350 Hangul syllables),
94 characters per row, 32 bytes (16x16) per character, 111,296 bytes total.
`preview.py` draws a test line from the file to check it.

## License

- Code: Apache License 2.0. See `LICENSE` and `NOTICE`.
- Font data (`HANFONT.BIN`) from GNU Unifont: SIL Open Font License 1.1
  (`dosfont/OFL-1.1.txt`), or GNU GPL v2 or later with the font embedding exception.
