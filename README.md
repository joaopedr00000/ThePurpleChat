# O Chat Roxo

An independent, open-source homebrew communication project for handheld devices, focused on lightweight messaging, voice communication and accessibility.

Built natively with C/C++ and vita2d, with a touch-friendly interface and physical controller navigation. Designed around the limitations of the hardware, without a companion server.

## Features

- Private and group conversations, community channels and threads.
- Message history, replies, reactions, mentions and media attachments.
- Friends, profiles, presence and notifications.
- Touch and controller navigation, adjustable interface and language preferences.
- Multiple accounts and local settings.

## Development

The current voice-enabled experimental branch includes private and group voice calls, incoming and outgoing call screens, compact and expanded call layouts, individual participant volume, and contextual controller actions. Local credentials, image cache and personal notes use authenticated encryption. An optional password adds protection to persistent local storage; without it, a full storage copy including the local key can expose encrypted data.

See [Security](SECURITY.md), [Privacy](PRIVACY.md) and [Threat model](THREAT_MODEL.md) for limitations. Build and host-test success does not replace physical hardware testing. Voice and UI compatibility may change.

This is an experimental community project. Compatibility and availability depend on the third-party service. Features vary by build; consult the corresponding revision and release notes before testing. Live screen-sharing reception is not implemented.

[Development builds and CI](../../actions) · [Releases](../../releases)

## Compatibility and responsible use

This is not an official application and is not affiliated with, sponsored by or endorsed by any service provider or hardware manufacturer. “O Chat Roxo” is an informal project nickname, not a claim of ownership or affiliation.

The project connects to a third-party communication service using an experimental, unofficial personal-account client. This may violate the service's [Terms of Service](https://discord.com/terms) and may result in account restrictions. Use only where permitted. Do not automate account activity or share authentication credentials, session files or private diagnostic logs. No warranty of compatibility, security or continued availability is provided.

## Building

Requires [VitaSDK](https://vitasdk.org/) and the dependencies described in the repository.

```bash
bash scripts/build.sh
```

Install the generated VPK with a compatible homebrew package manager. Back up existing application data before testing: the fork retains the upstream title ID and data directory for compatibility and may replace the upstream installation.

## Credits and licensing

Based on [Cordless](https://github.com/Brendonm17/Cordless) by Brendon Moncada (Brendonm17). The original copyright and MIT license are retained; see [LICENSE](LICENSE).

Third-party components retain their respective licenses, including mbedTLS, mlspp, jsmn, stb_image, QR-Code-generator, Inter, Twemoji, Phosphor Icons, NanoSVG and the Mozilla CA bundle. Photo and camera dialog layouts are adapted from LifeLua. AI-assisted research and LiveArea assets have been used during development.

Third-party names, marks and assets remain the property of their respective owners. The source-code license does not grant rights to third-party trademarks or proprietary assets.
