# BSTTC - Better Stream Together Twitch Chat-Plugin for OBS

Native OBS plugin prototype. It adds a real OBS dock and connects to Twitch IRC over TLS. It is not a browser source.

## What it does

- Reads Twitch chat through IRC.
- Requests Twitch `tags` and `commands` metadata.
- Parses Shared Chat tags, especially `source-room-id`.
- Shows messages from your own Twitch channel in bold.

Twitch documents that Shared Chat messages contain `source-room-id`; that value identifies the channel where the message originally came from. If `source-room-id` equals your Twitch channel ID, the plugin highlights the message.

## Fields in the dock

- `Kanal`: the chat room to join, for example `yourchannel`.
- `Eigene Channel-ID`: your numeric Twitch broadcaster/channel ID.
- `Bot Login`: the Twitch account used for the token.
- `OAuth Token`: a user access token with `chat:read`.

The token is intentionally not saved by this prototype.

## Repository

Private repository:

```text
bruunooh/BSTTC
```

## Build notes

This project targets Windows x64 first and is prepared for OBS `32.1.12`.

Important: the GitHub Actions workflow downloads the official OBS plugin template during the run, overlays this plugin's files, computes the SHA256 hash for the configured OBS source archive, then builds and packages the Windows plugin. If OBS does not publish a Git tag named exactly `32.1.12`, the `Fill OBS source archive hash` step will fail clearly and the version in `buildspec.json` must be adjusted to the actual OBS tag.

This project is written for OBS 30+ because it uses `obs_frontend_add_dock_by_id`.

Expected local dependencies:

- OBS Studio development environment, only for local builds
- CMake 3.28+
- Qt 6 Widgets and Network
- Visual Studio 2022 on Windows

For CI builds, use the included Windows workflow. For local builds, copy these files into the official OBS plugin template or point CMake at an OBS development install that exposes `libobs`, `obs-frontend-api`, and Qt.

## Next implementation step

For a release-ready plugin, add one of these:

- a small Twitch OAuth setup flow so the token is generated inside the plugin, or
- a safer token storage path using the operating system credential store.
