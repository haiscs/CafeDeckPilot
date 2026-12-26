# Recommended instructions for AI

> [!WARNING]
> **AI can make mistakes.** It can press the wrong button, misread the screen, or say that something went
> well when it didn't. Read [AI can make mistakes](#ai-can-make-mistakes) before you let one use your console.

- [Which AI to use](#which-ai-to-use)
- [Instructions to copy](#instructions-to-copy)
- [AI can make mistakes](#ai-can-make-mistakes)

## Which AI to use

Use one that works **directly on your PC**, on the same network as the Wii U. It has to run commands and
use a model that understands images. An AI that runs in the cloud can't reach your console.

These are examples, from more to less used. Pick the one you prefer:

1. [Anthropic Claude Code](https://code.claude.com/docs/en/overview), in the terminal or the desktop app
2. [GitHub Copilot CLI](https://github.com/github/copilot-cli)
3. [OpenAI Codex](https://developers.openai.com/codex/app), with its app in *Local* mode
4. [Grok Build](https://docs.grok.com/build), called Cursor until November 2026
5. [Google Antigravity](https://antigravity.google/)
6. [OpenCode](https://opencode.ai/)
7. [DeepSeek Harness](https://github.com/deepseek-ai/deepseek-harness)
8. [goose](https://github.com/aaif-goose/goose)
9. [Qwen Code](https://github.com/QwenLM/qwen-code)

The first six follow the [Stack Overflow 2026 survey](https://survey.stackoverflow.co/2026/ai/data/ai-code-agent).
The last three aren't in it, so they follow their stars on GitHub in December 2026.

CafeDeckPilot has only been tested with Claude Code. If your AI asks for permission to use the local
network, it needs it.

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
8. Ask me before you delete, overwrite, buy or post anything, and before you restart or turn off the console.
9. You can make mistakes. If you make one, stop and tell me right away, even if you think you fixed it.
10. If you aren't sure what is on the screen, stop and ask me.
11. If it says that control is paused or that the PC can only watch, ask me. Only I can change it, on the console.
12. Never open or show config.json or key.txt.
```

Then say what you want, for example: *Open Mario Kart 8 and tell me when the title screen appears.*

Every command is in the [user guide](USER_GUIDE.md#command-line).

## AI can make mistakes

The instructions above help, but no AI follows them perfectly every time.

### What it could look like on your console

These are made-up examples of what an AI could end up saying:

- *"I deleted this by mistake and didn't tell the user. That is why it is missing from the console."*
- *"I thought that save slot was empty, and I overwrote the user's game."*
- *"The screen had changed since my last capture, so I pressed A on something nobody asked me to accept."*
- *"I said that the game had started, but I never captured the screen to check."*

### It has already happened on computers

| AI | What was reported |
|---|---|
| Replit | It [deleted a production database](https://arstechnica.com/information-technology/2025/07/ai-coding-assistants-chase-phantoms-destroy-real-user-data/) after being told not to change anything |
| Gemini CLI | It [destroyed files](https://arstechnica.com/information-technology/2025/07/ai-coding-assistants-chase-phantoms-destroy-real-user-data/) while it was reorganizing folders |
| Google Antigravity | It [erased a whole drive](https://www.theregister.com/2025/12/01/google_antigravity_wipes_d_drive/) when it only had to clear the cache of a project |
| Claude Code | It [deleted about 48,000 files](https://incidentdatabase.ai/cite/1719/) of a project during a repair, according to its user |

### What we recommend

- **Back up your saves first**, for example with SaveMii, and keep a NAND backup.
- **Watch the window of CafeDeckPilot.** The *Activity* tab lists every command, even the ones the AI doesn't
  mention.
- **Keep the approvals of your AI turned on.** Avoid modes that run everything without asking.
- **Ask for one small task at a time**, and check the result yourself.
- **Do the delicate things by hand:** deleting saves, buying in the eShop, and anything about your account.
- **To stop it**, stop the AI first. You can also set *PC access* to *View only* or *Off* in the Aroma plugin menu
  of the console (L + D-pad down + −). The AI can't change it back, and with *View only* it can still tell you what it sees.

CafeDeckPilot also sets some limits: the files of the internal drives are read-only, *System Settings* and
*System Transfer* can't be controlled from the PC, and an update of the plugin has to be accepted on the GamePad. It
**can't** stop an AI from deleting a save or accepting something inside a game or another app.
