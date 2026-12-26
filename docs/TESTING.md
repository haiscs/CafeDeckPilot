# Testing

Everything except capture, input and the system functions can be tested without a console: the simulator
compiles the **same** protocol, encryption, path and log code as the plugin. It is built with AddressSanitizer, so
any access out of place in the memory stops it.

The simulator needs the Visual Studio C++ build tools, Python 3 and one package. Build the `.exe` first.

```powershell
pip install cryptography
.\app\build.ps1
.\sim\build.ps1
```

`sim\build.ps1` builds the simulator and runs both suites:

- `test_protocol.py` (93 checks): the encryption against the published examples and against another library; wrong
  keys; messages that are altered, repeated, moved, lost, held back, of impossible sizes or sent drop by drop; many
  connections at once; random messages; what somebody who copies the traffic sees; damaged uploads; log rotation.
- `test_app.py` (115 checks): every kind of command of the `.exe`, file copies, blocked paths, names with
  spaces and accents, several commands at once, fake consoles, older plugins, view only and paused, the key and how
  it is saved, damaged settings, and that the key never gets into the logs.

To send more random messages, or others, set `FUZZ` (how many) and `SEED` before running `test_protocol.py`.

Encryption of the `.exe` against the published examples, and language checks (every text exists in every language, keeps its
placeholders and fits in the smallest window):

```powershell
cd app
cargo test
```

To look at the window without a console, start the simulator by hand and point a `config.json` at it:

```powershell
.\sim\build\sim.exe 48000 <64-character key> <folder> es-419
```

A file `access.txt` in that folder with `view` or `paused` shows how the window looks then.

Debug builds print `TRIMMED` for each text that doesn't fit.

## Automatic builds

Every push runs all of the above on Windows and builds the plugin with devkitPro on Linux
([`build.yml`](../.github/workflows/build.yml)). They don't replace trying it on a console: captures, buttons and
the system functions can only be checked there.
