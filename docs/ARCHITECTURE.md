# Architecture

```
 CafeDeckPilot.exe (Rust)                         CafeDeckPilot.wps (C++, Aroma plugin)
 ┌──────────────┐   activity.jsonl                ┌───────────────────────────────┐
 │ window       │◄──────────────┐                 │ server thread (TCP 4810)      │
 │  └ worker ───┼──┐            │   WUB1, signed  │  ├ capture  (GX2 hooks)       │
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
| `plugin/` | Aroma plugin |
| `sim/` | Simulator and tests, without a console |
| `client/` | Python client, also used by the tests |

## Protocol (WUB1)

One TCP connection at a time, on port 4810. Text lines ending in `\n`:

```
server → WUB1 <nonce>
client → <seq> <cnonce> <mac> <command> [args]     followed by the body, only in "update"
server → OK|ERR <length> <mac>                     followed by <length> bytes
```

- Command signature: `HMAC-SHA256(key, "C|nonce|cnonce|seq|command")`
- Reply signature: `HMAC-SHA256(key, "S|nonce|cnonce|seq|status|" + data)`
- `key` is the text of 64 hexadecimal characters; `seq` starts at 1 and goes up by one.

A new nonce for each connection and the sequence number stop old commands from being replayed. The body of
`update` is covered by its SHA-256, which is part of the signed command. A wrong signature closes the
connection without explanations, and a client that says nothing is dropped after 5 seconds.

Commands: `status`, `titles`, `log`, `shot`, `press`, `stick`, `touch`, `launch`, `menu`, `reboot`,
`shutdown`, `ls`, `stat`, `read`, `update`. With `quiet` at the end, queries are logged only if they fail.

## The plugin

- **Life cycle.** The server starts with each application and stops before it closes. That is why the
  connection drops for a moment when switching apps.
- **Capture.** It hooks the copy of the color buffer to the screen, makes its own copy with the GPU and
  compresses it as JPEG on the server thread, following the method of ScreenshotWUPS.
- **Input.** It adds buttons, sticks and touch to what `VPADRead` returns. A counter of readings tells
  whether the application was listening. Data is shared without a mutex, so games aren't slowed down.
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
- English is written in the code and is the key of each translation. Errors travel in English and are
  translated when shown, details included.
