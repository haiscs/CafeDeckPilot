<p align="center">
  <img src="icon/CafeDeckPilot.png" width="128" alt="CafeDeckPilot icon">
</p>

<h1 align="center">CafeDeckPilot</h1>

<p align="center">
  See and control your Wii U from your Windows PC, over your own network.
</p>

<p align="center">
  <img src="docs/screenshots/main.png" width="760" alt="CafeDeckPilot showing Mario Kart 8 on the TV of a real console, with the on-screen buttons and the activity list">
</p>

CafeDeckPilot shows the screen of your Wii U in a window, lets you press its buttons and touch its
screen with the mouse, opens your games, and lets you look inside the folders of the console.

It has two parts: a small **Aroma plugin** for the console and **one `.exe`** for the PC. Everything
the window does can also be done from the command line, so scripts and AI agents can use it too, and
you can watch in the window what they are doing.

> [!NOTE]
> You need a Wii U with [Aroma](https://aroma.foryour.cafe/) and a PC with **Windows 10 or 11,
> 64-bit**, both on the same local network.

> [!IMPORTANT]
> This is an unofficial fan project. It isn't made, endorsed or supported by Nintendo, by the Aroma
> team or by Anthropic.

<p align="center">
  <img src="icon/banner.png" width="420" alt="CafeDeckPilot, Aroma plugin">
</p>

---

## What it does

- shows the **GamePad** or **TV** picture, about once per second
- presses buttons and touches the GamePad screen from the window; the command line also moves the sticks
- opens installed games and apps, from the console storage, a USB drive or a disc
- goes back to the Wii U Menu, restarts and turns off the console; the window always asks twice
- explores the internal drives (`slc`, `mlc`, `usb`, `slccmpt`), the disc and the SD card, **read-only**, and explains what the system folders are
- copies files and folders from the console to the PC
- saves full-quality captures as JPEG
- lists everything done to the console, who asked for it and how it ended
- has a complete command line for scripts and AI agents
- only answers to PCs that have your key, and encrypts everything between them
- asks on the console before updating the plugin, and can let the PC only watch
- has the [13 languages of the Wii U](#languages) inside the `.exe`, and picks the one your console uses
- draws with Direct2D in software: no OpenGL, no Vulkan, nothing else to install

---

## Getting started

### 1. Download it

**[Download the latest version](https://github.com/haiscs/CafeDeckPilot/releases/latest)**: get
`CafeDeckPilot-1.2.0.zip` and unzip it. Inside are the plugin (`CafeDeckPilot.wps`) and the program
for the PC (`CafeDeckPilot.exe`). There is no installer, it doesn't need administrator rights, and
there is nothing else to download: no Rust, no Python, no Visual C++ Redistributable.

### 2. Copy the plugin

Copy `CafeDeckPilot.wps` to this folder of your SD card:

```
sd:/wiiu/environments/aroma/plugins/
```

### 3. Create your key

Put `CafeDeckPilot.exe` in a folder of its own. With the SD card still in the PC, open PowerShell in
that folder and run this, with the letter of your SD card:

```powershell
.\CafeDeckPilot.exe setup D:
```

This creates a random key and saves it in two places: next to the `.exe` (`config.json`, encrypted by
Windows) and on the SD card (`wiiu/CafeDeckPilot/key.txt`). Don't share either file.

The `.exe` isn't signed, so Windows SmartScreen may warn you the first time. Click **More info** and
then **Run anyway**.

### 4. Turn on the console

Put the SD card back and start Aroma. A message on the screen shows `CafeDeckPilot` and the address
of the console.

### 5. Find it

Open `CafeDeckPilot.exe` and click **Find console**. If Windows Firewall asks, allow private networks.

That's it: the screen of your console shows up in the window.

Coming from an earlier version? See [Updating](docs/USER_GUIDE.md#updating).

---

## The window

- **Screen**: pick *GamePad* or *TV*. Click the GamePad picture to touch that point. *Live* turns the
  automatic picture on or off, the camera button saves a capture and
  the folder button opens your captures.
- **Buttons**: the ones on the GamePad, except HOME and the sticks.
- **Activity**: what is happening now and everything done before, with errors explained.
- **Apps**: what is installed. The first click asks, the second one opens it. *Sort by* and *Group by* arrange
  the list by type: open now, USB drive, game disc or console storage. Click the title of a group to close or open it.
- **Files**: the drives of the console. The first click on a file asks, the second one copies it to the PC.
- **Log**: the log of the plugin, always in English.

<p align="center">
  <img src="docs/screenshots/homebrew.png" width="760" alt="The Homebrew folder of the Wii U Menu on the GamePad, opened from the PC">
</p>

<p align="center">
  <img src="docs/screenshots/files.png" width="760" alt="Files tab with the drives of the console and what each one is">
</p>

<p align="center">
  <img src="docs/screenshots/apps.png" width="760" alt="Apps tab with the installed games grouped by type">
</p>

Every picture on this page was taken with a real console. The only edit is the blurred network address.

It follows the light or dark theme of Windows, works with the keyboard (`Tab`, `Enter`, `Esc`) and
fits in 800×600.

---

## Languages

CafeDeckPilot was designed so that, in theory, **every language you can choose on a Wii U is already
inside the `.exe`**. There are no language packs, nothing to download and nothing to set up: if your
console speaks it, the window should too.

| Language | Regional variants | Code |
|---|---|---|
| English | United States | `en-US` |
| | United Kingdom | `en-GB` |
| French (Français) | Canada | `fr-CA` |
| | France | `fr-FR` |
| German (Deutsch) | | `de` |
| Italian (Italiano) | | `it` |
| Dutch (Nederlands) | | `nl` |
| Portuguese (Português) | Brazil | `pt-BR` |
| | Portugal | `pt-PT` |
| Russian (Русский) | | `ru` |
| Spanish (Español) | Latin America | `es-419` |
| | Spain | `es-ES` |
| Japanese (日本語) | | `ja` |

**How it picks one**

- The plugin reads the language of the console and its region, and the window changes to it on its own.
  The region decides the variant: *Español* is Latin American on an American console and European on a
  European one.
- To use another one, click the globe button. *Same as the console* goes back to the automatic choice.
- The messages the plugin shows on the console use the same languages.
- If the console uses any other language, the window is in English.

<p align="center">
  <img src="docs/screenshots/languages.png" width="760" alt="List with the 13 languages, with Same as the console selected">
</p>

**Why "in theory"**

- The translations were made with AI and native speakers haven't reviewed them yet.
- The automatic change has been seen on a real console with English (United States) and Spanish (Latin
  America). The rest were tested with the simulator, and automatic checks make sure that no text is
  missing or doesn't fit.

Corrections are very welcome: see [Translating](docs/TRANSLATING.md). The command line and the logs
are always in English.

---

## Command line and AI agents

```powershell
.\CafeDeckPilot.exe status
.\CafeDeckPilot.exe titles
.\CafeDeckPilot.exe launch 0005000010101d00
.\CafeDeckPilot.exe press A
.\CafeDeckPilot.exe touch 640 360
.\CafeDeckPilot.exe shot gamepad -o screen.jpg
.\CafeDeckPilot.exe note "Checking that the game starts"
```

Any agent that can run commands and look at an image can use the console: capture, decide, press and
capture again. The window shows each step with the name of who asked for it, and `note` lets the agent
explain what it is doing.

**AI can make mistakes**, so watch what it does and back up your saves first: see
[examples and recommendations](docs/AI_INSTRUCTIONS.md#ai-can-make-mistakes).

To start quickly, copy the [recommended instructions for AI](docs/AI_INSTRUCTIONS.md). Every command is in
the [user guide](docs/USER_GUIDE.md#command-line).

---

## Is it safe?

- **Only your PC.** Nothing works without your key, and the key never travels over the network.
  Connections from outside a private network are rejected.
- **Encrypted.** Nobody else on your network can see the pictures, files and commands going by, change
  them or repeat them. It uses the [Noise](https://noiseprotocol.org) protocol, with new keys for each connection.
- **The console has the last word.** An update of the plugin has to be accepted on the GamePad. After one
  hour without any PC, control is paused until you allow it there. And you can let the PC only watch.
- **Your key is encrypted on the PC** for your Windows user, so a copy of `config.json` is useless elsewhere.
- **Internal files are read-only.** The plugin has no command to write, delete or rename them. On the
  SD card it writes only its log, its settings and its own updates.
- **Accounts and keys stay on the console.** Their folders can be listed, but not copied.
- **System Settings and System Transfer are view-only**, because the console can be formatted there.
- **No telemetry and no internet.** The PC only talks to your console.

> [!WARNING]
> **Don't leave an FTP server running on the console.** FTP lets anybody on your network read the SD card,
> and your key is there. Turn it on only while you use it. Don't open port 4810 on your router either.

What it can't stop: a virus already running on your PC with your user can use CafeDeckPilot like you do.
More details, and how to report a problem, in [Security](SECURITY.md).

Homebrew always carries some risk. Make a NAND backup first, and use this at your own risk.

---

## Things to know

- It is made for controlling the console, not for playing from the PC: the picture refreshes about once
  per second and has no sound.
- A few games freeze when their screen is captured (*Nano Assault Neo* and *The Cave*), so capture is
  blocked there.
- Some homebrew apps draw their screen in a way that can't be captured, such as Aroma Updater, SaveMii,
  Dumpling and HB App Store. Buttons still reach them.
- The menu of Aroma plugins doesn't receive the buttons pressed from the PC.
- The console can't be turned on over the network.
- One command runs at a time: the window and the command line take turns.

### What has been tested

Checked on **one** American console (system 5.5.6) with Aroma: connection, captures of both screens,
buttons, touch, the left stick, opening apps, menu, restart, turning it off, the file explorer, copies, updating the
plugin and the language detection with a console in Latin American Spanish and in English. Also the encrypted
connection, attacks from the same network with and without the key, view only and the pause.

Inside games, only captures and a button press on the title screen of *Mario Kart 8* were checked.

Not checked on a real console yet: holding L, R and + by hand to accept (it was tested with a special
version of the plugin that pretends to be the GamePad), the other languages (tested with the simulator), the effect of the
right stick, playing a whole game from the PC, control with the GamePad turned off, game discs, and
European and Japanese consoles. If you try any of these, please open an issue and tell how it went.

---

## Documentation

- **[User guide](docs/USER_GUIDE.md)**: every command, settings, logs, updating, uninstalling and problems.
- **[Recommended instructions for AI](docs/AI_INSTRUCTIONS.md)**: which AI to use, the text to give it, and what can go wrong.
- **[Architecture](docs/ARCHITECTURE.md)**: how it's built, and the protocol.
- **[Testing](docs/TESTING.md)**: the simulator and what the tests cover.
- **[Translating](docs/TRANSLATING.md)**: how to fix or add a language.
- **[Security](SECURITY.md)**: what it protects, what it doesn't, and how to report a problem in private.
- **[Changelog](CHANGELOG.md)**: what changed in each version.

---

## Building from source

> [!NOTE]
> **You don't need any of this to use CafeDeckPilot.** The [download](https://github.com/haiscs/CafeDeckPilot/releases/latest)
> is ready to use and only needs Windows. This section is for people who want to change the code and
> build it themselves.

```powershell
git clone https://github.com/haiscs/CafeDeckPilot.git
cd CafeDeckPilot
```

**To build the `.exe`** you need [Rust](https://rustup.rs) and [Python 3](https://www.python.org), which adds
the icon and the version details. The finished `.exe` doesn't use either of them. Visual Studio isn't needed.

```powershell
.\app\build.ps1
```

**To build the plugin** you need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with these packages:

```bash
pacman -S wiiu-dev ppc-libjpeg-turbo
```

It also needs the libraries [WUPS](https://github.com/wiiu-env/WiiUPluginSystem),
[libmocha](https://github.com/wiiu-env/libmocha),
[libnotifications](https://github.com/wiiu-env/libnotifications) and
[libmappedmemory](https://github.com/wiiu-env/libmappedmemory), installed with `make install`.
The [Dockerfile](plugin/Dockerfile) has the exact versions used by the automatic builds.

```powershell
.\plugin\build.ps1
```

Both files end up ready to use: `CafeDeckPilot.exe` in the main folder and `plugin\CafeDeckPilot.wps`.

---

## Thanks

- [Aroma](https://aroma.foryour.cafe/) and [wiiu-env](https://github.com/wiiu-env), by Maschell and contributors.
- [ScreenshotWUPS](https://github.com/wiiu-env/ScreenshotWUPS), by Maschell: the capture follows its method.
- [devkitPro](https://devkitpro.org) and [wut](https://github.com/devkitPro/wut).

Similar projects worth a look: [Titiritero](https://github.com/iCleyvin/titiritero) (control from the
browser of a phone), [Wii U Remote](https://github.com/lousyphreak/wiiu-remote-mcp) (MCP server for AI),
[Cafe Debug](https://github.com/sunryze-git/cafe-debug) (debugging tools) and
[Vanilla](https://github.com/vanilla-wiiu/vanilla) (a GamePad in software, made for playing).

## License

CafeDeckPilot is released under the [GNU GPL v3](LICENSE). The libraries it includes and their licenses
are in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

Made by **Hailey_SS** ([@haiscs](https://github.com/haiscs)), with Claude (Anthropic's AI assistant)
helping on the code, tests, translations and docs. Wii U is a trademark of Nintendo.
