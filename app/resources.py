"""Adds the icon, the manifest and the version details to the .exe (no resource compiler needed). Usage: resources.py <exe>"""
import ctypes, re, struct, sys
from ctypes import wintypes as t
from pathlib import Path

def png(n):
    """Up to 48 pixels the icon is a plain gamepad; from 64 up its screen shows a cup of coffee"""
    return (Path(__file__).parent.parent / "icon" / f"{n}.png").read_bytes()

MANIFEST = b"""<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
<trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>
<compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1"><application><supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/></application></compatibility>
<application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness></windowsSettings></application>
</assembly>"""

def version_info():
    v = re.search(r'^version = "(\d+)\.(\d+)\.(\d+)"', (Path(__file__).parent / "Cargo.toml").read_text("utf-8"), re.M).groups()
    pad = lambda b: b + b"\0" * (-len(b) % 4)
    z = lambda s: (s + "\0").encode("utf-16le")
    def block(key, value=b"", kids=(), text=False):
        head = pad(b"\0" * 6 + z(key))
        body = head + value
        for x in kids: body = pad(body) + x
        return struct.pack("<HHH", len(body), len(value) // (2 if text else 1), int(text)) + body[6:]
    n = [int(x) for x in v]
    hi, lo = n[0] << 16 | n[1], n[2] << 16
    fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, hi, lo, hi, lo, 0x3F, 0, 0x40004, 1, 0, 0, 0)
    name = "CafeDeckPilot"
    text = {"CompanyName": "Hailey_SS", "FileDescription": name, "FileVersion": ".".join(v), "InternalName": name,
            "LegalCopyright": "Copyright (C) 2026 Hailey_SS. GPL-3.0", "OriginalFilename": name + ".exe", "ProductName": name, "ProductVersion": ".".join(v)}
    table = block("040904b0", kids=[block(a, z(b), text=True) for a, b in text.items()], text=True)
    return block("VS_VERSION_INFO", fixed, [block("StringFileInfo", kids=[table], text=True),
                                            block("VarFileInfo", kids=[block("Translation", struct.pack("<HH", 0x409, 1200))], text=True)])

k = ctypes.WinDLL("kernel32", use_last_error=True)
k.BeginUpdateResourceW.restype = t.HANDLE
k.BeginUpdateResourceW.argtypes = [t.LPCWSTR, t.BOOL]
k.UpdateResourceW.argtypes = [t.HANDLE, ctypes.c_void_p, ctypes.c_void_p, t.WORD, ctypes.c_char_p, t.DWORD]
k.EndUpdateResourceW.argtypes = [t.HANDLE, t.BOOL]
def need(ok):
    if not ok: raise ctypes.WinError(ctypes.get_last_error())
    return ok
h = need(k.BeginUpdateResourceW(sys.argv[1], False))
sizes, group = [16, 20, 24, 32, 48, 64, 256], b""
for i, n in enumerate(sizes, 1):
    d = png(n)
    need(k.UpdateResourceW(h, 3, i, 0, d, len(d)))
    group += struct.pack("<BBBBHHIH", n & 255, n & 255, 0, 0, 1, 32, len(d), i)
group = struct.pack("<HHH", 0, 1, len(sizes)) + group
need(k.UpdateResourceW(h, 14, 1, 0, group, len(group)))
need(k.UpdateResourceW(h, 24, 1, 0, MANIFEST, len(MANIFEST)))
info = version_info()
need(k.UpdateResourceW(h, 16, 1, 0x409, info, len(info)))
need(k.EndUpdateResourceW(h, False))
