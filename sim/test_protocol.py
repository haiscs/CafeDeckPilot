"""Tests the Python client against the real C++ protocol code. Usage: test_protocol.py <sim.exe>"""
import hashlib, hmac, json, os, socket, subprocess, sys, tempfile, time
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "client"))
import cafedeckpilot as c
SIM, KEY, PORT, n = sys.argv[1], "ab" * 32, 48101, 0

def check(name, ok):
    global n
    n += 1
    print("ok  " if ok else "FAIL", name)
    if not ok: sys.exit(1)

for size in (0, 1, 55, 56, 63, 64, 65, 119, 128, 1000, 30000):
    out = subprocess.check_output([SIM, "hmac", KEY, str(size)], text=True).split()
    m = b"z" * size
    check(f"sha256/hmac {size}", out == [hashlib.sha256(m).hexdigest(), hmac.new(KEY.encode(), m, hashlib.sha256).hexdigest()])

proc = subprocess.Popen([SIM, str(PORT), KEY], stdout=subprocess.PIPE, text=True)
try:
    proc.stdout.readline()
    with c.Bridge("127.0.0.1", KEY, PORT) as b:
        check("status and escapes", b.json("status")["title"] == 'Simulator "x" ')
        check("several commands per connection", "press 32768 100" in b.json("press 32768 100")["echo"])
        shot = b.call("shot tv 85")
        check("3 MB binary reply", len(shot) == 3000000 and shot == bytes((i * 7) & 255 for i in range(3000000)))
        blob = os.urandom(700000)
        check("file upload", b.json(f"update {len(blob)} {hashlib.sha256(blob).hexdigest()}", body=blob)["sha"] == hashlib.sha256(blob).hexdigest())
        try: b.call("launch 0005000010101d00"); r = False
        except c.BridgeError as e: r = "not installed" in str(e)
        check("console errors", r)
        try: b.call(f"update {len(blob)} {'0' * 64}", body=blob); r = False
        except c.BridgeError as e: r = "damaged" in str(e)
        check("altered file rejected", r)

    def rejected(name, send):
        with socket.create_connection(("127.0.0.1", PORT), timeout=8) as s:
            nonce = s.recv(100).split()[1].decode()
            send(s, nonce)
            try: data = s.recv(100)
            except ConnectionError: data = b""
            check(name, data == b"")
    def mac(nonce, seq, cmd): return hmac.new(KEY.encode(), f"C|{nonce}|cc|{seq}|{cmd}".encode(), hashlib.sha256).hexdigest()
    try:
        with c.Bridge("127.0.0.1", "cd" * 32, PORT) as b: b.call("status"); r = False
    except c.BridgeError: r = True
    check("wrong key rejected", r)
    rejected("command from another session rejected", lambda s, no: s.sendall(f"1 cc {mac('0' * 32, 1, 'status')} status\n".encode()))
    rejected("altered command rejected", lambda s, no: s.sendall(f"1 cc {mac(no, 1, 'status')} shutdown\n".encode()))
    rejected("repeated command number rejected", lambda s, no: s.sendall(f"2 cc {mac(no, 2, 'status')} status\n".encode()))
    rejected("too long line rejected", lambda s, no: s.sendall(b"x" * 1024))
    rejected("huge size rejected", lambda s, no: s.sendall(f"1 cc {mac(no, 1, 'update 99999999 ' + '0' * 64)} update 99999999 {'0' * 64}\n".encode()))
    t = time.time(); rejected("silent connection closed after 5 s", lambda s, no: None); check("time before closing", 4 < time.time() - t < 7)

    cfg = Path(tempfile.mkdtemp()) / "config.json"
    cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT, key=KEY)))
    def cli(*a): return subprocess.run([sys.executable, str(here.parent / "client/cafedeckpilot.py"), *a], env={**os.environ, "CAFEDECKPILOT_CONFIG": str(cfg)}, capture_output=True, text=True, encoding="utf-8")
    check("cli titles", "Test game" in cli("titles").stdout)
    check("cli press with two buttons", f"press {0x8000 | 0x4000} 250" in cli("press", "a", "b", "--ms", "250").stdout)
    check("cli stick with negative axis", "stick l -100 50 300" in cli("stick", "l", "-100", "50").stdout)
    r = cli("touch", "640", "360"); check("cli warns when it did not arrive", r.returncode and "did not arrive" in r.stderr)
    out = cfg.parent / "x.jpg"; cli("shot", "gamepad", "-o", str(out)); check("cli shot", out.stat().st_size == 3000000)
    log = cli("log").stdout
    for why in ("wrong signature", "unexpected command number", "invalid file size", "arrived damaged"):
        check(f"console log: {why}", why in log)
    pc = (cfg.parent / "logs/pc.log").read_text("utf-8")
    check("PC log: successes and errors", "ok    titles" in pc and "ERROR touch 640 360" in pc and "did not arrive" in pc)
    check("the key is not in the logs", KEY not in pc + log)
    p = cfg.parent / "l.txt"
    tail = subprocess.check_output([SIM, "log", str(p)], text=True).split("\n")
    check("log: the tail starts at a complete line", tail[-2] == "line 99" and all(x.startswith("line ") for x in tail[:-1]))
    old = Path(str(p) + ".old")
    check("log: size limit and rotation", old.exists() and 0 < p.stat().st_size <= 500 and 0 < old.stat().st_size <= 500)
    r = cli("log", "--sd", str(cfg.parent)); check("log: warns when the SD card has none", r.returncode and "never got to write" in r.stderr)
    print(f"{n} tests passed")
finally:
    proc.kill()
