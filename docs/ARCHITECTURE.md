# Architecture

```
 CafeDeckPilot.exe (Rust)                         CafeDeckPilot.wps (C++, Aroma plugin)
 ┌──────────────┐   activity.jsonl                ┌───────────────────────────────┐
 │ window       │◄──────────────┐                 │ server thread (TCP 4810)      │
 │  └ worker ───┼──┐            │ WUB2, encrypted │  ├ capture  (GX2 hooks)       │
 ├──────────────┤  ├─ bridge ───┼────────────────►│  ├ input    (VPADRead hook)   │
 │ command line ┼──┘            │                 │  ├ files    (FSA, read-only)  │
 └──────────────┴───────────────┘                 │  └ backend  (titles, power…)  │
                                                  └───────────────────────────────┘
```

## Folders

| Folder | Contents |
|---|---|
| `app/` | PC program. `ui` draws the window, `worker` talks to the console for it, `ops` has the commands, `bridge` the protocol, `i18n` the languages |
| `app/lang/` | Texts of the window |
| `plugin/` | Aroma plugin. `gate` is the waiting room, `noise` the encryption, `session` the commands, `guard` who may control. `lib/monocypher` is a library, without changes |
| `sim/` | Simulator and tests, without a console |
| `client/` | Python client, also used by the tests |

## Protocol (WUB2)

TCP, on port 4810. The console speaks first, with a line of text:

```
server → WUB2 <32 hexadecimal characters, different every time>\n
```

The rest is the [Noise protocol](https://noiseprotocol.org/noise.html), exactly as published:
`Noise_NNpsk0_25519_ChaChaPoly_SHA256`. The prologue is that whole line, and the pre-shared key comes from `key`, the text
of 64 hexadecimal characters:

```
psk = HMAC-SHA256(key, "CafeDeckPilot WUB2")
```

| Message | Content |
|---|---|
| client → server | length (2 bytes), temporary public key (32), 32 random bytes, encrypted, and tag (16) |
| server → client | length (2), temporary public key (32) and tag (16) |
| both, from then on | length (2), from 272 to 16400, encrypted part and tag (16) |

Numbers are big-endian. Once decrypted, each part has:

| Bytes | Content |
|---|---|
| 1 | Kind: `C` command, `F` file of `update`, `R` reply, `E` error |
| 1 | `1` in the last part, `0` if there are more |
| 2 | Size of the data in this part |
| up to 16380 | Data |
| the rest | Zeros up to a multiple of 256, so the exact size isn't seen |

After the first two messages both sides know that the other one has the key, and nobody else can work out the keys of
that connection, not even later with `key`. Each part has a number that isn't sent, so one that was changed, repeated,
lost or moved can't be decrypted and the connection is closed, without explanations.

**Time limits.** They are for the whole message, not for each byte, so sending it drop by drop doesn't help:

| Waiting for | Limit |
|---|---|
| Proof of having the key | 5 s |
| First command | 5 s |
| Next commands | 10 s |
| File of `update` | 60 s |
| Reply | 15 s, and 1 s more for each 64 KB |

**Waiting room.** Those that haven't proved to have the key wait at the same time, up to 8 and up to 3 from the same address;
when it is full, the oldest of the address with more connections leaves. Those with the key are served one by one.

**Random numbers.** The console mixes in a pool the random numbers of its system, 32 bytes from each PC and the clock. The
system only gives them to some applications, such as the Wii U Menu, so the plugin asks each time an application starts
until it gets them once. That is normally when the console turns on, before listening.

**Commands**: `status`, `titles`, `log`, `shot`, `press`, `stick`, `touch`, `launch`, `menu`, `reboot`,
`shutdown`, `ls`, `stat`, `read`, `update <size> <SHA-256>`. With `quiet` at the end, queries are logged only if they fail.

**Older plugins** (WUB1, up to 1.1.1) sign everything but don't encrypt it. The program only uses that protocol for `status`,
`update` and `reboot`, so a console that still has one can be updated.

## The plugin

- **Life cycle.** The server starts with each application and stops before it closes. That is why the
  connection drops for a moment when switching apps.
- **Capture.** It hooks the copy of the color buffer to the screen, makes its own copy with the GPU and
  compresses it as JPEG on the server thread, following the method of ScreenshotWUPS.
- **Input.** It adds buttons, sticks and touch to what `VPADRead` returns. A counter of readings tells
  whether the application was listening. Data is shared without a mutex, so games aren't slowed down.
- **Permission.** L, R and + are read from the GamePad before the buttons of the PC are added, and they only count if the hold
  starts after the question appears. That is how the console accepts an update or ends the pause.
- **Files.** A client with extra permissions exists only while a command runs. There is no code to write,
  delete or change permissions.
- **Language.** It reads `cafe.language` from the system and uses the console region to choose the variant
  (for example, *Español* is `es-419` in America and `es-ES` in Europe). It is sent in `status`.
- **Log.** Each command is written before it runs: if the console freezes, the last line says why.

## The window

- Software Direct2D render target on a GDI surface, and DirectWrite for text. DWM colors the title bar.
- Each paint draws the whole state and collects the clickable areas; there are no child controls.
- A separate thread does all the network work, so the window never freezes.
- The window and the command line share the activity through a file, and take turns with a system mutex.
- The key is saved with DPAPI, the encryption of Windows for each user.
- English is written in the code and is the key of each translation. Errors travel in English and are
  translated when shown, details included.
