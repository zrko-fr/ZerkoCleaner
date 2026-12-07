<div align="center">

<img src="src/logo.png" width="96" alt="ZerkoCleaner logo">

# ZerkoCleaner

**Delete your own Discord messages. Fast, clean, one tiny .exe.**

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-4C8DFF?style=flat-square)
![C++](https://img.shields.io/badge/C%2B%2B17-native-3DD68C?style=flat-square)
![Size](https://img.shields.io/badge/size-~700%20KB-F5B544?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-A9A9B2?style=flat-square)

**English** · [Français](README.fr.md)

<img src="docs/demo.gif" width="860" alt="ZerkoCleaner demo">

### [⬇ Download the latest release](../../releases/latest)

</div>

---

## Why

Discord has no "delete all my messages" button. ZerkoCleaner does it for you, one channel or **every DM at once**, with a smooth native interface instead of a scary script.

## Features

- 🧹 **One channel or all your DMs** in a single run
- 💾 **Backup before delete**: every message is saved to a text file first
- 🧪 **Simulation mode**: see exactly what would go, nothing is touched
- 🔎 **Filters**: only messages containing a word, or between two dates
- 🐢 **Rate limits handled automatically**: it slows down when Discord asks, never gets stuck
- ⏸ **Pause, resume, stop** at any moment
- 🌍 **English and French**, switch with one click
- 📊 **Live progress, ETA, log and report export**
- 🪶 **Single ~700 KB .exe**: native C++ / Direct2D, no install, no runtime, no Python, no Electron

## Screenshots

| Ready | Running |
|---|---|
| ![Ready](docs/idle_en.png) | ![Running](docs/run_en.png) |
| **All DMs** | **Done** |
| ![All DMs](docs/dms_en.png) | ![Done](docs/done_en.png) |

## How to use

1. Download `ZerkoCleaner.exe` from [Releases](../../releases/latest) and run it.
2. Paste your **Discord token** (see below).
3. Choose **One channel** (paste the channel link or ID) or **All my DMs**.
4. Leave **Simulation** on for a first test run, then turn it off to really delete.
5. Click **Start simulation**, or **Delete my messages** when simulation is off.

Backups are written to `Documents\ZerkoCleaner\`.

<details>
<summary><b>How to get a channel ID</b></summary>

Discord → Settings → Advanced → turn on **Developer Mode**.
Then right-click any channel or DM → **Copy Channel ID**.
</details>

<details>
<summary><b>How to get your token</b></summary>

Open Discord in your browser, press `F12`, go to the **Network** tab, click any channel, select a request to `discord.com/api` and copy the `authorization` header.

> ⚠️ Your token is the key to your account. **Never share it with anyone.**
</details>

## Safety

- Your token is **never saved** to disk and only ever sent to `discord.com`.
- The tool only deletes **your own** messages.
- No telemetry, no network calls anywhere else. The full source is here, read it.

Windows SmartScreen may warn on first launch because the exe is not signed: click **More info → Run anyway**, or build it yourself.

## Build from source

Requires **Visual Studio 2022** with the *Desktop development with C++* workload.

```bat
git clone https://github.com/zrko-fr/ZerkoCleaner.git
cd ZerkoCleaner
build.bat
```

Output: `ZerkoCleaner.exe` in the repo root. Static CRT, x64.

## Disclaimer

Automating a user account ("self-bot") is against Discord's Terms of Service and can get your account banned. Use at your own risk. This project is not affiliated with or endorsed by Discord Inc.

## License

[MIT](LICENSE)
