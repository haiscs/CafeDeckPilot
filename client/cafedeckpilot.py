#!/usr/bin/env python3
"""CafeDeckPilot: control a Wii U over the local network. For Windows, Linux and macOS.

It needs the package "cryptography": pip install cryptography (or python3-cryptography from your Linux distribution).

  cafedeckpilot.py setup D: [--new-key]   copy the key to the SD card; if there is none yet, create it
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
import argparse, concurrent.futures, hashlib, hmac, ipaddress, json, os, re, secrets, socket, struct, sys, time
from pathlib import Path

try:
    from cryptography.exceptions import InvalidTag
    from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
    from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
except ImportError:
    sys.exit("Error: the package 'cryptography' is missing. Install it with: pip install cryptography")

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
    if os.name != "nt":
        CONFIG.chmod(0o600)


def windows_protect(data, undo=False):
    """Encrypts for the current Windows user, or the other way around. The same thing the .exe does."""
    import ctypes
    from ctypes import wintypes

    class Blob(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("data", ctypes.POINTER(ctypes.c_char))]

    source, out = Blob(len(data), ctypes.create_string_buffer(data, len(data))), Blob()
    call = ctypes.windll.crypt32.CryptUnprotectData if undo else ctypes.windll.crypt32.CryptProtectData
    if not call(ctypes.byref(source), None, None, None, None, 1, ctypes.byref(out)):
        return None
    result = ctypes.string_at(out.data, out.size)
    ctypes.windll.kernel32.LocalFree(out.data)
    return result


def get_key(cfg):
    if "protected_key" in cfg:
        data = windows_protect(bytes.fromhex(cfg["protected_key"]), undo=True) if os.name == "nt" else None
        if not data:
            raise BridgeError("the key belongs to another Windows user or PC: run 'setup' again with the SD card")
        return data.decode()
    if "key" not in cfg:
        raise BridgeError("the key is missing: run 'setup' first")
    return cfg["key"]


def set_key(cfg, key):
    if os.name == "nt":
        cfg.pop("key", None)
        cfg["protected_key"] = windows_protect(key.encode()).hex()
    else:
        cfg["key"] = key


class Noise:
    """Noise_NNpsk0_25519_ChaChaPoly_SHA256, the side that starts (https://noiseprotocol.org)."""

    def __init__(self, shared, prologue, secret=None):
        self.hash = self.chain = hashlib.sha256(b"Noise_NNpsk0_25519_ChaChaPoly_SHA256").digest()
        self.secret = X25519PrivateKey.from_private_bytes(secret) if secret else X25519PrivateKey.generate()
        self.mix_hash(prologue)
        self.chain, mixed, self.key = self.expand(shared, 3)
        self.mix_hash(mixed)

    def mix_hash(self, data):
        self.hash = hashlib.sha256(self.hash + data).digest()

    def expand(self, data, outputs=2):
        key, out = hmac.digest(self.chain, data, "sha256"), [b""]
        for i in range(outputs):
            out.append(hmac.digest(key, out[-1] + bytes([i + 1]), "sha256"))
        return out[1:]

    @staticmethod
    def nonce(count):
        return struct.pack("<4xQ", count)

    def hello(self, content=b""):
        public = self.secret.public_key().public_bytes_raw()
        self.mix_hash(public)
        self.chain, self.key = self.expand(public)
        sealed = ChaCha20Poly1305(self.key).encrypt(self.nonce(0), content, self.hash)
        self.mix_hash(sealed)
        return public + sealed

    def answer(self, message):
        self.mix_hash(message[:32])
        self.chain, self.key = self.expand(message[:32])
        self.chain, self.key = self.expand(self.secret.exchange(X25519PublicKey.from_public_bytes(message[:32])))
        content = ChaCha20Poly1305(self.key).decrypt(self.nonce(0), message[32:], self.hash)
        send, receive = self.expand(b"")
        self.sender, self.receiver, self.sent, self.received = ChaCha20Poly1305(send), ChaCha20Poly1305(receive), 0, 0
        return content

    def seal(self, data):
        self.sent += 1
        return self.sender.encrypt(self.nonce(self.sent - 1), data, None)

    def open(self, data):
        self.received += 1
        return self.receiver.decrypt(self.nonce(self.received - 1), data, None)


def shared_key(key):
    return hmac.digest(key.encode(), b"CafeDeckPilot WUB2", "sha256")


class Bridge:
    """Encrypted connection (WUB2 protocol, explained in docs/ARCHITECTURE.md)."""

    def __init__(self, host, key, port=PORT):
        try:
            self.sock = socket.create_connection((host, port), timeout=5)
        except OSError as e:
            raise BridgeError(f"no connection with the console at {host}:{port} ({e})")
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.end = time.monotonic() + 5
        greeting = self.read(38)
        if greeting.startswith(b"WUB1 "):
            raise BridgeError("the plugin on the console is too old: copy the new CafeDeckPilot.wps to the SD card")
        if not re.fullmatch(rb"WUB2 [0-9a-f]{32}\n", greeting):
            raise BridgeError("what answered is not CafeDeckPilot")
        self.noise = Noise(shared_key(key), greeting)
        self.write(self.noise.hello(os.urandom(32)))
        try:
            self.noise.answer(self.frame())
        except InvalidTag:
            raise BridgeError("the response is not authentic")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.sock.close()

    def read(self, size):
        """The time limit is for the whole message, even if it arrives drop by drop."""
        data = b""
        while len(data) < size:
            try:
                self.sock.settimeout(max(self.end - time.monotonic(), 0.001))
                part = self.sock.recv(min(size - len(data), 65536))
            except ConnectionError:
                part = b""
            except OSError as e:
                raise BridgeError(f"the console stopped responding ({e})")
            if not part:
                raise BridgeError("the console closed the connection (different key, or an app is closing)")
            data += part
        return data

    def frame(self):
        return self.read(struct.unpack(">H", self.read(2))[0])

    def write(self, data):
        try:
            self.sock.settimeout(max(self.end - time.monotonic(), 0.001))
            self.sock.sendall(struct.pack(">H", len(data)) + data)
        except OSError as e:
            raise BridgeError(f"the connection was lost ({e})")

    def send(self, kind, data):
        parts = [data[i:i + 16380] for i in range(0, len(data), 16380)] or [b""]
        for i, part in enumerate(parts):
            plain = struct.pack(">cBH", kind, i == len(parts) - 1, len(part)) + part
            self.write(self.noise.seal(plain + bytes(-len(plain) % 256)))

    def call(self, command, body=b"", timeout=30):
        self.end = time.monotonic() + timeout
        self.send(b"C", command.encode())
        if body:
            self.send(b"F", body)
        out, last = [], False
        while not last:
            try:
                plain = self.noise.open(self.frame())
            except InvalidTag:
                raise BridgeError("the response is not authentic")
            kind, last, size = struct.unpack(">cBH", plain[:4])
            out.append(plain[4:4 + size])
        data = b"".join(out)
        if kind != b"R":
            raise BridgeError(data.decode("utf-8", "replace"))
        return data

    def json(self, command, **kw):
        return json.loads(self.call(command, **kw))


def connect():
    cfg = load()
    key = get_key(cfg)
    if "host" not in cfg:
        raise BridgeError("the console address is not known yet: run 'find'")
    return Bridge(cfg["host"], key, cfg.get("port", PORT))


def setup(drive, new=False):
    root = Path(drive if drive.endswith(("\\", "/")) else drive + "/")
    if not (root / "wiiu/environments/aroma/plugins").is_dir():
        raise BridgeError(f"{root} does not look like the SD card of a Wii U with Aroma")
    cfg, path = load(), root / "wiiu/CafeDeckPilot/key.txt"
    try:
        own = get_key(cfg)
    except BridgeError:
        own = None
    # The card decides: the other PCs that use it must still be able to connect
    card = path.read_text("ascii", "replace").strip() if path.exists() else ""
    card = card if re.fullmatch("[0-9a-f]{64}", card) else None
    key = not new and (card or own) or secrets.token_hex(32)
    path.parent.mkdir(exist_ok=True)
    path.write_text(key + "\n", "ascii")
    set_key(cfg, key)
    save(cfg)
    if not new and card and card != own:
        print("This PC now uses the key that was on the SD card. To create a new one, add --new-key.")
    else:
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
                return host if s.recv(64).startswith(b"WUB") else None
        except OSError:
            return None

    hosts = [str(h) for h in ipaddress.ip_network(ip + "/24", strict=False).hosts() if str(h) != ip]
    with concurrent.futures.ThreadPoolExecutor(64) as pool:
        found = [h for h in pool.map(probe, hosts) if h]
    for host in found:
        time.sleep(0.3)
        try:
            with Bridge(host, get_key(cfg)) as b:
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
    q = sub.add_parser("setup")
    q.add_argument("drive")
    q.add_argument("--new-key", action="store_true")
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
        return setup(a.drive, a.new_key)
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
            if b.json("status quiet").get("view_reason") != "setting":
                print("Accept it on the console: hold L, R and + on the GamePad. You have one minute.", file=sys.stderr, flush=True)
            b.call(f"update {len(data)} {hashlib.sha256(data).hexdigest()}", data, timeout=150)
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
