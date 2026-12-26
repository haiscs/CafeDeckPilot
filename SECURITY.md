# Security

CafeDeckPilot controls a console over the network, so security problems matter. Only the latest version
gets fixes.

## Reporting a problem

Please **don't open a public issue** for a security problem. Use
[Report a vulnerability](https://github.com/haiscs/CafeDeckPilot/security/advisories/new) instead: only
the maintainer can read it. Say which version you use, what happens and how to repeat it.

Never include your `config.json`, `key.txt`, `otp.bin`, `seeprom.bin` or any other file with keys.

## What it protects

- The PC and the console prove to each other that they have your key before anything else. The key never travels.
- Everything is encrypted, and any message that was changed, repeated, lost or held back closes the connection. The keys
  are new for each connection: a recording of the traffic can't be read later, not even with your key.
- Only addresses of private networks can connect. Those without the key have five seconds in total and few places, so
  they can't block the console by leaving connections open.
- An update of the plugin has to be accepted on the GamePad. The PC can't press those buttons.
- After a while without any PC, control is paused until somebody allows it on the GamePad.
- On the PC, the key is encrypted for your Windows user (DPAPI).

## What it doesn't

- **The SD card has the key as it is**, in `wiiu/CafeDeckPilot/key.txt`. Whoever can read the card has it: somebody who
  takes the card, or anybody on your network **while an FTP server is running on the console**.
- **A program running on your PC with your user** can use CafeDeckPilot like you do. If you only want to watch, choose
  *View only* on the console.
- Somebody on your network can tell that you are using CafeDeckPilot, when, and more or less how much data goes by.
- The console is as safe as the rest of its homebrew: another plugin or app can do anything on it.
- No independent expert has reviewed it yet. It doesn't invent its own encryption: it uses the
  [Noise](https://noiseprotocol.org) protocol with [snow](https://github.com/mcginty/snow) on the PC and
  [Monocypher](https://monocypher.org) on the console, and the tests check both sides with the published examples.

If you think somebody has your key, put the SD card in the PC and run `setup D: --new-key`.

Versions before 1.2.0 don't encrypt the connection. The protocol is described in
[Architecture](docs/ARCHITECTURE.md#protocol-wub2).
