"""Tests the Python client against the real C++ protocol code, and attacks it. Usage: test_protocol.py <sim.exe>"""
import hashlib, hmac, json, os, random, re, socket, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "client"))
import cafedeckpilot as c
SIM, KEY, PORT, n = str(Path(sys.argv[1]).resolve()), "ab" * 32, int(os.environ.get("PORT", "48101")), 0
sims, lock = [], threading.Lock()

def check(name, ok, extra=""):
    global n
    with lock:
        n += 1
        print("ok  " if ok else "FAIL", name, "" if ok else extra, flush=True)
    if not ok:
        for s in sims: s.kill()
        os._exit(1)
def sim(*args): return subprocess.check_output([SIM, *args], text=True).split()
def start(port):
    p = subprocess.Popen([SIM, str(port), KEY], stdout=subprocess.PIPE, text=True)
    sims.append(p); p.stdout.readline()
    return port

# ---- Calculations
for size in (0, 1, 55, 56, 63, 64, 65, 119, 128, 1000, 30000):
    m = b"z" * size
    check(f"sha256/hmac {size}", sim("hmac", KEY, str(size)) == [hashlib.sha256(m).hexdigest(), hmac.new(KEY.encode(), m, hashlib.sha256).hexdigest()])
# Published vector of this exact protocol, from the cacophony project (also used by snow)
V = dict(shared="54686973206973206d7920417573747269616e20706572737065637469766521", prologue="4a6f686e2047616c74", pc="893e28b9dc6ca8d611ab664754b8ceb7bac5117349a4439a6b0569da977c464a", console="bbdb4cdbd309f1a1f2e1456967fe288cadd6f712d65dc7b7793d5e63da6b375b")
M = [("4c756477696720766f6e204d69736573", "ca35def5ae56cec33dc2036731ab14896bc4c75dbb07a61f879f8e3afa4c794479b962b8aff8485742ac32f905ba45369e2465fb59e138a93d67a0d1266b6a54"),
     ("4d757272617920526f746862617264", "95ebc60d2b1fa672c1f46a8aa265ef51bfe38e7ccb39ec5be34069f144808843d6062704d5a9c422a8e834423f8c1feada7e8d0d910a1a2cd030fb584221e3"),
     ("462e20412e20486179656b", "e632c3763d7669067383433197a3baddf146e9e70ad4b4e9e59e0f"), ("4361726c204d656e676572", "64c6bee32ea91c8474bb4c21d7a700109ad45af77b29764ba5eb1e"),
     ("4a65616e2d426170746973746520536179", "e2fa0bed0603b62d3ccac2ecabbf3fe33f3e86514909b323361626266cb2471cc8"), ("457567656e2042f6686d20766f6e2042617765726b", "0c01dc9cec1fe4ddd692e8dd32188aa351088dc91183639a53b57aa4692b5ebdef8b8ca111")]
vector = lambda first=M[0][1]: sim("noise", V["shared"], V["prologue"], V["console"], first, M[1][0], M[2][1], M[3][0], M[4][1], M[5][0])
check("noise: published vector on the console side", vector() == [M[0][0], M[1][1], M[2][0], M[3][1], M[4][0], M[5][1]])
bad = [vector(M[0][1][:i * 2] + f"{int(M[0][1][i * 2:i * 2 + 2], 16) ^ 1:02x}" + M[0][1][i * 2 + 2:])[0] for i in range(0, len(M[0][1]) // 2, 3)]
check("noise: a single altered bit is noticed", bad == ["no"] * len(bad))
x, h = c.Noise(bytes.fromhex(V["shared"]), bytes.fromhex(V["prologue"]), bytes.fromhex(V["pc"])), bytes.fromhex
check("noise: published vector on the PC side", [x.hello(h(M[0][0])), x.answer(h(M[1][1])), x.seal(h(M[2][0])), x.open(h(M[3][1])), x.seal(h(M[4][0])), x.open(h(M[5][1]))] == [h(M[0][1]), h(M[1][0]), h(M[2][1]), h(M[3][0]), h(M[4][1]), h(M[5][0])])
check("pause, view only and random bytes", sim("guard") == ["ok"], sim("guard"))

# ---- Attacks that need a while, each one against its own simulator
def dead(s):
    """Seconds until the other side closes, without having answered anything."""
    t = time.monotonic(); s.settimeout(25)
    try: data = s.recv(65536)
    except ConnectionError: data = b""
    return time.monotonic() - t, data
def drip(s, data, every=0.4):
    def run():
        try:
            for x in data: s.sendall(bytes([x])); time.sleep(every)
        except OSError: pass
    threading.Thread(target=run, daemon=True).start()
def command(b, text): # one encrypted command, without sending it
    plain = struct.pack(">cBH", b"C", 1, len(text)) + text.encode()
    data = b.noise.seal(plain + bytes(-len(plain) % 256))
    return struct.pack(">H", len(data)) + data
def open_raw(port=PORT, address="127.0.0.1"):
    s = socket.create_connection(("127.0.0.1", port), timeout=8, source_address=(address, 0))
    return s, s.recv(100)
def bridge(port=PORT): return c.Bridge("127.0.0.1", KEY, port)
def console_log(port=PORT):
    with bridge(port) as b: return b.call("log").decode()
def slow_silent(port):
    s, _ = open_raw(port); t, data = dead(s); check("silent connection closed after 5 s", data == b"" and 4.5 < t < 7, t)
    check("console log: it did not show the key", "did not show the key in time" in console_log(port))
def slow_drip(port):
    s, _ = open_raw(port); drip(s, os.urandom(82)); time.sleep(0.5)
    with bridge(port) as b: check("another PC gets in meanwhile", b.json("status")["system"] == "5.5.6U")
    t, data = dead(s); check("bytes one by one without the key: 5 s in total", data == b"" and 3.5 < t < 6.5, t)
def slow_first(port):
    b = bridge(port); drip(b.sock, command(b, "press 32768 100"), 0.1); t, data = dead(b.sock)
    check("bytes one by one with the key: 5 s in total", data == b"" and 4.5 < t < 7, t)
    check("console log: the command was late", "did not arrive in time" in console_log(port))
def slow_held(port):
    b = bridge(port); late = command(b, "shutdown"); time.sleep(5.5)
    try: b.sock.sendall(late); data = dead(b.sock)[1]
    except OSError: data = b""
    check("a command held back 5.5 s is not accepted", data == b"")
def slow_second(port):
    b = bridge(port); b.call("status"); late = command(b, "shutdown"); time.sleep(10.5)
    try: b.sock.sendall(late); data = dead(b.sock)[1]
    except OSError: data = b""
    check("nor the second one after 10.5 s", data == b"")
slow = [threading.Thread(target=f, args=(start(PORT + 10 + i),)) for i, f in enumerate((slow_silent, slow_drip, slow_first, slow_held, slow_second))]
for t in slow: t.start()

try:
    # ---- Normal use
    start(PORT)
    with bridge() as b:
        check("status and escapes", b.json("status")["title"] == 'Simulator "x" ')
        check("several commands per connection", "press 32768 100" in b.json("press 32768 100")["echo"])
        shot = b.call("shot tv 85")
        check("3 MB binary reply", len(shot) == 3000000 and shot == bytes((i * 7) & 255 for i in range(3000000)))
        for size in (1, 16380, 16381, 700000):
            blob = os.urandom(size)
            check(f"file upload, {size} bytes", b.json(f"update {size} {hashlib.sha256(blob).hexdigest()}", body=blob)["sha"] == hashlib.sha256(blob).hexdigest())
        try: b.call("launch 0005000010101d00"); r = False
        except c.BridgeError as e: r = "not installed" in str(e)
        check("console errors", r)
        try: b.call(f"update {len(blob)} {'0' * 64}", body=blob); r = False
        except c.BridgeError as e: r = "damaged" in str(e)
        check("altered file rejected", r)

    # ---- What somebody on the network sees
    seen = {}
    def spy(name, *commands):
        server = socket.create_server(("127.0.0.1", 0)); data = []
        def copy(a, b):
            try:
                while x := a.recv(65536): data.append((a is client, x)); b.sendall(x)
            except OSError: pass
            for s in (a, b):
                try: s.shutdown(socket.SHUT_RDWR)
                except OSError: pass
        def run():
            global client
            client, console = server.accept()[0], socket.create_connection(("127.0.0.1", PORT))
            t = threading.Thread(target=copy, args=(console, client)); t.start(); copy(client, console); t.join()
        t = threading.Thread(target=run); t.start()
        with c.Bridge("127.0.0.1", KEY, server.getsockname()[1]) as b: replies = [b.call(x) for x in commands]
        t.join(); server.close(); seen[name] = [b"".join(x for side, x in data if side == mine) for mine in (True, False)]
        return replies
    replies = spy("a", "status", "titles", "log")
    wire = b"".join(seen["a"])
    words = [b"status", b"titles", b"Simulator", b"Test game", b"0005000010101d00", KEY.encode(), bytes.fromhex(KEY), replies[0][:16], replies[1][:16]]
    check("nothing readable on the network", not [w for w in words if w in wire])
    sizes = []
    for x in ("status", "press 32768 100", "touch 640 360 100", "reboot"): spy("b", x); sizes.append(len(seen["b"][0]))
    check("the size does not tell commands apart", len(set(sizes)) == 1, sizes)
    spy("c", "status"); spy("d", "status")
    check("the same command never looks the same", seen["c"][0][:40] != seen["d"][0][:40] and seen["c"][0][82:] != seen["d"][0][82:])

    # ---- Attacks
    def closed(name, s): t, data = dead(s); check(name, data == b"" and t < 3, (t, data[:80])); s.close()
    try:
        with c.Bridge("127.0.0.1", "cd" * 32, PORT) as b: b.call("status"); r = False
    except c.BridgeError as e: r = "closed the connection" in str(e)
    check("wrong key rejected", r)
    s, greeting = open_raw(); check("greeting", re.fullmatch(rb"WUB2 [0-9a-f]{32}\n", greeting), greeting); recorded = c.Noise(c.shared_key(KEY), greeting).hello(os.urandom(32)); s.close()
    s, _ = open_raw(); s.sendall(b"\0\x50" + recorded); closed("first message of another connection rejected", s)
    for i in (0, 31, 32, 63, 64, 79):
        s, greeting = open_raw(); x = bytearray(c.Noise(c.shared_key(KEY), greeting).hello(os.urandom(32))); x[i] ^= 1
        s.sendall(b"\0\x50" + x); closed(f"first message altered at byte {i} rejected", s)
    s, greeting = open_raw(); x = c.Noise(c.shared_key(KEY), greeting); zero = bytes(32)
    x.mix_hash(zero); x.chain, x.key = x.expand(zero); s.sendall(b"\0\x50" + zero + c.ChaCha20Poly1305(x.key).encrypt(bytes(12), zero, x.hash)); closed("public key that gives everyone the same result rejected", s)
    b = bridge(); x = bytearray(command(b, "status")); x[40] ^= 1; b.sock.sendall(x); closed("altered command rejected", b.sock)
    b = bridge(); x = command(b, "status"); b.sock.sendall(x); b.frame(); b.sock.sendall(x); closed("repeated command rejected", b.sock)
    a, b = bridge(), None; x = command(a, "status"); a.sock.close(); b = bridge(); b.sock.sendall(x); closed("command of another connection rejected", b.sock)
    b = bridge(); command(b, "status"); b.sock.sendall(command(b, "status")); closed("lost message noticed", b.sock)
    for size in (0, 271, 16401, 65535): b = bridge(); b.sock.sendall(struct.pack(">H", size)); closed(f"impossible length {size} rejected", b.sock)
    for size in (256, 16384):
        b = bridge(); b.write(b.noise.seal((struct.pack(">cBH", b"C", 1, 6) + b"status").ljust(size, b"\0"))); check(f"message of {size} bytes accepted", b"system" in b.noise.open(b.frame())); b.sock.close()
    def sealed(name, plain): b = bridge(); b.write(b.noise.seal(plain)); closed(name, b.sock)
    sealed("message of another kind rejected", struct.pack(">cBH", b"F", 1, 6) + b"status" + bytes(246))
    sealed("size bigger than the message rejected", struct.pack(">cBH", b"C", 1, 253) + bytes(252))
    sealed("command with a line break rejected", struct.pack(">cBH", b"C", 1, 9) + b"status\nok" + bytes(243))
    sealed("empty command rejected", struct.pack(">cBH", b"C", 1, 0) + bytes(252))
    sealed("endless empty message rejected", struct.pack(">cBH", b"C", 0, 0) + bytes(252))
    b = bridge(); b.send(b"C", b"x" * 1025); closed("too long command rejected", b.sock)
    b = bridge(); b.send(b"C", f"update 99999999 {'0' * 64}".encode()); closed("huge size rejected", b.sock)
    b = bridge(); b.send(b"C", f"update 5 {'0' * 64}".encode()); b.send(b"F", b"123456"); closed("file bigger than announced rejected", b.sock)
    s = socket.create_connection(("127.0.0.1", PORT), timeout=8, source_address=("127.0.0.99", 0)); closed("addresses outside the local network get no greeting", s)
    log = console_log()
    for why in ("different key", "invalid public key", "altered or repeated message", "malformed message", "malformed command", "empty command", "invalid file size", "arrived incomplete", "arrived damaged", "127.0.0.99: not a local network"):
        check(f"console log: {why}", why in log)

    # Somebody without the key opens all the connections they can, from one address and from many
    held = [open_raw()[0] for _ in range(20)]
    t = time.monotonic(); b = bridge(); b.call("status"); b.sock.close(); check("20 idle connections from one address do not block", time.monotonic() - t < 2)
    held += [open_raw(address=f"127.0.0.{2 + i % 30}")[0] for i in range(60)]
    t = time.monotonic(); b = bridge(); b.call("status"); b.sock.close(); check("nor 60 more from 30 addresses", time.monotonic() - t < 2)
    for s in held: s.close()
    check("console log: too many connections", "too many connections at once" in console_log())

    # Random and damaged messages. The simulator is built with AddressSanitizer: a wrong access would end it
    rnd = random.Random(int(os.environ.get("SEED", "1")))
    for i in range(int(os.environ.get("FUZZ", "300"))):
        try:
            s, greeting = open_raw()
            x = bytearray(b"\0\x50" + c.Noise(c.shared_key(KEY), greeting).hello(os.urandom(32)))
            if i % 3: x[rnd.randrange(len(x))] ^= 1 << rnd.randrange(8)
            else: x = rnd.randbytes(rnd.randrange(1, 400))
            s.sendall(x); s.close()
            b = bridge(); kind = rnd.choice([b"C", b"C", b"C", b"F", b"R", b"\0"]); size = rnd.choice([0, 1, 252, 253, 508, 1024, 16380, 65535]); body = rnd.choice([b"", b"status", b"update 9 " + b"0" * 64, rnd.randbytes(200), b" " * 200])
            plain = struct.pack(">cBH", kind, rnd.randrange(3), rnd.choice([size, len(body)])) + body
            data = bytearray(b.noise.seal(plain + bytes(-len(plain) % rnd.choice([1, 256, 256, 16384]))))
            if i % 4 == 0: data[rnd.randrange(len(data))] ^= 1
            b.sock.sendall(struct.pack(">H", rnd.choice([len(data)] * 6 + [rnd.randrange(65536)])) + data); b.sock.close()
        except (OSError, c.BridgeError): pass
    check("still working after the random messages", "x" in bridge().json("status")["title"] and sims[-1].poll() is None)

    # ---- Command line of the Python client
    cfg = Path(tempfile.mkdtemp()) / "config.json"
    cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT, key=KEY)))
    def cli(*a): return subprocess.run([sys.executable, str(here.parent / "client/cafedeckpilot.py"), *a], env={**os.environ, "CAFEDECKPILOT_CONFIG": str(cfg)}, capture_output=True, text=True, encoding="utf-8")
    check("cli titles", "Test game" in cli("titles").stdout)
    check("cli press with two buttons", f"press {0x8000 | 0x4000} 250" in cli("press", "a", "b", "--ms", "250").stdout)
    check("cli stick with negative axis", "stick l -100 50 300" in cli("stick", "l", "-100", "50").stdout)
    r = cli("touch", "640", "360"); check("cli warns when it did not arrive", r.returncode and "did not arrive" in r.stderr)
    out = cfg.parent / "x.jpg"; cli("shot", "gamepad", "-o", str(out)); check("cli shot", out.stat().st_size == 3000000)
    log = cli("log").stdout
    pc = (cfg.parent / "logs/pc.log").read_text("utf-8")
    check("PC log: successes and errors", "ok    titles" in pc and "ERROR touch 640 360" in pc and "did not arrive" in pc)
    check("the key is not in the logs", KEY not in pc + log)
    p = cfg.parent / "l.txt"
    tail = subprocess.check_output([SIM, "log", str(p)], text=True).split("\n")
    check("log: the tail starts at a complete line", tail[-2] == "line 99" and all(x.startswith("line ") for x in tail[:-1]))
    old = Path(str(p) + ".old")
    check("log: size limit and rotation", old.exists() and 0 < p.stat().st_size <= 500 and 0 < old.stat().st_size <= 500)
    r = cli("log", "--sd", str(cfg.parent)); check("log: warns when the SD card has none", r.returncode and "never got to write" in r.stderr)
    # The key: from the PC, from a card prepared by another PC, and a new one
    sd = cfg.parent / "sd"; (sd / "wiiu/environments/aroma/plugins").mkdir(parents=True); file = sd / "wiiu/CafeDeckPilot/key.txt"
    r = cli("setup", str(sd)); check("cli setup copies the key", file.read_text() == KEY + "\n", r)
    if os.name == "nt": check("cli setup protects the key on the PC", KEY not in cfg.read_text() and "Test game" in cli("titles").stdout)
    cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT))); r = cli("setup", str(sd)); check("cli setup takes the key of the card", file.read_text() == KEY + "\n" and "Test game" in cli("titles").stdout, r)
    cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT, key="cd" * 32))); r = cli("setup", str(sd)); check("cli setup never puts an old key back on the card", file.read_text() == KEY + "\n" and "was on the SD card" in r.stdout and "Test game" in cli("titles").stdout, r)
    r = cli("setup", str(sd), "--new-key"); check("cli setup creates a new key", re.fullmatch("[0-9a-f]{64}\n", file.read_text()) and KEY not in file.read_text() and "different key" in cli("titles").stderr, r)
    for t in slow: t.join()
    print(f"{n} tests passed")
finally:
    for s in sims: s.kill()
