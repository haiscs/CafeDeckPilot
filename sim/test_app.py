"""Tests CafeDeckPilot.exe against the real C++ protocol code. Usage: test_app.py <sim.exe> <CafeDeckPilot.exe>"""
import hashlib, hmac, json, os, re, shutil, socket, subprocess, sys, tempfile, threading, time
from pathlib import Path
SIM, EXE, KEY, PORT, n = str(Path(sys.argv[1]).resolve()), str(Path(sys.argv[2]).resolve()), "ab" * 32, 48102, 0
def check(name, ok, extra=""):
    global n
    n += 1
    print("ok  " if ok else "FAIL", name, "" if ok else extra)
    if not ok: sys.exit(1)
d = Path(tempfile.mkdtemp())
cfg = d / "config.json"
def conf(**k): cfg.write_text(json.dumps({**dict(host="127.0.0.1", port=PORT, key=KEY, other="kept"), **k}))
def cli(*a, config=cfg, exe=EXE): return subprocess.run([exe, *a], env={**os.environ, "CAFEDECKPILOT_CONFIG": str(config)}, capture_output=True, text=True, encoding="utf-8", timeout=60)
def events(): return [json.loads(l) for l in (d / "logs/activity.jsonl").read_text("utf-8").splitlines()]
conf()
disk = d / "disk"; g = disk / "mlc/usr/title/00050000"; g.mkdir(parents=True); (g / "ñ with space #1.bin").write_bytes(bytes(range(256)) * 9000); (g / "empty").write_bytes(b"")
(disk / "mlc/usr/save/system/act").mkdir(parents=True); (disk / "mlc/usr/save/system/act/account.dat").write_bytes(b"secret"); (disk / "sd").mkdir(); (disk / "sd/key.txt").write_bytes(b"key"); (disk / "big").mkdir()
def path(p): return subprocess.check_output([SIM, "path", p], text=True).strip()
for p in ("mlc", "/mlc/../slc", "/mlc/./a", "/mlc/%2e%2e/x", "/mlc/%2E%2E%2Fslc", "/sd/CAFEDE~1/KEY.TXT", "/sd/key.txt.", "/sd/a%5Cb", "/mlc/%00", "/mlc/%4", "/mlc/%zz", "/" + "a" * 600): check("path rejected " + p[:30], path(p) == "no", path(p))
for p in ("/mlc//usr/save/system/ACT/x", "/mlc/usr/save/system/act", "/mlc/sys/title/0005001B/10054000/content/a", "/slc/sys/security/x", "/slc/sys/proc/prefs/a.xml", "/sd/wiiu/x/KEY.txt", "/sd/slc.bin", "/sd/backups/otp.bin"): check("path protected " + p, path(p).endswith("|1"), path(p))
for p in ("/mlc/usr/save/system/actor", "/mlc/usr/title", "/slc/sys/logs/a", "/sd/wiiu/a.txt", "/mlc"): check("path allowed " + p, path(p).endswith("|0"), path(p))
proc = subprocess.Popen([SIM, str(PORT), KEY, str(disk)], stdout=subprocess.PIPE, text=True)
try:
    proc.stdout.readline()
    # A fake console that sends its greeting drop by drop, at the same time as everything else
    slow = socket.create_server(("127.0.0.1", PORT + 1)); took = []
    def drops():
        s, _ = slow.accept()
        try:
            for c in b"WUB2 " + b"0" * 32: s.sendall(bytes([c])); time.sleep(0.4)
        except OSError: pass
    def impatient():
        c = d / "slow.json"; c.write_text(json.dumps(dict(host="127.0.0.1", port=PORT + 1, key=KEY))); t = time.monotonic(); r = cli("status", config=c); took.extend([time.monotonic() - t, r])
    # "status" comes first because only one command at a time can use the console
    r = cli("status"); check("status", r.returncode == 0 and json.loads(r.stdout)["title"] == 'Simulator "x" ', r)
    saved = json.loads(cfg.read_text()); check("the key gets protected, and the rest of the settings stay", KEY not in cfg.read_text() and "key" not in saved and saved["other"] == "kept" and saved["port"] == PORT, saved)
    r = cli("status"); check("status with the protected key", r.returncode == 0, r)
    saved["protected_key"] = saved["protected_key"][:-8] + "00000000"; cfg.write_text(json.dumps(saved)); r = cli("status"); check("key of another user or PC: says what to do", r.returncode == 1 and "another Windows user" in r.stderr, r); conf()
    r = cli("press", "a", "b", "--ms", "250"); check("press with two buttons", f"press {0x8000 | 0x4000} 250" in r.stdout, r)
    r = cli("stick", "l", "-100", "50"); check("stick with negative axis", "stick l -100 50 300" in r.stdout, r)
    r = cli("touch", "451", "150"); check("warns when the touch did not arrive", r.returncode == 1 and "did not arrive" in r.stderr, r)
    r = cli("titles"); check("titles", "Test game" in r.stdout, r)
    r = cli("shot", "tv", "-o", str(d / "a b.jpg")); check("3 MB capture", r.returncode == 0 and (d / "a b.jpg").read_bytes() == bytes((i * 7) & 255 for i in range(3000000)), r)
    check("the activity keeps the file", events()[-1]["file"].endswith("a b.jpg"))
    f = d / "p.wps"; f.write_bytes(os.urandom(700000)); r = cli("update", str(f)); check("update", r.returncode == 0 and "updated" in r.stdout, r)
    (d / "app").mkdir(); shutil.copy(EXE, d / "app"); mine = str(d / "app/CafeDeckPilot.exe")
    r = cli("update", exe=mine); check("update without the file next to the program", r.returncode == 1 and "CafeDeckPilot.wps" in r.stderr, r)
    (d / "app/CafeDeckPilot.wps").write_bytes(b"x" * 70000); r = cli("update", exe=mine); check("update with the file next to the program", r.returncode == 0 and "L, R and +" in r.stderr, r)
    for mode, why in (("view", "only lets the PC watch"), ("paused", "control is paused")):
        (disk / "access.txt").write_text(mode)
        for a in (["press", "A"], ["stick", "l", "0", "0"], ["touch", "1", "1"], ["launch", "0005000010101e00", "--wait", "0"], ["menu"], ["reboot"], ["shutdown"]): r = cli(*a); check(f"{mode}: no {a[0]}", r.returncode == 1 and why in r.stderr, r)
        for a in (["status"], ["titles"], ["shot", "tv"], ["log"], ["ls"]): r = cli(*a); check(f"{mode}: {a[0]} works", r.returncode == 0, r)
        r = cli("update", str(f)); check(f"{mode}: update " + ("asks by itself" if mode == "paused" else "refused"), (r.returncode == 0) == (mode == "paused") == ("L, R and + on the GamePad. You" in r.stderr), r)
    (disk / "access.txt").unlink()
    r = cli("launch", "0005000010101d00"); check("console error", r.returncode == 1 and "not installed" in r.stderr, r)
    e = events(); check("activity: start and end match", e[-2]["state"] == "start" and e[-1]["state"] == "error" and e[-1]["id"] == e[-2]["id"] and "installed" in e[-1]["text"])
    def launch(mode, *a): (disk / "launch.txt").write_text(mode); r = cli("launch", *a); return r, events()[-1]
    r, e = launch("ok", "0005000010101E00"); check("launch: it opened", r.returncode == 0 and "is open" in r.stdout and e["state"] == "ok", r)
    r, e = launch("ok", "0005000010101e00"); check("launch: opened again", r.returncode == 0 and "is open" in r.stdout and e["secs"] > 1.4, r)
    r, e = launch("back", "0005000010101f00"); check("launch: it went back to the menu", r.returncode == 1 and "did not open" in r.stderr and e["state"] == "error", r)
    r, e = launch("stay", "0005000010101f00", "--wait", "4"); check("launch: nothing happened", r.returncode == 1 and "did not open" in r.stderr, r)
    r, e = launch("stay", "0005000010101f00", "--wait", "0"); check("launch: without checking", r.returncode == 0 and "Done" in r.stdout and e["secs"] < 1, r)
    (disk / "launch.txt").unlink()
    for a in (["press"], ["press", "Q"], ["touch", "1"], ["touch", "x", "1"], ["nothing"], ["shot", "radio"], ["press", "A", "--ms"]):
        r = cli(*a); check("rejects " + " ".join(a), r.returncode == 1 and r.stderr.startswith("Error:"), r)
    r = cli("ls"); check("ls of drives", "mlc/" in r.stdout and "sd/" in r.stdout, r)
    r = cli("ls", "/mlc/usr/title/00050000"); check("ls with spaces and accents", "ñ with space #1.bin" in r.stdout and "2.2 MB" in r.stdout, r)
    r = cli("tree", "/mlc"); check("tree", "/mlc/usr/save/system/act/account.dat" in r.stdout, r)
    r = cli("get", "/mlc/usr/title/00050000"); o = d / "files/mlc/usr/title/00050000"; check("get a folder", r.returncode == 0 and (o / "ñ with space #1.bin").read_bytes() == bytes(range(256)) * 9000 and (o / "empty").read_bytes() == b"", r)
    r = cli("get", "/mlc/usr/title/00050000/ñ with space #1.bin"); check("get a file", r.returncode == 0, r)
    for p in ("/mlc/usr/save/system/act/account.dat", "/sd/key.txt"): r = cli("get", p); check("does not copy " + p, r.returncode == 1 and "keys" in r.stderr and not (d / ("files" + p)).exists(), r)
    r = cli("get", "/mlc/no"); check("get a missing file", r.returncode == 1 and "does not exist" in r.stderr, r)
    check("no partial files left", not list(d.rglob("*.partial")))
    r = cli("note", "Hello", "ñandú"); check("note", events()[-1]["text"] == "Hello ñandú" and events()[-1]["state"] == "note", r)
    r = subprocess.run([EXE, "note", "x"], env={**os.environ, "CAFEDECKPILOT_CONFIG": str(cfg), "CAFEDECKPILOT_WHO": "My agent"}); check("agents can set their name", events()[-1]["who"] == "My agent")
    out = []; ts = [threading.Thread(target=lambda: out.append(cli("status").returncode)) for _ in range(8)]
    [t.start() for t in ts]; [t.join() for t in ts]; check("8 commands at once take turns", out == [0] * 8, out)
    conf(key="cd" * 32); r = cli("status"); check("wrong key", r.returncode == 1 and "closed the connection" in r.stderr, r); conf()
    threading.Thread(target=drops, daemon=True).start(); impatient(); check("greeting drop by drop: gives up after 5 s", 4.5 < took[0] < 8 and "stopped responding" in took[1].stderr, took)
    log = (d / "logs/pc.log").read_text("utf-8") + (d / "logs/activity.jsonl").read_text("utf-8")
    check("the key is not in the logs", KEY not in log and "cd" * 32 not in log)
    r, e = launch("gone", "0005000010101f00", "--wait", "6"); check("launch: the console was lost", r.returncode == 1 and "could not confirm" in r.stderr, r)
finally:
    proc.kill()
r = cli("status"); check("console off", r.returncode == 1 and "does not respond" in r.stderr, r)
# Impostors without the key, and an old plugin with it
srv = socket.create_server(("127.0.0.1", PORT)); got = []
def serve(f):
    def run():
        s, _ = srv.accept()
        try: f(s)
        except OSError: pass
        s.close()
    threading.Thread(target=run, daemon=True).start()
def fake(answer):
    def run(s): s.sendall(b"WUB2 " + b"0" * 32 + b"\n"); s.recv(4096); s.sendall(answer); time.sleep(0.2)
    return run
for name, answer in (("random answer", b"\0\x30" + os.urandom(48)), ("short answer", b"\0\x05hello"), ("empty answer", b"\0\0"), ("unsigned reply", b"OK 2 " + b"0" * 64 + b"\n{}" * 9000)):
    serve(fake(answer)); r = cli("status"); check("impostor rejected: " + name, r.returncode == 1 and ("authentic" in r.stderr or "closed" in r.stderr), r)
serve(lambda s: s.sendall(b"HTTP/1.1 400 Bad Request\r\nServer: something else\r\n\r\n")); r = cli("status"); check("another program on that port", r.returncode == 1 and "not CafeDeckPilot" in r.stderr, r)
def old(reply=b"{}", key=KEY):
    def run(s):
        nonce = os.urandom(16).hex(); s.sendall(f"WUB1 {nonce}\n".encode()); f = s.makefile("rb"); line = f.readline().decode()
        if not line: return got.append(None)
        seq, cnonce, mac, command = line.rstrip("\n").split(" ", 3); context = f"{nonce}|{cnonce}|{seq}"; sign = lambda m: hmac.new(key.encode(), m, hashlib.sha256).hexdigest()
        body = f.read(int(command.split()[1])) if command.startswith("update") else b""
        got.append((mac == sign(f"C|{context}|{command}".encode()), command, body)); s.sendall(f"OK {len(reply)} {sign(f'S|{context}|OK|'.encode() + reply)}\n".encode() + reply)
    return run
serve(old(b'{"version":"1.0.0"}')); r = cli("status"); check("old plugin: status", r.returncode == 0 and "1.0.0" in r.stdout and got[-1][0], r)
serve(old()); r = cli("titles"); check("old plugin: nothing else works, and nothing is sent", r.returncode == 1 and "older plugin" in r.stderr and got[-1] is None, (r, got[-1]))
f.write_bytes(os.urandom(700000)); serve(old()); r = cli("update", str(f)); check("old plugin: it can be updated", r.returncode == 0 and got[-1] == (True, f"update 700000 {hashlib.sha256(f.read_bytes()).hexdigest()}", f.read_bytes()) and "L, R" not in r.stderr, r)
serve(old()); r = cli("reboot"); check("old plugin: and restarted", r.returncode == 0 and got[-1][:2] == (True, "reboot"), r)
serve(old(key="cd" * 32)); r = cli("update", str(f)); check("impostor of an old plugin rejected", r.returncode == 1 and "authentic" in r.stderr, r)
cfg.write_text("{broken"); r = cli("status"); check("damaged settings: warns", r.returncode == 1 and "damaged" in r.stderr, r)
sd = d / "sd"; (sd / "wiiu/environments/aroma/plugins").mkdir(parents=True); cfg.unlink()
card = sd / "wiiu/CafeDeckPilot/key.txt"
r = cli("setup", str(sd)); k = card.read_text(); check("setup creates the key", r.returncode == 0 and re.fullmatch("[0-9a-f]{64}\n", k) and k.strip() not in cfg.read_text() and "protected_key" in cfg.read_text(), r)
card.unlink(); r = cli("setup", str(sd)); check("setup keeps the key of the PC", card.read_text() == k, r)
r = cli("setup", str(sd), "--new-key"); new = card.read_text(); check("setup --new-key changes it", r.returncode == 0 and re.fullmatch("[0-9a-f]{64}\n", new) and new != k, r)
card.write_text(KEY + "\n"); cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT))); r = cli("setup", str(sd)); check("setup takes the key of a card from another PC", r.returncode == 0 and card.read_text() == KEY + "\n" and "was on the SD card" in r.stdout, r)
cfg.write_text(json.dumps(dict(host="127.0.0.1", port=PORT, key="cd" * 32))); r = cli("setup", str(sd)); check("setup never puts an old key back on the card", card.read_text() == KEY + "\n" and "was on the SD card" in r.stdout and "cd" * 32 not in cfg.read_text(), r)
r = cli("setup", str(sd)); check("setup again changes nothing", card.read_text() == KEY + "\n" and "Key saved" in r.stdout, r)
serve(old(b'{"version":"1.0.0"}')); r = cli("status"); check("and it is the same one", r.returncode == 0 and got[-1][0], r)
card.write_text("something else"); cfg.unlink(); r = cli("setup", str(sd)); check("setup ignores a damaged key", re.fullmatch("[0-9a-f]{64}\n", card.read_text()), r)
r = cli("setup"); check("setup without a drive", r.returncode == 1 and "invalid parameters" in r.stderr, r)
print(n, "tests passed")
