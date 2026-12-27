# Security

## Reporting a problem

Please report security problems privately to the repository owner, not in a public issue. Only the latest version gets fixes.

## Stored data

| Data | Place | Protection |
| --- | --- | --- |
| Twitch access and refresh token of the stats dock (scope `chat:read`) | `settings.ini` in the application data folder | Encrypted for the current Windows user (DPAPI) |
| Channel name, highlight style, emote choice | `settings.ini` | None needed |
| Twitch login of the chat dock | Cookie store of the current OBS profile, shared with the Twitch docks of OBS, not with browser sources or custom docks | Managed by OBS |

Tokens are never written to the OBS log. `Twitch trennen` (disconnect Twitch) deletes them and revokes the access token. To be sure that no login stays valid, also remove BSTTC on Twitch under Settings > Connections. The login of the chat dock ends when you sign out of Twitch in the dock.

## Network connections

| Host | Purpose | When |
| --- | --- | --- |
| `id.twitch.tv` | Connect, renew and revoke the login | Stats dock |
| `api.twitch.tv` | Shared Chat session, names, viewer counts | Stats dock, every 45 seconds |
| `www.twitch.tv` and what that page loads | Chat | Chat dock |
| `cdn.betterttv.net`, `api.betterttv.net` and other BetterTTV services, `7tv.io`, `cdn.7tv.app`, `events.7tv.io` | Additional emotes | Only if switched on, off by default |

The plugin's own requests use HTTPS with TLS 1.2 or newer, check certificates and do not follow redirects.

## Third-party components

| Component | Version | Shipped with BSTTC |
| --- | --- | --- |
| OBS Studio, obs-browser, Qt 6 | From the installed OBS | No |
| `src/obs-browser/browser-panel.hpp` | obs-browser `08a0ada1`, as in OBS 33.0.3 | Compiled in, interface only |
| Build dependencies | Pinned with SHA-256 in `buildspec.json` | No |
| BetterTTV | Always the current version from its server | No, loaded on request |

BetterTTV changes without notice, so its script cannot be pinned to a checksum. Switch the emotes off if you do not want third-party code in your chat.

## Update targets

Known security problems in the components above are fixed within 7 days if critical, 30 days if high, and with the next release otherwise.
