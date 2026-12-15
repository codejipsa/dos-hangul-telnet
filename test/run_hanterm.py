# Host side of the HANTERM test: a telnet server that sends EUC-KR text.
import os, socket, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
DOSBOX = os.environ.get("DOSBOX", "dosbox-x")   # DOSBox-X executable
IAC, DO, WILL, SB, SE = 255, 253, 251, 250, 240
log = {}
conf = sys.argv[1] if len(sys.argv) > 1 else "hanterm.conf"

def server():
    ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("127.0.0.1", 2323)); ls.listen(1); ls.settimeout(200)
    c, _ = ls.accept(); c.settimeout(1)
    c.sendall(bytes([IAC, DO, 24, IAC, DO, 31, IAC, WILL, 1, IAC, WILL, 3]))
    k = lambda s: s.encode("cp949")
    c.sendall(b"\x1b[2J\x1b[H\x1b[1;33;44m" + k(" 파란누리 (PARANNURI) ") + b"\x1b[0m\r\n"
              + b"\x1b[5;10H" + k("하늘사랑 : 안녕~ 반가워요") + b"\x1b[30;1H" + k("마지막 줄 30") + b"\x1b[6n")
    raw = b""; t0 = time.time()
    while time.time() - t0 < 60 and b"hi\r\n" not in raw:
        try:
            d = c.recv(1024)
            if not d: break
            raw += d
        except socket.timeout:
            pass
    log["raw"] = raw
    c.sendall(b"\x1b[10;1H" + k("입력 확인 OK"))
    time.sleep(0.5); c.close(); ls.close()

th = threading.Thread(target=server, daemon=True); th.start()
p = subprocess.Popen([DOSBOX, "-conf", conf, "-nopromptfolder", "-fastlaunch"], cwd=HERE)
try: p.wait(timeout=240)
except subprocess.TimeoutExpired: p.kill(); print("TIMEOUT")
th.join(1)
raw = log.get("raw", b"")
ck = lambda n, ok: print(f"{n:16s}: {'OK' if ok else 'FAIL'}")
ck("NAWS 80x30", bytes([IAC, SB, 31, 0, 80, 0, 30, IAC, SE]) in raw)
ck("TTYPE ANSI", b"ANSI" in raw)
ck("DSR 30;10", b"\x1b[30;10R" in raw)
ck("keys hi", b"hi\r\n" in raw)
dump = os.path.join(HERE, "drive", "SCREEN.TXT")
if os.path.exists(dump):
    print("--- screen (decoded as EUC-KR)")
    print(open(dump, "rb").read().decode("cp949", errors="replace").rstrip())
