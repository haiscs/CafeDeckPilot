# Security

CafeDeckPilot controls a console over the network, so security problems matter. Only the latest version
gets fixes.

## Reporting a problem

Please **don't open a public issue** for a security problem. Use
[Report a vulnerability](https://github.com/haiscs/CafeDeckPilot/security/advisories/new) instead: only
the maintainer can read it. Say which version you use, what happens and how to repeat it.

Never include your `config.json`, `key.txt`, `otp.bin`, `seeprom.bin` or any other file with keys.

## What it protects, and what it doesn't

- Commands and replies are signed with your key, and old ones can't be replayed.
- Only addresses of private networks can connect.
- Nothing is encrypted: somebody inside your network could see the pictures and files going by.
- Whoever has your key can control the console. If you think somebody has it, delete `config.json` and
  `wiiu/CafeDeckPilot/key.txt`, and run `setup` again.

The protocol is described in [Architecture](docs/ARCHITECTURE.md#protocol-wub1).
