# VitaDiscord

Experimental native fork of [Cordless](https://github.com/Brendonm17/Cordless) by Brendonm17, with a landscape mobile-inspired UI. This first beta keeps the upstream MIT license and reimplements its UI using vita2d; Fluxer is a design reference, not a linked runtime or copied code.

A native homebrew Discord client for the PlayStation Vita. It talks straight to
Discord's REST API and gateway over TLS, with no bridge server and nothing
self-hosted. Every network call runs on a vendored mbedTLS stack over raw
`SceNet` sockets.

> Cordless drives a personal Discord user token (a self-client), so it breaks
> Discord's Terms of Service. It's for personal use, not automation. It isn't
> affiliated with or endorsed by Discord or Sony, and you run it at your own risk.

## Features

Servers, DMs, group DMs, and threads. You can send, edit, reply, react, and
forward, and older history loads as you scroll up. It renders images, GIFs, and
WebP, and plays back video and voice messages. On top of that: Twemoji, live
presence, typing indicators, friends, profile popouts, mentions, invite joins,
blocking, multiple accounts, and permission-gated channel visibility and
moderation.

The maintainer has confirmed stable call audio on physical hardware. The current voice-enabled test build retains DAVE encryption, mute/deafen and separate notification sounds. The standard build still disables voice; the planned 1.1 public release has not been published. New UI, headset routing, video transport and audio recording require hardware retesting.

## Beta 14 changes
- Original Phosphor SVGs (same icon library as Fluxer), rasterized via NanoSVG, licensed notices bundled. Replaces primary navigation/settings/header/composer glyph substitutes.
- Larger sidebar rows and controls, larger default text profile for new installs, Settings > Accessibility > UI scale. Existing preference preserved.
- Independent local join/leave cues and Voice & video sound test; diagnostic logs for assignment and audio output. Remote voice interoperability remains unverified.
- Upstream icons: https://github.com/phosphor-icons/core (2b75f3ad12b420c9504ef05df8d2564a28f8500e). NanoSVG: https://github.com/memononen/nanosvg.
- Authentication unchanged.

## Beta 13 changes
- Desktop-style dark layout directly based on the supplied screenshots, scaled to 960x544: narrower rail/sidebar, fixed account strip, quick navigation, rounded composer, DM avatar header and empty conversation presentation.
- Full-screen settings with category rail, preserving actual account, appearance, accessibility, system and language actions. Privacy and voice pages report limitations rather than pretending to implement unsupported controls.
- Experimental native Discover page with real discoverable guild requests, bounded results, CDN covers/icons, search and explicit double-tap join when a public invite exists. Categories are keyword searches, not exact Discord category IDs.
- DM message search enabled. Personal notes use a per-account local plaintext file (no cloud sync); composer has right-aligned attachment/mention/emoji controls. No Nitro, billing, video, app directory or favorites implementation in this build. Physical layout requires Vita testing.
- No changes to authentication or voice crypto from Beta 12.

## Beta 12 changes

- Serialize/coalesce channel history requests, reject stale results via open-view generation, fetch the latest 25 messages initially, and retain a bounded 3-channel/16-message RAM cache (cleared on account switch). Images yield to history requests. No disk message history.
- Scope nickname overrides to the actual opened guild, never private chats. Prevent selection mismatch in the composer and chat header.
- Experimental private outgoing call button: join a DM using null guild_id and the private channel ID; ring only after explicit user tap and server assignment. Incoming call notifications/video are not implemented.
- Wait for both own VOICE_STATE_UPDATE and matching VOICE_SERVER_UPDATE; DAVE commit/welcome transition IDs parsed before MLS payload; acknowledge successful transitions and gate media on readiness. Mic indicator and gateway mute synchronization.
- Voice interoperability, audio and private calling are unverified on hardware. No authentication changes.

## Beta 11 changes

- Brazilian Portuguese default, English switch in Settings > Language. Existing settings files migrate without resetting accounts or session data. UI translation covers primary menus, login, messages, profiles, settings, action results and common errors; some inherited technical strings remain in English.
- Refined dark palette, native vector-like chat/friends/profile icons, rounded active channels, wider settings and action cards, and secondary email login styling. Layout inspired by Android Discord and Fluxer, not a port of their source.
- Login protocol, session files, voice crypto and network behavior unchanged from Beta 10. Hardware visual validation pending.

## Beta 10 changes

- Restore inline chat keyboard by default; form entry keeps isolated system keyboard. Delay fallback by three render frames and preserve modal isolation. Bound UTF-16 conversion and add a chat emoji picker.
- Physical controls: left/right server cycle, Square last visible message actions, Select friends, Start settings; D-pad/Cross/Circle on forward and mention pickers. Not all modals have controller navigation yet.
- Reaction target is the actual opened channel; log safe API error codes and show action status. DM mention fallback.
- Send initial DAVE MLS key package on Session Description with nonzero protocol version. Add local join/leave cues, audio init diagnostics, receive counters and enforce muted microphone capture. No encryption downgrade.
- Voice remains experimental and no end-to-end playback validation has occurred. Login unchanged.

## Beta 9 changes

- Hardware report: Beta 8 email/password plus authenticator login succeeded. QR remains default, password optional; no authentication changes here.
- Crash investigation: log ends at inline IME failure followed by CommonDialog initialization. Dump marks ScePafJobDefault stopped; exact faulting application instruction is not established.
- Use standalone system keyboard, isolate rendering/input during modal keyboard, wait for dialog completion before termination.
- Preserve long media URL cache keys, bound decoded image sizes, animated frame allocations and approximate texture cache budget. Oversized GIFs show a still preview. No raw media URL in image error logs.
- Hardware retest required; no claim that the crash is fixed.

## Beta 8 changes

- Send consistent and truthful VitaDiscord client metadata on native password and MFA requests. This is a compatibility experiment, not verified to resolve server error 60008.
- Keep the MFA method chooser open after a rejected code or malformed local input; limit retries and expire pending MFA state locally. No automatic code submission, no spoofed platform and no security bypass.
- Explicit error for expired MFA tickets. Hardware login remains unverified.

## Beta 7 changes

- Native login sends explicit normal-login fields, without spoofing another platform. All requests retain certificate verification.
- MFA selection for authenticator, SMS (explicit user request), and backup codes when offered by the server. Cancellation discards late responses; rate-limit errors block immediate password retries.
- Visible touch button for authorized session JSON import. HTTP/API codes displayed without recording response bodies or credentials.
- CAPTCHA rendering and officially supported full-account session export remain unavailable. No claim of successful login on hardware.

## Beta 6 changes

- QR stays default; Triangle opens native experimental login and masked password dialog. TOTP is supported at the request level, not hardware-tested. CAPTCHA and other MFA types remain unsupported; server-required verification stops the flow.
- SELECT imports an explicitly supplied previously authorized VitaDiscord session JSON at ux0:data/vitadiscord-auth.json (format vitadiscord-session-v1). No official Discord export equivalent or new session acquisition is provided. Treat the file as a password; do not share it.
- HTTPS and WebSocket certificate and hostname verification required. No Android impersonation or CAPTCHA bypass added. Existing session storage is inherited obfuscation, not an encrypted vault.
- Unofficial account endpoints may reject the client; use a secondary account for hardware testing.

## Beta 5 changes

- QR remains the default sign-in method. Triangle or the web sign-in button opens the official Discord login URL through the Vita system browser. Square opens the existing advanced token dialog.
- Browser compatibility with Discord login, human CAPTCHA and MFA is unverified; the browser session is separate and does not authenticate the native app. No password, OTP or browser session credentials are collected or imported. A full native sign-in integration is not implemented.
- No external CAPTCHA solver or security bypass. Test the official page on hardware before attempting any further integration.

## Beta 4 changes

- QR exchange failures now display HTTP status and Discord numeric API error code where available; CAPTCHA requirements are reported explicitly, not bypassed.
- Respect the remote gateway QR expiration interval and stop the heartbeat after an approved or failed exchange.
- No raw auth response, QR ticket, cookie or credential is written to diagnostics. Login success remains unverified on hardware; HTTP 400 alone does not establish the cause.

## Beta 3 changes

- Bounded HTTP parsing, stop reading at Content-Length/chunk completion, log HTTP status without response payloads.
- Login validation on a worker; retry/cancel controls, QR error persistence, and gateway READY timeout.
- Preserve saved login on transient network failures. No hardware verification yet.

## Beta 2 changes

- Inline IME now handles bounded UTF-8 to UTF-16 conversion, including emoji, with native CommonDialog fallback on open/update failure.
- Voice builds require crypto self-tests to pass, drop non-Opus packets and refuse plaintext outgoing speech; voice remains experimental.
- Build jobs rebuild static dependencies without PIC to investigate unsupported relocation 25.
- Video calls: receive video + microphone only is the goal; Go Live and video negotiation/decode integration are not implemented yet.
- See [hardware checklist](docs/test-checklist.md).

## Beta 1 changes

- Touch-friendly DM and channel rows; mobile navigation for Messages, Friends and You.
- Member panel starts hidden; L/R and header buttons toggle side panels.
- Dark palette, rounded composer, clipped placeholders and refreshed hit areas.
- Experimental voice controls (status, mute, leave), muted by default. Build flags now reach the C/C++ compiler; voice remains disabled in the normal build pending hardware tests.
- Fix message layout invalidation when density changes and prevent automatic voice joins.

This beta deliberately retains the upstream title ID and data directory for compatibility: it replaces the installed Cordless app and uses its local settings. Back up data before testing. Video calls and Go Live are not implemented. No hardware verification yet.

## Build

```bash
bash scripts/build.sh
```

That drops a `vitadiscord.vpk` in the repo root. You'll need
[VitaSDK](https://vitasdk.org/) in WSL at `/usr/local/vitasdk`. mbedTLS and mlspp
come pre-vendored under `third_party/`, so you only rebuild them with
`scripts/build_tls.sh` or `scripts/build_dave.sh` if you actually change them.

The build flags are all off by default. `-DCORDLESS_INSECURE_TLS=ON` skips TLS
hostname matching for the emulator, `-DCLIENT_BUILD_NUMBER=<n>` sets the build
number Cordless advertises, and `-DVOICE_JOIN_ENABLE=1` together with
`-DVOICE_DAVE_ENABLE=1` turn voice back on (throwaway account only).

## Install and run

Install `vitadiscord.vpk` in VitaShell on a Vita running HENkaku (firmware 3.60 to
3.74). Launch it and sign in with a token or a QR code; both are covered in
[docs/login.md](docs/login.md). Logs land at `ux0:data/cordless/log.txt`.

## Licenses

This project is MIT; see [LICENSE](LICENSE). Everything vendored keeps its own
license: mbedTLS (Apache-2.0), mlspp (BSD-2, (c) Cisco), jsmn (MIT), stb_image
(public domain), QR-Code-generator (MIT, (c) Nayuki), the Inter font (OFL 1.1),
Twemoji artwork (CC-BY 4.0), and the Mozilla CA bundle (MPL-2.0). The photo and
camera dialog layouts are adapted from LifeLua.

Disclosure: AI was used for API research and live area assets.
