# dos-hangul-telnet

[English](README.md) | **한국어**

도스에서 한글이 보이는 텔넷입니다. 일반 VGA 카드에서 돌아가고, TCP/IP 도 직접 들고 있습니다.

도스 텍스트 화면에는 한글 글꼴이 없어서 텔넷 서버가 보낸 한글이 이상한 기호로 보입니다.
HANTERM 은 VGA 그래픽 화면(640x480)으로 바꾸고 글자를 직접 그립니다. 완성형(KS X 1001, EUC-KR)
두 바이트 글자는 16x16 한글 글꼴로, 나머지는 VGA ROM 의 8x16 글꼴로 그립니다.
90년대 초 PC 통신 화면과 같은 모습입니다.

도스에서 실제로 돌려 본 모습은 유튜브 [코드집사](https://www.youtube.com/@codejipsa) 채널에 있습니다.

## 쓰는 법

`bin/HANTERM.EXE` 와 `bin/HANFONT.BIN` 을 도스 PC 의 같은 폴더에 복사합니다.
랜카드에 맞는 패킷 드라이버를 올린 뒤:

```
NE2000 0x60 3 0x300           (예: 랜카드에 맞는 패킷 드라이버)
HANTERM 서버주소 23
```

처음 실행하면 DHCP 로 주소를 받아 `CODETCP.CFG` 에 저장합니다.
네트워크 확인용으로 `CODETCP.EXE` 가 함께 들어 있습니다: `CODETCP INFO`,
`CODETCP DHCP`, `CODETCP PING 호스트`, `CODETCP DNS 이름`.

- 서버는 완성형(EUC-KR) 으로 보내야 합니다.
- 화면은 80x30 이고, 크기를 서버에 알려줍니다 (NAWS).
- Alt-X 종료, Alt-E 로컬 에코 켜기/끄기.
- `HANTEL_TEXT=1` 이면 80x25 텍스트 화면으로 돌아갑니다.

한계: 보기 전용입니다. 한글 입력기는 아직 없습니다. VGA 카드가 필요합니다.

## 빌드

Windows 에서 Open Watcom 2.0:

```
set WATCOM=C:\WATCOM
build.cmd
```

결과는 `bin\` 에 생깁니다.

## 글꼴

`dosfont/HANFONT.BIN` 은 [GNU Unifont](https://unifoundry.com/unifont/) 에서
`dosfont/mkfont.py` 로 만듭니다. 기호 줄 A1-AC 와 한글 줄 B0-C8 (2,350자),
줄마다 94자, 글자마다 32바이트(16x16), 모두 111,296바이트입니다.

## 라이선스

- 코드: Apache License 2.0. `LICENSE` 와 `NOTICE` 를 보세요.
- 글꼴 데이터(`HANFONT.BIN`, GNU Unifont 에서 만듦): SIL Open Font License 1.1
  (`dosfont/OFL-1.1.txt`), 또는 GNU GPL v2 이상 + 글꼴 포함 예외.
