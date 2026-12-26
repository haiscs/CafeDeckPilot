"""Tests CafeDeckPilot.exe against the real C++ protocol code. Usage: test_app.py <sim.exe> <CafeDeckPilot.exe>"""
import json, os, socket, subprocess, sys, tempfile, threading
from pathlib import Path
SIM, EXE, KEY, PORT, n = sys.argv[1], sys.argv[2], "ab" * 32, 48102, 0
def check(name, ok, extra=""):
    global n
    n += 1
    print("ok  " if ok else "FAIL", name, "" if ok else extra)
    if not ok: sys.exit(1)
d = Path(tempfile.mkdtemp())
cfg = d / "config.json"
def conf(**k): cfg.write_text(json.dumps({**dict(host="127.0.0.1", port=PORT, key=KEY, other="kept"), **k}))
def cli(*a): return subprocess.run([EXE, *a], env={**os.environ, "CAFEDECKPILOT_CONFIG": str(cfg)}, capture_output=True, text=True, encoding="utf-8", timeout=60)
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
    r = cli("status"); check("status", r.returncode == 0 and json.loads(r.stdout)["title"] == 'Simulator "x" ', r)
    r = cli("press", "a", "b", "--ms", "250"); check("press with two buttons", f"press {0x8000 | 0x4000} 250" in r.stdout, r)
    r = cli("stick", "l", "-100", "50"); check("stick with negative axis", "stick l -100 50 300" in r.stdout, r)
    r = cli("touch", "451", "150"); check("warns when the touch did not arrive", r.returncode == 1 and "did not arrive" in r.stderr, r)
    r = cli("titles"); check("titles", "Test game" in r.stdout, r)
    r = cli("shot", "tv", "-o", str(d / "a b.jpg")); check("3 MB capture", r.returncode == 0 and (d / "a b.jpg").read_bytes() == bytes((i * 7) & 255 for i in range(3000000)), r)
    check("the activity keeps the file", events()[-1]["file"].endswith("a b.jpg"))
    f = d / "p.wps"; f.write_bytes(os.urandom(700000)); r = cli("update", str(f)); check("update", r.returncode == 0 and "updated" in r.stdout, r)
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
    log = (d / "logs/pc.log").read_text("utf-8") + (d / "logs/activity.jsonl").read_text("utf-8")
    check("the key is not in the logs", KEY not in log and "cd" * 32 not in log)
    r, e = launch("gone", "0005000010101f00", "--wait", "6"); check("launch: the console was lost", r.returncode == 1 and "could not confirm" in r.stderr, r)
finally:
    proc.kill()
r = cli("status"); check("console off", r.returncode == 1 and "does not respond" in r.stderr, r)
# An impostor without the key
srv = socket.create_server(("127.0.0.1", PORT))
def fake():
    s, _ = srv.accept(); s.sendall(b"WUB1 " + b"0" * 32 + b"\n"); s.recv(4096); s.sendall(b"OK 2 " + b"0" * 64 + b"\n{}"); s.close()
threading.Thread(target=fake, daemon=True).start()
r = cli("status"); check("fake reply rejected", r.returncode == 1 and "authentic" in r.stderr, r)
cfg.write_text("{broken"); r = cli("status"); check("damaged settings: warns", r.returncode == 1 and "damaged" in r.stderr, r)
sd = d / "sd"; (sd / "wiiu/environments/aroma/plugins").mkdir(parents=True); cfg.unlink()
r = cli("setup", str(sd)); k = json.loads(cfg.read_text())["key"]; check("setup creates the key", r.returncode == 0 and len(k) == 64 and (sd / "wiiu/CafeDeckPilot/key.txt").read_text() == k + "\n", r)
r = cli("setup", str(sd)); check("setup keeps the key", json.loads(cfg.read_text())["key"] == k, r)
print(n, "tests passed")
