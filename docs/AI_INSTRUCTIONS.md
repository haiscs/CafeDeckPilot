# Recommended instructions for AI

## Which AI to use

Use one that works **directly on your PC**, on the same network as the Wii U. It has to run commands and
look at images. For example:

- [OpenAI Codex](https://developers.openai.com/codex/app), with its app in *Local* mode
- [DeepSeek Harness](https://github.com/deepseek-ai/deepseek-harness)
- [Anthropic Claude Code](https://code.claude.com/docs/en/overview), in the terminal or the desktop app

These are only examples; CafeDeckPilot has been tested with Claude Code. An AI that runs in the cloud can't
reach your console. If yours asks for permission to use the local network, it needs it.

## Instructions to copy

Do the [setup](../README.md#getting-started) first. Then open the AI in the folder of `CafeDeckPilot.exe` and
paste this:

```text
Control my Wii U with CafeDeckPilot.exe, from this folder. Use only these commands:

.\CafeDeckPilot.exe status                         what is open now
.\CafeDeckPilot.exe titles                         installed games and apps, with their IDs
.\CafeDeckPilot.exe launch <id>                    open one of them
.\CafeDeckPilot.exe shot gamepad -o screen.jpg     capture the GamePad (or: shot tv)
.\CafeDeckPilot.exe press A                        press a button
.\CafeDeckPilot.exe touch 640 360                  touch the GamePad screen (1280x720)
.\CafeDeckPilot.exe menu                           go back to the Wii U Menu
.\CafeDeckPilot.exe note "What I am doing"         show me a message in the window

1. Run status first.
2. Use note before each task.
3. Capture the screen and look at it before you press or touch anything.
4. Press or touch once, then capture again to check what happened.
5. GamePad captures are 854x480. Multiply their coordinates by 1.5 for touch.
6. In PowerShell, add "| Out-Host" to each command so it waits for the result.
7. If a command fails, tell me the error. Don't repeat it blindly.
8. Ask me before you restart or turn off the console.
9. Never open or show config.json or key.txt.
```

Then say what you want, for example: *Open Mario Kart 8 and tell me when the title screen appears.*

Keep the window of CafeDeckPilot open to watch each step. Every command is in the
[user guide](USER_GUIDE.md#command-line).
