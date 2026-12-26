# User guide

- [Command line](#command-line)
- [Files explorer](#files-explorer)
- [Settings](#settings)
- [Where everything is saved](#where-everything-is-saved)
- [Updating](#updating)
- [Turning it off and uninstalling](#turning-it-off-and-uninstalling)
- [Problems](#problems)

## Command line

`CafeDeckPilot.exe` without arguments opens the window. With arguments it runs one command and ends with
code `0`, or with `1` and an `Error:` line if it failed.

| Command | What it does |
|---|---|
| `setup D:` | Creates the key (or keeps the one you have) and copies it to the SD card |
| `find` | Finds the console on the network and saves its address |
| `status` | Running app, system version, GamePad battery and language, as JSON |
| `titles` | Installed games and apps, with their IDs |
| `launch <id> [--wait 75]` | Opens an installed game or app and checks that it really opened, for up to that many seconds. `--wait 0` doesn't check |
| `menu` / `reboot` / `shutdown` | Wii U Menu, restart, turn off |
| `press A [B ...] [--ms 100]` | Presses one or several buttons at once, for that many milliseconds |
| `stick l\|r <x> <y> [--ms 300]` | Moves a stick. Axes from -100 to 100; up is positive |
| `touch <x> <y> [--ms 100]` | Touches the GamePad screen, in 1280×720 coordinates |
| `shot [tv\|gamepad] [-o file.jpg]` | Saves a capture and prints its path |
| `ls [path]` | Lists a folder. Without a path, the drives |
| `tree <folder> [-n 300]` | Lists a folder and everything inside |
| `get <path>` | Copies a file or folder to the PC |
| `log [--sd D:] [-n 60]` | Log of the console, over the network or straight from the SD card |
| `note <text>` | Shows a message in the window |
| `update <plugin.wps>` | Sends a new version of the plugin |

Buttons: `A B X Y UP DOWN LEFT RIGHT L R ZL ZR PLUS MINUS HOME TV STICK_L STICK_R`.

`press`, `stick` and `touch` fail if the current screen isn't reading the GamePad, so you know the press
didn't arrive. They, and `launch`, `menu`, `reboot` and `shutdown`, don't ask twice from the command line.

GamePad captures are 854×480: multiply their coordinates by 1.5 to use them with `touch`.

### For AI agents and scripts

There is a text ready to copy in [Recommended instructions for AI](AI_INSTRUCTIONS.md).

- Set the environment variable `CAFEDECKPILOT_WHO` to show your own name in the activity. Claude Code is
  recognized automatically.
- Use `note` before each task, so the person watching knows what you are doing.
- `launch` ends when the app is open, or with an error if it isn't. After `menu` or `reboot` the connection is
  lost for a while: try `status` until it answers.
- In Git Bash, use `MSYS_NO_PATHCONV=1`; otherwise it changes the paths that start with `/`.

There is also a Python client, [`client/cafedeckpilot.py`](../client/cafedeckpilot.py), for Linux and
macOS. It uses only the standard library and has the same commands, except `ls`, `tree`, `get` and `note`. Its `launch` doesn't check that the app opened.
It has only been tested on Windows.

## Files explorer

| Drive | What it is |
|---|---|
| `/slc` | Base system |
| `/mlc` | Internal storage: games, saves and system |
| `/usb` | USB drive in Wii U format |
| `/slccmpt` | Storage of the Wii mode |
| `/disc` | Inserted disc |
| `/sd` | SD card |

Everything is read-only. Copies go to the `files` folder, with the same path they have on the console.

Never copied, because the connection isn't encrypted: accounts, security keys, certificates, licenses,
system settings, NAND backup files on the SD card (`otp.bin`, `slc.bin`…) and the key of CafeDeckPilot.

## Settings

`config.json`, next to the `.exe`:

| Field | What it is |
|---|---|
| `key` | Your private key. **Don't share it** |
| `host` | Address of the console. `find` fills it in |
| `port` | Optional. Only for testing: the plugin always uses 4810 |
| `language` | Language picked with the globe button. Without it, the window follows the console |
| `apps_sort`, `apps_group` | `type` if the *Apps* tab is sorted or grouped by type |
| `apps_closed` | Groups of the *Apps* tab that are closed |
| `console_language` | Last language seen on the console, used before connecting |

Language codes: `en-US en-GB fr-CA fr-FR de it nl pt-BR pt-PT ru es-419 es-ES ja`.

Environment variables: `CAFEDECKPILOT_CONFIG` (another `config.json`), `CAFEDECKPILOT_THEME` (`light` or
`dark`) and `CAFEDECKPILOT_WHO`.

A reserved address for the console on your router avoids having to find it again.

## Where everything is saved

On the PC, next to `config.json`:

| Folder | Contents |
|---|---|
| `captures` | Captures |
| `files` | Copies from the console |
| `logs` | `pc.log`, the activity shown in the window and the console logs you downloaded |

On the SD card, `wiiu/CafeDeckPilot/`: `key.txt`, `log.txt` (512 KB at most, plus an older one) and
`previous.wps`, the version before the last update.

Logs never contain the key. They do contain names of your games and folders: look before sharing them.

## Updating

**Program**: close the window and replace `CafeDeckPilot.exe`. Keep `config.json`: it has your key.

**Plugin**, only when the [changelog](../CHANGELOG.md) says it changed:

```powershell
.\CafeDeckPilot.exe update CafeDeckPilot.wps
.\CafeDeckPilot.exe reboot
```

The console checks the file before replacing the plugin and keeps the previous version. If the new one
didn't work, put the SD card in the PC and copy `wiiu/CafeDeckPilot/previous.wps` over
`wiiu/environments/aroma/plugins/CafeDeckPilot.wps`.

## Turning it off and uninstalling

- **Turn it off**: open the Aroma plugin menu on the console (L + D-pad down + −) → *CafeDeckPilot*.
- **Uninstall**: delete `wiiu/CafeDeckPilot`, `wiiu/environments/aroma/plugins/CafeDeckPilot.wps` and
  `wiiu/environments/aroma/plugins/config/cafedeckpilot.json` from
  the SD card, and the folder of the `.exe` on the PC. It leaves nothing in the Windows registry.

## Problems

**The console isn't found.** Check that it is on, in Wii U mode (not vWii) and on the same network as the
PC. Guest networks usually keep devices apart. `log --sd D:` shows whether the plugin started.

**"The key is missing".** Run `setup` with the SD card in the PC.

**The console closes the connection.** The key on the PC and the one on the SD card are different: run
`setup` again. It also happens for a moment while an app is closing.

**"The console drew nothing new on that screen".** Some screens stay still or use only one of the two
displays. Try the other one.

**The terminal shows the output late.** The `.exe` is a window program, so PowerShell doesn't wait for it.
Add `| Out-Host` to make it wait.
