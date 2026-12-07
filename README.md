# ThePurpleChat — O Chat Roxo

## Original project and credits

Special thanks to **rodingley (Clapz_on_yt)** for sharing his PS Vita native background-app research and practical guidance on the 16 MiB memory budget, audio resource management, secondary executable registration and process lifecycle. His experience and extensive testing of his screen-capture project helped guide the experimental VitaParty background voice architecture.

**ThePurpleChat is an independent fork of [Cordless](https://github.com/Brendonm17/Cordless), originally created by [Brendon Moncada (Brendonm17)](https://github.com/Brendonm17).** Full credit for the original PS Vita client and its foundation belongs to Brendon and the [Cordless contributors](https://github.com/Brendonm17/Cordless/graphs/contributors). This fork builds on their work; it is not a replacement for Cordless and does not imply endorsement by its original developer. Please support the original project and follow its development.

We also acknowledge the upstream dependencies and adapted work, including LifeLua (photo/camera dialog layouts), mbedTLS, mlspp (Cisco), jsmn, stb_image, Nayuki (QR-Code-generator), Inter, Twemoji and the Mozilla CA bundle. The original MIT copyright and third-party licenses remain preserved. See the [original Cordless README](https://github.com/Brendonm17/Cordless/blob/main/README.md) for upstream acknowledgments.

**An independent, experimental Discord-compatible homebrew client for PlayStation Vita.**

Native C/C++ application designed for handheld hardware, with touch and physical controller navigation, messaging, multimedia, experimental voice communication, encrypted local storage and accessibility options. The project connects directly to the service over TLS; no companion or relay server is required for the client architecture.

[Development builds](../../actions) · [Releases](../../releases) · [Issues](../../issues) · [Português](#português-brasil)

> **Unofficial and experimental.** This application is not affiliated with, endorsed by or sponsored by Discord or Sony. Personal-account clients are not officially authorized by Discord and may violate its [Terms of Service](https://discord.com/terms), potentially resulting in account restrictions. No assurance against suspension, service changes or data loss is offered. Use only where permitted. Do not automate account actions, evade restrictions or share credentials.

## Status

| Area | Status |
| --- | --- |
| Text chat, communities, friends, profiles | Inherited core with substantial UI and stability improvements |
| Native and inline keyboard | Implemented; repeated open/close regression testing needed |
| Private/group calls and voice channels | Voice Experimental; real-device and service compatibility testing required |
| Audio recording and playback | Implemented in code; format and hardware dependent |
| Photo attachments, local MP4 upload | Implemented; hardware and server limits apply |
| Persistent encrypted credentials, notes and cache | Implemented; host tests passed, not independently audited |
| Signed startup notices | Implemented; requires maintainer public-key configuration and hardware validation |
| Signed startup updater | Implemented but disabled without a release trust key and signed releases |
| Go Live viewing and video calls | Not implemented as usable live features |
| Screen sharing from the Vita | Outside current scope |

The CI build of revision [fa223c7](../../commit/fa223c717bea84222e80c9a5a195cb79a91c5eb4) passed host vault, language and notice tests and VitaSDK packaging ([run](../../actions/runs/46305830629)). This is not evidence of successful physical hardware testing or a security audit. Feature availability varies with build flags and server behavior.

## 1. Messaging and communities

The original Cordless core provides servers, channels, direct messages (DMs), group DMs, threads, message history, sending/editing/deleting, replies, reactions, forwarding, mentions, typing indicators, presence, friends, profiles, invite joins, blocking and permission-aware navigation/moderation.

The fork extends this foundation with:
- Asynchronous message sending and coalesced history requests.
- Searchable full-screen friend list and exact-username friend requests.
- Group DM creation UI and poll creation.
- Synced server folders, channel categories and local folder editing.
- Per-conversation unread counters, red badges on DM/friend avatars, read acknowledgements and independent mention counts; own messages are excluded from unread increments.
- Call history presentation, missed-call metadata and completed-call duration.
- Larger two-column profile preview and contextual shortcuts.
- Bounded notification preview and configurable message sounds.

## 2. Interface and navigation

- Landscape layout inspired by desktop/mobile messaging interfaces; dynamic sidebar sizing and larger touch targets.
- Native Vita touch and controller interaction, scrolling and contextual menus.
- PlayStation-inspired Options card; separate compact and expanded call controls; conflict reduction between controller actions.
- Phosphor icons, revised LiveArea artwork and startup animation (800 ms per turn).
- Dark/light theme, accent presets, three font sizes, cozy/compact density, local 12/24-hour clock and optional last-channel reopening.
- Categorized settings, appearance, accessibility, account management, security and privacy, voice/audio and performance preferences.
- Native and inline keyboard with formatting shortcuts, modal isolation, cancellation draining, preservation of final text and suppression of stale dismiss touches.
- Physical button hints are contextual; consult the displayed labels rather than assuming one universal mapping.

## 3. Voice Experimental

The upstream project contained an experimental voice foundation. This fork extends it with:
- Private and group call handling, voice channel joining, incoming/outgoing call states and ringing animation.
- Compact and expanded call layouts with participant names, avatars, speaking and mute indicators.
- Per-participant volume, global output gain, microphone gain, mute/deafen and push-to-talk.
- Microphone testing and automatic/built-in/wired headset route preferences.
- Optional SpeexDSP echo cancellation, noise gate and sensitivity controls.
- Opus voice capture/playback, per-speaker jitter buffering, mono PCM output and audio route fallback.
- RTT and packet/audio diagnostics, heartbeat fixes, UDP isolation, transition handling and recovery paths.
- Experimental DAVE/MLS support, protocol input bounds, media key transition checks and downgrade rejection.
- Notification, join/leave and ringing sounds, including outgoing-call audio; message mute is independent of call sounds.

Voice is experimental, not a claim of complete compatibility. Microphone transmission starts muted. DAVE support concerns negotiated voice media, not end-to-end encryption of ordinary text messages or attachments. Check latency, audio quality, reconnection, long calls and device-specific behavior on physical hardware.

## 4. Multimedia

- Existing image, GIF, WebP, emoji, video and voice-message rendering/playback.
- Image zoom, system photo gallery and front/rear camera photo capture for attachments (not live camera video).
- Hardware AVC/H.264 decoding for supported MP4 files, video transport controls and last-frame display during pause/seek.
- Bounded WAV and Ogg Opus playback, recording and playable audio-message cards.
- Local MP4 gallery and exclusive upload progress screen. Video upload is capped at 20 MB in the current implementation, streamed from storage in 16 KiB blocks over authenticated TLS. Server/account upload limits may be lower.
- During video upload, ordinary navigation and queued image decoding/downloads are suspended; the interface waits for the server outcome. Memory use and upload recovery still require hardware testing.

Playing an existing MP4 file is not the same as receiving live video.

## 5. Accounts and authentication

- QR login inherited from Cordless, with improved HTTP completion, expiry handling and diagnostics.
- Experimental native email/password login, TOTP and session import; CAPTCHA and other challenges may not be supported.
- Multiple account storage, saved-session validation and persistent login.
- Local app unlock password is distinct from Discord account password and optional vault password.
- Automatic encrypted storage by default; no mandatory personal vault password.
- Optional vault password can be enabled/disabled while preserving the underlying account data root.
- Cancellation of password-protected vault unlock permits a temporary session without overwriting the existing vault.
- Vita-compatible file creation, atomic validated-session save, authenticated backup recovery and error reporting.
- Legacy credential migration attempts verified encrypted replacement before removal. Never distribute tokens, session files, passwords or unsanitized logs.

## 6. Security and privacy

- AES-256-GCM authenticated credential storage; PBKDF2-HMAC-SHA256 for password-derived protection.
- Per-account and per-purpose key derivation, encrypted account-scoped image cache and encrypted personal notes.
- Cache lifecycle/usage controls and in-memory texture clearing on account changes.
- TLS hostname/certificate validation, bounded HTTP and WebSocket inputs and protocol hardening.
- Signed update manifests and separate signed notice trust anchor.
- No companion server, no developer telemetry in the notice/updater design; Discord processes service data, and GitHub can observe ordinary connection metadata when checking updates/notices.

**Important limitations:** automatic vault mode keeps a separate local wrapping key; a complete card copy containing that key can expose encrypted data. Password mode provides additional protection but is not hardware-bound. An unlocked or compromised console may expose memory or inputs. Flash deletion does not guarantee physical erasure. Complete account isolation, rollback resistance, log sanitation, dependency provenance and comprehensive security validation remain incomplete. Some vendored library versions require security review; see [DEPENDENCIES.md](DEPENDENCIES.md).

Read [Security policy](SECURITY.md), [Privacy](PRIVACY.md), [Threat model](THREAT_MODEL.md) and [Permissions review](docs/permissions-review.md).

## 7. Signed safety notices

Independent of the updater, the optional notice check runs before Discord authentication, including saved-session validation. A fixed public GitHub file contains an Ed25519-signed, time-limited state:
- Clear: proceed normally.
- Advisory: warn of unofficial-client account risk.
- Warning: recommend stopping use following reported account risk.

The client accepts predefined messages only, not arbitrary remote commands. Circle exits and Cross explicitly continues. Invalid, missing, expired or unavailable notices are shown as unverified, never as a guarantee of safety. A notice can be valid for at most 48 hours, and previously signed content can remain valid until expiry. This is a startup check, not a push notification or remote kill switch.

**Activation required:** configure the maintainer's notice public key, publish signed notices and install the first key-enabled VPK manually. Keep the private key offline and outside the repository. See [SAFETY_NOTICES.md](docs/SAFETY_NOTICES.md).

## 8. Automatic updates

Startup update checks target this repository's GitHub Releases and do not use a Discord token. The implementation includes bounded downloads, progress/cancel, SHA-256 integrity, Ed25519 signature verification, version/variant checks, verified staging, backup and rollback/restart paths.

The feature is disabled without a trusted release public key. Signed, compatible releases must be published and consecutive updates tested on hardware. Direct replacement is limited to compatible executable/metadata changes; resource changes require manual VitaShell installation. Do not uninstall the existing app before updating. See [AUTOMATIC_UPDATES.md](docs/AUTOMATIC_UPDATES.md).

## 9. Performance, diagnostics and stability

- Native rendering via vita2d; reduced overdraw/MSAA cost and optional idle frame skipping.
- Main/render thread affinity and prioritization of real-time voice workloads.
- Bounded media caches and reduced redundant chat requests.
- Deferred GPU texture destruction between scenes to avoid freeing in-flight textures.
- Synchronization of video-upload state across rendering and media workers.
- Optional diagnostic overlay: FPS, CPU utilization/clock, GPU clock, available RAM/VRAM and temperature when supported, plus selected connection/voice/cache states.
- Startup and keyboard lifecycle fixes.
- **Settings > Diagnostics:** bounded background logging, two 2 MiB rotating log segments, optional detailed and performance logging (session-only), local report export and clear action. Text arguments are omitted; old-format logs are excluded from export. Review exported `ux0:data/discord/logs/diagnostics.txt` before sharing. Abrupt termination may lose recent records; native crash dumps are not captured. See [Diagnostics](docs/DIAGNOSTICS.md).
- [First public beta release notes](docs/releases/1.0.1-beta.1.md).

No universal FPS, memory usage or latency target is claimed without measurements on real devices.

## 10. Localization

The language selector exposes 19 languages: Brazilian Portuguese, English, Spanish, French, Italian, German, Russian, Indonesian, Filipino, Cebuano, Dutch, Polish, Turkish, Ukrainian, Swedish, Japanese, Korean, Simplified Chinese and Traditional Chinese. Translation coverage varies. Expanded dictionaries, format-string tests and English fallback are implemented; complete localization and CJK glyph coverage on Vita remain to be verified.

## 11. Roadmap — not available yet

- Receive one remote camera stream or Go Live stream in an exclusive viewer, keeping voice active.
- Target 240p/15 FPS initially, 360p/30 FPS next, and up to 480p/30 FPS if server layers and hardware permit.
- Implement separate stream negotiation, authenticated video DAVE framing, RTP reassembly, bounded buffers and real-time H.264 decoding; reject unsupported/oversized streams.
- Experimental camera video calls only after receive-side validation: camera off by default, explicit activation, front camera first, rear-camera switching and small local preview. Exit video to release buffers/textures and stop local capture while retaining audio.
- No Vita screen broadcasting planned. No bypass of regional or service restrictions.
- Complete hardware regression tests, dependency update/provenance review, independent security assessment and production signing setup.

See [Go Live design](docs/go-live-360p.md). Targets are design goals, not working features.

## 12. Installation and building

A homebrew-enabled PS Vita, VitaShell (or a compatible installer), Wi-Fi and adequate storage are required. PS TV compatibility is not certified. Download a matching development VPK from [Actions](../../actions) or a published [Release](../../releases) if available; extract the CI archive, then install the VPK. Back up existing data first.

Current title ID is `VDSC00001`. The app uses `ux0:data/discord`, and leaves `ux0:data/cordless` untouched. Old local data are not automatically migrated. The earlier clean-start test build intentionally erased the legacy folder; do not distribute that build. Logs: `ux0:data/discord/logs/log.txt`. See [storage layout](docs/STORAGE.md) and [pre-release checklist](docs/test-checklist.md).

Build with VitaSDK:
```sh
bash scripts/build.sh
```

Voice builds require both `-DVOICE_JOIN_ENABLE=ON` and `-DVOICE_DAVE_ENABLE=ON`. Optional SpeexDSP and libsodium must be available for their respective features. A restricted-permission VPK option exists (`-DVD_UNSAFE_VPK=OFF`), but has not been validated as a replacement for the current package. Do not disable TLS verification.

## 13. Testing and contributions

CI includes host vault tests (migration, wrong password, tampering, recovery, account separation, mode transitions), i18n checks, notice format/expiry/signature tests, VitaSDK packaging and asset verification. Security tooling also includes an SBOM generator, CodeQL configuration and sanitizer-backed DAVE-frame fuzzing. Coverage is partial, not certification.

When reporting a bug, include revision/version, Vita model, firmware, reproducible steps, expected/actual behavior and a sanitized log. Never include tokens, passwords, QR codes, private messages or signing keys. Use private vulnerability reporting when available. See [Issues](../../issues) and [Security](SECURITY.md).

## 14. History, credits and licensing

See also [CREDITS.md](CREDITS.md) for additional acknowledgments, including rodingley (Clapz_on_yt).

The project started from [Cordless](https://github.com/Brendonm17/Cordless) by Brendon Moncada (Brendonm17), evolved through VitaDiscord betas and Voice Experimental, and now continues in this independent repository as ThePurpleChat. The upstream contributions and original MIT copyright are preserved in [LICENSE](LICENSE). The fork's improvements do not replace the credit owed to the original project.

Third-party components retain their licenses: mbedTLS, mlspp, Jansson, jsmn, stb_image, QR-Code-generator, Opus, optional SpeexDSP/libsodium, vita2d, Inter, Twemoji, Phosphor Icons, NanoSVG, Mozilla CA bundle and other bundled/linked dependencies. Photo/camera dialog layouts are adapted from LifeLua. Shared localization vocabulary includes material adapted from TwitchonVita (Dexlei). AI-assisted development/research and LiveArea assets have been used. See dependency and bundled license files for details. Third-party marks and assets remain their owners' property; the MIT license does not license trademarks or proprietary assets.

---

## Português (Brasil)

### Projeto original e créditos

Agradecimento especial a **rodingley (Clapz_on_yt)** por compartilhar suas pesquisas e orientações práticas sobre aplicativos nativos em segundo plano no PS Vita, incluindo o orçamento de 16 MiB de memória, o gerenciamento de recursos de áudio, o registro do executável secundário e o ciclo de vida do processo. Sua experiência e seus testes no projeto de captura de tela ajudaram a orientar a arquitetura experimental de voz em segundo plano do VitaParty.

**O ThePurpleChat é um fork independente do [Cordless](https://github.com/Brendonm17/Cordless), criado originalmente por [Brendon Moncada (Brendonm17)](https://github.com/Brendonm17).** Todo o crédito pela criação do cliente original para PS Vita e sua base pertence a Brendon e aos [colaboradores do Cordless](https://github.com/Brendonm17/Cordless/graphs/contributors). Este fork desenvolve funcionalidades a partir desse trabalho, sem pretender substituir o Cordless nem sugerir aprovação pelo autor original. Apoie também o projeto original e acompanhe seu desenvolvimento.

Agradecemos ainda aos projetos e autores das dependências e trabalhos adaptados na base original, incluindo LifeLua, mbedTLS, mlspp (Cisco), jsmn, stb_image, Nayuki (QR-Code-generator), Inter, Twemoji e Mozilla CA. O copyright MIT original e as licenças de terceiros permanecem preservados.

O **ThePurpleChat (O Chat Roxo)** é um cliente homebrew experimental e independente para PS Vita, baseado no Cordless de Brendon Moncada. Não é um aplicativo oficial do Discord ou da Sony.

### Recursos e situação atual

- **Mensagens e comunidades:** servidores, canais, DMs, grupos, threads, histórico, respostas, edição, reações, menções, encaminhamento, amigos, perfis, presença, notificações e permissões herdadas; melhorias em enquetes, grupos privados, pastas, contadores de não lidas, confirmação de leitura e envio assíncrono.
- **Interface:** layout horizontal, toque e botões físicos, menus contextuais, ícones Phosphor, LiveArea revisada, temas claro/escuro, cores, fontes, densidade, relógio local, configurações por categoria e teclado nativo/integrado com correções de abertura, fechamento e toques residuais.
- **Voz experimental:** chamadas privadas e em grupo, canais de voz, telas de chamada recebida/realizada, modos compacto e expandido, volume individual, microfone mudo por padrão, push-to-talk, teste de microfone, ganho, filtro de ruídos, cancelamento de eco opcional, Opus, buffer por participante, RTT, sons e recuperação de conexão. DAVE/MLS depende da negociação real; não garante criptografia ponta a ponta para mensagens de texto.
- **Multimídia:** imagens, GIFs, WebP, zoom, galeria, foto pela câmera, mensagens de áudio, player WAV/Ogg Opus, reprodução MP4 H.264 por hardware e upload local de MP4 até 20 MB em blocos de 16 KiB, sujeito aos limites do servidor. Tela de upload exclusiva.
- **Contas:** QR Code, login nativo experimental, TOTP, importação de sessão, múltiplas contas, persistência criptografada e cofre opcional. CAPTCHA e outros desafios podem não funcionar.
- **Segurança:** AES-256-GCM, PBKDF2-HMAC-SHA256, chaves por conta/finalidade, cache e notas criptografados, migração de dados legados, recuperação autenticada, TLS validado, limites de protocolo, atualizações e avisos assinados. Não é uma auditoria completa; a chave local do modo automático pode permitir acesso a quem copiar todo o armazenamento.
- **Avisos remotos:** consulta ao GitHub antes de autenticar, três estados assinados, opção de sair ou continuar, sem telemetria própria. Necessita chave pública configurada, arquivo assinado e teste físico. GitHub pode observar metadados de conexão.
- **Atualizações:** verificação de versão, download, SHA-256, Ed25519, backup e recuperação. Desativadas sem chave de confiança e releases assinadas; alterações de recursos podem exigir instalação manual.
- **Desempenho:** otimizações de CPU/GPU, cache limitado, prioridade de voz, descarte seguro de texturas, economia opcional de energia e monitor de FPS, CPU, GPU, memória e temperatura quando suportado.
- **Idiomas:** 19 opções, com cobertura variável e fallback para inglês. Traduções e fontes asiáticas ainda precisam de revisão no aparelho.

**Ainda não disponíveis:** recepção de transmissões Go Live, videochamadas, compartilhamento de tela e operação certificada em hardware. O plano de vídeo contempla visualização exclusiva, até 480p/30 FPS como meta condicionada, câmera desligada inicialmente, alternância frontal/traseira e retorno ao áudio com liberação da memória. Não há plano para transmitir a tela do Vita nem contornar restrições regionais.

### Instalação e riscos

Use uma compilação compatível em [Actions](../../actions) ou [Releases](../../releases), quando disponíveis. Extraia o VPK e instale pelo VitaShell. A versão de distribuição usa `ux0:data/discord` e preserva `ux0:data/cordless`, sem migração automática. A limpeza era exclusiva da compilação de teste anterior, que não deve ser distribuída. O title ID permanece `VDSC00001`. Veja a [estrutura de arquivos](docs/STORAGE.md) e o [checklist de lançamento](docs/test-checklist.md). Os testes automatizados passaram na revisão indicada acima, mas isso não substitui testes físicos.

O uso de contas pessoais em clientes não autorizados pode violar os termos do Discord e resultar em suspensão. Não existe garantia contra banimento; não use uma conta que não possa perder. Não compartilhe credenciais, tokens ou logs privados.

Créditos ao Cordless original e a todos os projetos de terceiros. Licença MIT preservada. Consulte os documentos de [privacidade](PRIVACY.md), [segurança](SECURITY.md), [avisos](docs/SAFETY_NOTICES.md) e [atualizações](docs/AUTOMATIC_UPDATES.md) para detalhes e limitações.
