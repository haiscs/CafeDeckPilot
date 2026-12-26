# Changelog

All notable changes to CafeDeckPilot. Versions follow [Semantic Versioning](https://semver.org).

## [1.2.0] - 2026-12-26

A security update. **Update both parts together**, the program and the plugin: see
[how to do it](docs/USER_GUIDE.md#updating).

- **Encrypted connection**: nobody else on your network can see, change or repeat what goes by. It uses the
  Noise protocol, with new keys for each connection.
- **The console asks before updating the plugin**: hold L, R and + on the GamePad to accept.
- **View only**: in the Aroma plugin menu, *PC access* lets the PC control the console, only watch, or nothing.
- **Pause**: after one hour without any PC, control waits until somebody allows it on the GamePad. The time can be
  changed in the same menu.
- **The key is encrypted on the PC** for your Windows user. The one you have is converted on its own.
- `setup D: --new-key` creates a new key. Without it, `setup` uses the key of the SD card if there is one.
- Slow or silent connections can't block the console any more, and commands that were held back on the way
  are not accepted.
- A message on the console the first time each PC connects, and rejected connections are in the log.
- The Python client needs the package `cryptography`.

## [1.1.1] - 2026-12-26

- **Apps** tab: click the title of a group to close or open it. Closed groups are remembered.
- The plugin hasn't changed: it is still 1.0.0.

## [1.1.0] - 2026-12-26

- **Apps** tab: *Sort by* (name or type) and *Group by* (none or type). The types are open now, USB drive, game
  disc and console storage. The choice is remembered.
- The plugin hasn't changed: it is still 1.0.0, and there is no need to update it on the console.

## [1.0.0] - 2026-12-26

First public version.

- Windows window with the GamePad or TV picture, buttons, touch, activity, apps, files and log.
- Command line with every function, for scripts and AI agents.
- Opening an app checks that it really opened, and says what is open if it didn't.
- Read-only explorer of the internal drives, with copies to the PC.
- Aroma plugin with signed commands, its own log and remote updates.
- The 13 languages of the Wii U, following the one set on the console.
