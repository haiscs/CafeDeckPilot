#!/usr/bin/env python3
"""CafeDeckPilot: control a Wii U over the local network. Python standard library only: works on Windows, Linux and macOS.

  cafedeckpilot.py setup D:            create the key and copy it to the SD card
  cafedeckpilot.py find                find the console on the network and save its address
  cafedeckpilot.py status | titles | menu | reboot | shutdown
  cafedeckpilot.py launch <id>
  cafedeckpilot.py press A [B ...] [--ms 100]
  cafedeckpilot.py stick l|r <x> <y> [--ms 300]      axes from -100 to 100
  cafedeckpilot.py touch <x> <y> [--ms 100]          GamePad screen in 1280x720
  cafedeckpilot.py shot [tv|gamepad] [-o file.jpg]
  cafedeckpilot.py update <plugin.wps>
  cafedeckpilot.py log [--sd D:]       console log, over the network or from the SD card
"""
import argparse, concurrent.futures, hashlib, hmac, ipaddress, json, os, secrets, socket, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONFIG = Path(os.environ.get("CAFEDECKPILOT_CONFIG", ROOT / "config.json"))
PORT = 4810
BUTTONS = dict(A=0x8000, B=0x4000, X=0x2000, Y=0x1000, LEFT=0x800, RIGHT=0x400, UP=0x200, DOWN=0x100, ZL=0x80, ZR=0x40,
               L=0x20, R=0x10, PLUS=8, MINUS=4, HOME=2, TV=0x10000, STICK_R=0x20000, STICK_L=0x40000)


class BridgeError(Exception):
    pass


def record(text):
    """PC log: what was asked, what the console answered and how long it took. It never includes the key."""
    try:
        path = CONFIG.parent / "logs" / "pc.log"
        path.parent.mkdir(exist_ok=True)
        if path.exists() and path.stat().st_size > 1024 * 1024:
            path.replace(path.with_suffix(".old.log"))
        with path.open("a", encoding="utf-8") as f:
            f.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {text}\n")
    except OSError as e:
        print(f"Warning: could not write the log ({e})", file=sys.stderr)


def load():
    return json.loads(CONFIG.read_text("utf-8")) if CONFIG.exists() else {}


def save(cfg):
    CONFIG.write_text(json.dumps(cfg, indent=2), "utf-8")


class Bridge:
    def __init__(self, host, key, port=PORT):
        self.key, self.seq = key.encode(), 0
        try:
            self.sock = socket.create_connection((host, port), timeout=5)
        except OSError as e:
            raise BridgeError(f"no connection with the console at {host}:{port} ({e})")
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.file = self.sock.makefile("rb")
        hello = self.line().split()
        if len(hello) != 2 or hello[0] != "WUB1":
            raise BridgeError("what answered is not CafeDeckPilot")
        self.nonce = hello[1]

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.file.close()
        self.sock.close()

    def line(self):
        try:
            data = self.file.readline(4096)
        except OSError as e:
            raise BridgeError(f"the console stopped responding ({e})")
        if not data.endswith(b"\n"):
            raise BridgeError("the console closed the connection (different key, or an app is closing)")
        return data.decode().strip()

    def mac(self, prefix, data=b""):
        return hmac.new(self.key, prefix.encode() + data, hashlib.sha256).hexdigest()

    def call(self, command, body=b"", timeout=30):
        self.seq += 1
        cnonce = secrets.token_hex(8)
        context = f"{self.nonce}|{cnonce}|{self.seq}"
        self.sock.settimeout(timeout)
        try:
            self.sock.sendall(f"{self.seq} {cnonce} {self.mac(f'C|{context}|{command}')} {command}\n".encode() + body)
        except OSError as e:
            raise BridgeError(f"the connection was lost ({e})")
        status, size, mac = self.line().split()
        data = self.file.read(int(size))
        if len(data) != int(size) or not hmac.compare_digest(mac, self.mac(f"S|{context}|{status}|", data)):
            raise BridgeError("the response is not authentic or arrived incomplete")
        if status != "OK":
            raise BridgeError(data.decode("utf-8", "replace"))
        return data

    def json(self, command, **kw):
        return json.loads(self.call(command, **kw))


def connect():
    cfg = load()
    if "key" not in cfg:
        raise BridgeError("the key is missing: run 'setup' first")
    if "host" not in cfg:
        raise BridgeError("the console address is not known yet: run 'find'")
    return Bridge(cfg["host"], cfg["key"], cfg.get("port", PORT))


def setup(drive):
    root = Path(drive if drive.endswith(("\\", "/")) else drive + "/")
    if not (root / "wiiu/environments/aroma/plugins").is_dir():
        raise BridgeError(f"{root} does not look like the SD card of a Wii U with Aroma")
    cfg = load()
    cfg.setdefault("key", secrets.token_hex(32))
    folder = root / "wiiu/CafeDeckPilot"
    folder.mkdir(exist_ok=True)
    (folder / "key.txt").write_text(cfg["key"] + "\n", "ascii")
    save(cfg)
    print("Key saved on the SD card and on the PC.")


def local_ip():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("192.0.2.1", 9))  # UDP: it only picks the interface, nothing is sent
        return s.getsockname()[0]


def find():
    cfg = load()
    ip = local_ip()
    if not ipaddress.ip_address(ip).is_private:
        raise BridgeError("this PC is not on a private local network")

    def probe(host):
        try:
            with socket.create_connection((host, PORT), timeout=1) as s:
                s.settimeout(2)
                return host if s.recv(64).startswith(b"WUB1 ") else None
        except OSError:
            return None

    hosts = [str(h) for h in ipaddress.ip_network(ip + "/24", strict=False).hosts() if str(h) != ip]
    with concurrent.futures.ThreadPoolExecutor(64) as pool:
        found = [h for h in pool.map(probe, hosts) if h]
    for host in found:
        time.sleep(0.3)
        try:
            with Bridge(host, cfg.get("key", "")) as b:
                info = b.json("status")
        except BridgeError:
            continue
        cfg["host"] = host
        save(cfg)
        return host, info
    raise BridgeError("the console was not found. Check that it is on, in Wii U mode and on this same network")


def show_log(data, lines):
    out = CONFIG.parent / "logs" / f"wiiu-{time.strftime('%Y%m%d-%H%M%S')}.log"
    out.parent.mkdir(exist_ok=True)
    out.write_bytes(data)
    print("\n".join(data.decode("utf-8", "replace").splitlines()[-lines:]))
    print(f"[full log in {out}]")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("setup").add_argument("drive")
    for name in ("find", "status", "titles", "menu", "reboot", "shutdown"):
        sub.add_parser(name)
    sub.add_parser("launch").add_argument("id")
    q = sub.add_parser("press")
    q.add_argument("buttons", nargs="+", type=str.upper, choices=BUTTONS)
    q.add_argument("--ms", type=int, default=100)
    q = sub.add_parser("stick")
    q.add_argument("side", choices="lr")
    q.add_argument("x", type=int)
    q.add_argument("y", type=int)
    q.add_argument("--ms", type=int, default=300)
    q = sub.add_parser("touch")
    q.add_argument("x", type=int)
    q.add_argument("y", type=int)
    q.add_argument("--ms", type=int, default=100)
    q = sub.add_parser("shot")
    q.add_argument("screen", nargs="?", default="tv", choices=("tv", "gamepad"))
    q.add_argument("-o", "--output")
    q.add_argument("-q", "--quality", type=int, default=85)
    sub.add_parser("update").add_argument("file")
    q = sub.add_parser("log")
    q.add_argument("--sd")
    q.add_argument("-n", "--lines", type=int, default=60)
    a = p.parse_args()

    if a.cmd == "setup":
        return setup(a.drive)
    if a.cmd == "find":
        host, info = find()
        return print(f"Console found at {host}\n{json.dumps(info, ensure_ascii=False)}")
    if a.cmd == "log" and a.sd:
        source = Path(a.sd.rstrip("\\/") + "/") / "wiiu/CafeDeckPilot/log.txt"
        if not source.exists():
            raise BridgeError(f"{source} does not exist: the plugin never got to write")
        return show_log(source.read_bytes(), a.lines)
    with connect() as b:
        if a.cmd == "log":
            show_log(b.call("log 524288"), a.lines)
        elif a.cmd == "titles":
            for t in sorted(b.json("titles", timeout=120), key=lambda t: t["name"].lower()):
                print(t["id"], t["on"].ljust(6), t["name"])
        elif a.cmd == "shot":
            data = b.call(f"shot {a.screen} {a.quality}")
            out = Path(a.output) if a.output else ROOT / "captures" / f"{time.strftime('%Y%m%d-%H%M%S')}-{a.screen}.jpg"
            out.parent.mkdir(exist_ok=True)
            out.write_bytes(data)
            print(out)
        elif a.cmd == "update":
            data = Path(a.file).read_bytes()
            b.call(f"update {len(data)} {hashlib.sha256(data).hexdigest()}", data, timeout=90)
            print("Plugin updated. It will be used after a restart (reboot).")
        else:
            command = {"launch": lambda: f"launch {a.id.lower()}",
                       "press": lambda: f"press {sum(BUTTONS[x] for x in set(a.buttons))} {a.ms}",
                       "stick": lambda: f"stick {a.side} {a.x} {a.y} {a.ms}",
                       "touch": lambda: f"touch {a.x} {a.y} {a.ms}"}.get(a.cmd, lambda: a.cmd)()
            result = b.json(command)
            if result.get("delivered") is False:
                raise BridgeError("the current screen did not read the GamePad: the press did not arrive")
            print(json.dumps(result, ensure_ascii=False) if result else "Done.")


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
        start, asked = time.time(), " ".join(sys.argv[1:])
        main()
        record(f"ok    {asked} ({time.time() - start:.2f} s)")
    except BridgeError as e:
        record(f"ERROR {asked} ({time.time() - start:.2f} s): {e}")
        sys.exit(f"Error: {e}")
    except Exception as e:
        record(f"CRASH {asked}: {type(e).__name__}: {e}")
        raise
