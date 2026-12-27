# BSTTC - Better Stream Together Twitch Chat

An OBS plugin that shows your Twitch chat in OBS. During a Stream Together session with Shared Chat, it highlights the messages that were written in **your** channel.

- Your Twitch chat as an OBS dock
- Highlighting with your own colors, font size, bold, italic and outline
- A stats dock with the current viewers of every Stream Together channel
- BetterTTV, 7TV and FrankerFaceZ emotes, off by default

The plugin's buttons are in German. This guide shows the translation next to each one.

## Setup

You need Windows 10 or 11 (64-bit) and OBS Studio 32.1.2 or newer.

### 1. Install

1. Close OBS.
2. Download `bsttc-1.0.1-windows-x64.zip` from the [latest release](https://github.com/bruunooh/BSTTC/releases/latest).
3. Press `Windows` + `R`, enter `C:\ProgramData\obs-studio` and press Enter.
4. Open the `plugins` folder. If there is none, create it.
5. Extract the ZIP into it. This file must now exist:

   ```text
   C:\ProgramData\obs-studio\plugins\bsttc\bsttc.dll
   ```

**Did you use an older version?** Also delete `bsttc.dll` and `WebView2Loader.dll` from `C:\Program Files\obs-studio\obs-plugins\64bit`, and `WebView2Loader.dll` from the `bsttc` folder. OBS loads only one copy of a plugin, and it could be the old one.

### 2. Show your chat

1. Start OBS and open **Tools > BSTTC**.
2. Click **Kanal festlegen** (set channel) and enter your Twitch name.
3. Click **Chat laden** (load chat). The chat dock opens.
4. If Twitch is connected in OBS (**Settings > Stream**) and you can write in the OBS chat dock, you are already signed in here too. Otherwise, sign in to Twitch once in the dock.

From now on, the chat loads by itself when OBS starts.

### 3. Optional

All of this is in **Tools > BSTTC**:

| Button | What it does |
| --- | --- |
| **Hervorhebung einstellen** | Change how your messages are highlighted |
| **Test-Hervorhebung** | Highlight the latest message for a few seconds, without a Stream Together session |
| **Twitch verbinden** | Connect Twitch for the viewer numbers |
| **Stats-Dock anzeigen** | Open the dock with the viewer numbers |
| **Zusätzliche Emotes im Chat** | Switch on BetterTTV, 7TV or FrankerFaceZ emotes |

## Troubleshooting

| Problem | Solution |
| --- | --- |
| BSTTC is missing in the **Tools** menu | Check the path from step 1, and check that BSTTC is switched on in the OBS plugin manager. Then restart OBS. |
| Nothing is highlighted | Messages are only highlighted during a Stream Together session with Shared Chat. |
| Signing in with Google, Apple or Amazon does not work | Sign in with your Twitch name and password. The dock blocks popups. |
| The chat did not load after a crash | BSTTC skips loading once after a crash. Click **Chat laden**. |

## Good to know

- The chat uses the same Twitch login as the OBS chat dock, separately for each OBS profile. If you disconnect Twitch in OBS, you are signed out here too.
- The viewer numbers need their own connection (**Twitch verbinden**), because Twitch does not accept the login of the website for them.
- Links from the chat open in your normal browser.
- The total in the stats dock adds up all channels. Someone watching two channels counts twice.
- Emotes are loaded with a script from BetterTTV that runs in your chat page.
- Highlighting relies on data inside Twitch's chat page. If Twitch changes it, highlighting may stop until BSTTC is updated.

## Security

[SECURITY.md](SECURITY.md) explains which data BSTTC stores, which servers it contacts and how to report a problem.

### Last OWASP ASVS check

| | |
| --- | --- |
| Date | 2026-12-27 |
| Standard | OWASP ASVS 5.0.0, Level 1 and 2, as far as it applies to a desktop plugin |
| Version | 1.0.1 |
| File | `bsttc-1.0.1-windows-x64.zip` |
| SHA-256 | `ea1d3ee3070b5422fd66769f84b6f9d47f74dcf38bf0109dd444b63a5948fec7` |

| Severity | Found | Fixed | Open or accepted |
| --- | --- | --- | --- |
| High | 1 | 1 | 0 |
| Medium | 4 | 3 | 1 |
| Low | 10 | 8 | 2 |
| Note | 4 | 1 | 3 |

This was a self-assessment, not an independent audit or certification.

### VirusTotal

0 of 68 security vendors flagged this file on 2026-12-27: [VirusTotal report](https://www.virustotal.com/gui/file/ea1d3ee3070b5422fd66769f84b6f9d47f74dcf38bf0109dd444b63a5948fec7).

### Check your download

Run this in PowerShell in the download folder and compare the result with the SHA-256 above:

```powershell
Get-FileHash bsttc-1.0.1-windows-x64.zip
```

## For developers

BSTTC is built for Windows x64 against OBS 32.1.2 and was tested with OBS 33.0.3. The [Windows Build workflow](.github/workflows/windows-build.yml) puts these sources into the official OBS plugin template and builds them. To build locally, do the same with CMake 3.28 or newer and Visual Studio 2022.

`src/obs-browser/browser-panel.hpp` is an unchanged copy of the interface header of the OBS browser plugin. [NOTICE](NOTICE) names its source and license.

## License

BSTTC is free and will stay free. If you paid for it, you did not get it from us. The official version is always available here at no cost.

Copyright (C) 2026 bruunooh. BSTTC is licensed under the [GNU General Public License](LICENSE), version 2 or any later version. You may use, change and share it. If you share it, you must provide the source code under the same license.
