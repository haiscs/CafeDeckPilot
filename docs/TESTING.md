# Testing

Everything except capture, input and the system functions can be tested without a console: the simulator
compiles the **same** protocol, signature, path and log code as the plugin.

The simulator needs the Visual Studio C++ build tools and Python 3. Build the `.exe` first.

```powershell
.\app\build.ps1
.\sim\build.ps1
```

`sim\build.ps1` builds the simulator and runs both suites:

- `test_protocol.py` (39 checks): SHA-256 and HMAC against Python's, wrong keys, altered, repeated or huge
  commands, timeouts, damaged uploads, log rotation.
- `test_app.py` (67 checks): every kind of command of the `.exe`, file copies, blocked paths, names with
  spaces and accents, several commands at once, a fake console, damaged settings, and that the key never
  gets into the logs.

Language checks (every text exists in every language, keeps its placeholders and fits in the smallest window):

```powershell
cd app
cargo test
```

To look at the window without a console, start the simulator by hand and point a `config.json` at it:

```powershell
.\sim\build\sim.exe 48000 <64-character key> <folder> es-419
```

Debug builds print `TRIMMED` for each text that doesn't fit.

## Automatic builds

Every push runs all of the above on Windows and builds the plugin with devkitPro on Linux
([`build.yml`](../.github/workflows/build.yml)). They don't replace trying it on a console: captures, buttons and
the system functions can only be checked there.
