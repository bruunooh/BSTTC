# BSTTC - Better Stream Together Twitch Chat-Plugin for OBS

Native OBS plugin prototype. It adds a real OBS dock that renders Twitch's own web chat. It is not an OBS browser source.

## What it does

- Adds a real OBS dock.
- Renders Twitch's native popout web chat through Microsoft WebView2 instead of recreating the chat UI.
- Uses Twitch's own login flow in the dock when Twitch asks you to sign in.
- Injects a small startup script that watches Twitch chat WebSocket messages.
- Highlights Shared Chat messages whose `source-room-id` equals the chat room's `room-id`.
- Adds a compact `BSTTC Stats` dock that can load Shared Chat participants automatically and show each participant channel's current Twitch viewer count.

Twitch documents that Shared Chat messages contain `source-room-id`; that value identifies the channel where the message originally came from. If `source-room-id` equals your Twitch channel ID, the plugin highlights the message.

## Usage

BSTTC registers its dock automatically when OBS starts. Open it through OBS under `Docks` -> `BSTTC`.

Open `Tools` -> `BSTTC` to open the control window. From there you can load the chat into the dock, set the Twitch channel, configure the highlight style, and run the highlight test.

By default, BSTTC loads the chat automatically 10 seconds after OBS reports that startup has finished, but only if the dock is visible. During that delay and the WebView2 startup, the dock shows `Loading...`. If that automatic load prevents OBS from completing startup, BSTTC skips the automatic load once on the next launch so you can still open OBS and use `Chat laden` manually. You can toggle the automatic load in the BSTTC control window.

The dock uses the saved Twitch channel name when present. If no channel has been saved yet, set it once through `Tools` -> `BSTTC` -> `Kanal festlegen`.

Open `Docks` -> `BSTTC Stats` for the compact Stream Together overview. The stats dock uses Twitch Helix to load the active Shared Chat session for the saved channel, resolves the session participants automatically, then polls each participant's live stream viewer count. The total is a sum of participant channel viewer counts, not a deduplicated count of unique people.

The stats dock uses Twitch's device code flow. Users connect through `Tools` -> `BSTTC` -> `Twitch verbinden`; they do not need to create a Twitch developer app or paste an API key. The Twitch application Client-ID is embedded in the build through the `BSTTC_TWITCH_CLIENT_ID` CMake option. No Client Secret is used or shipped. The device flow requests the `chat:read` scope because Twitch requires a non-empty scope list for this flow.

The highlight editor supports push-in bold/italic buttons, a font-size slider, text color, background color, text outline, and a live preview. The highlight test bolds the latest visible chat line and verifies the WebView2/CSS injection without requiring an active Shared Chat session.

BSTTC stores its settings in its own `settings.ini` file below the current user's application data folder.

To test the real Shared Chat logic, start a Stream Together session with Shared Chat enabled and send messages from both participating channels. Messages that originate from the channel shown in this dock should be bold; messages that originate from the other shared channel should stay normal.

## Repository

Private repository:

```text
bruunooh/BSTTC
```

## Build notes

This project targets Windows x64 first and is prepared for OBS `32.1.2`.

Important: the GitHub Actions workflow downloads the official OBS plugin template during the run, overlays this plugin's files, computes the SHA256 hash for the configured OBS source archive, then builds and packages the Windows plugin. OBS publishes `32.1.2`; there is no `32.1.12` tag in the OBS repository.

This project is written for OBS 30+ because it uses `obs_frontend_add_dock_by_id`.

Expected local dependencies:

- OBS Studio development environment, only for local builds
- CMake 3.28+
- Qt 6 Widgets and Network
- Visual Studio 2022 on Windows

For CI builds, use the included Windows workflow. For local builds, copy these files into the official OBS plugin template or point CMake at an OBS development install that exposes `libobs`, `obs-frontend-api`, and Qt.

## Manual OBS install

Use `BSTTC-OBS-manual-install-0.1.0.zip` from the workflow artifact for manual installation. Extract it directly into the OBS installation directory, usually:

```text
C:\Program Files\obs-studio
```

After extraction, these files should exist:

```text
C:\Program Files\obs-studio\obs-plugins\64bit\bsttc.dll
C:\Program Files\obs-studio\obs-plugins\64bit\WebView2Loader.dll
C:\Program Files\obs-studio\data\obs-plugins\bsttc\locale\en-US.ini
```

## Next implementation step

For a release-ready plugin, add one of these:

- a small Twitch OAuth setup flow so the token is generated inside the plugin, or
- a safer token storage path using the operating system credential store.
