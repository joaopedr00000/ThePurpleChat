# Background voice architecture (experimental)

Goal: keep only an active call while playing, and release all other client resources. No automatic startup or background microphone when no call exists. Current title ID VDSC00001 remains unchanged.

## Architecture and constraints
The current voice engine depends on gateway voice-state/voice-server events, store locks, sounds, settings and account state. It cannot simply be moved by suspending the UI thread; an OS-suspended process may stop all workers. A dedicated background executable should own the authenticated minimal gateway, voice WebSocket/UDP, DAVE/MLS, Opus, audio ports, call state, settings snapshot and reconnect. The main app is a controller. Pause or shut down text sync/history, media uploads/downloads, avatars, image cache, renderer, GXM textures, animations, camera, and all unnecessary workers, and free their buffers before opening a game. No duplicate authenticated voice session. An existing process cannot hand off open socket handles/MLS state by copying memory; validate a controlled reconnect with clear indication and fail closed if handoff fails. Do not export session keys or account tokens into a plugin, log or unencrypted mailbox. Preserve encrypted vault, honor explicit unlock and logout; if secure credential handoff cannot be designed, block migration.

## Native PS Vita Quick Menu design (maintainer requirement)

The Companion must appear as a native section of the actual PS-button Quick Menu (SceShell/Impose), never a separate fullscreen overlay, custom Discord card or replacement menu. Use PSVshellPlus as the integration reference. Reuse the system PAF/RCO common widget styles, font, spacing, separators, focus/highlight, touch targets, button glyphs and transition behavior wherever supported. Inherit the system appearance; no forced purple/Discord colors or custom typography. Preserve existing menu entries and other plugins. Support native scrolling and fit 960x544 without clipping.

Proposed section, localized in PT-BR and English:
- ThePurpleChat — Chamada de voz / Voice call
- Connection status and duration
- Microfone / Microphone: native toggle with explicit state
- Silenciar áudio / Deafen: native toggle
- Volume da chamada / Call volume: native adjustment, independent of game volume
- Abrir ThePurpleChat / Open ThePurpleChat: native menu action
- Encerrar chamada / End call: native action with confirmation

Show active-call controls only while the authenticated service reports fresh active state. Stale state must disable controls. No camera, chat, account secrets, transport or global game-input interception in the plugin. Test touch/controller navigation, firmware 3.74 and coexistence with PSVshellPlus/QuickMenuPlus. This is a design requirement for BG Lab 5, not a completed plugin.

Reference: https://github.com/GrapheneCt/PSVshellPlus/tree/main/PSVshellPlus_Shell/RES_RCO . Credit upstream work; no proprietary assets copied.

## Stages and acceptance
- BG Lab 1: dedicated process heartbeat, separate ID, no audio/network. See labs/background-voice.
- BG Lab 2: bounded synthetic tone playback while games play, then separately explicit microphone capture with indicator and discard-only samples, no recording. Test contention and headset routing. Opus workload test, CPU/RAM and jitter. Never assume music playback proves mic access. Compare game FPS, battery and memory before/after; avoid forced clocks or reserved cores.
- BG Lab 3: network keepalive/UDP with a controlled test endpoint, no Discord session; test reconnect, timeouts, and game Wi-Fi coexistence.
- BG Lab 4: minimal authenticated gateway and DAVE voice session; explicit transition to background with mic muted initially, call continuity, volume and hangup. If a game terminates service, remote call ends/reconnects only after user consent. No full game compatibility claim.
- BG Lab 5: optional user-mode SceShell Quick Menu plugin (separate module, no kernel patch unless a demonstrated need). Versioned, bounded local IPC with status sequence and stale-heartbeat handling; no account secret, PCM or MLS state in plugin. UI only: mic mute/unmute, deafen, output gain, connected/reconnecting status, elapsed time, end call, reopen client. End call releases mic immediately and stops reconnect. Restrict control commands, keep authenticated transport in service. Check interactions with PSVshellPlus and QuickMenuPlus and firmware versions. Never intercept game controls globally. Default off until tests pass.
- BG Lab 6: integrate opt-in “Play while in call” into main build, restore UI after return, no video in background, recovery on game/process termination. Run 15–30 minute real calls in a variety of games. Test crash, power, network, headphones and privacy indicators.

The native BG pairing is preferred to keeping the full app alive or putting account/crypto/network logic inside SceShell. BGFTP documents termination on LiveArea peel or enlarged-memory games. LowMemMode changes memory launch policy; optional only after measuring, not required by default. Shell audio mixing is a later contingency; no GPL code copied into MIT app. Credit all upstream work.
