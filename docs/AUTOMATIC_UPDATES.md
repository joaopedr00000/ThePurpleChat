# Automatic startup updates

The updater runs before login, on the animated Discord loading screen, after Wi-Fi connects. It checks only this repository's GitHub Releases, without a Discord token. A failed check or a cancelled download starts the existing app.

## Release contract
- Version tag: `v1.15` (increasing two-part version); the matching Vita APP_VER must be `01.15`.
- Build both variants with `-DVITA_VERSION=01.15`. Publish `VitaDiscord-standard.vpk`, `VitaDiscord-voice-experimental.vpk`, and `SHA256SUMS.txt`, containing a sha256sum line for each package. Do not publish raw CI packages missing the approved LiveArea or sounds. Use the original approved assets and verify them before calculating checksums.
- The standard binary will not accept prereleases; the voice binary accepts its own variant in newer two-part release tags. Neither will downgrade or switch variants.
- Releases must contain exactly the installed app resources and the same title ID (VDSC00001) for the direct installation to proceed. Any resource differences require a manual VitaShell installation. The verified VPK is retained under `ux0:data/cordless/Discord-update-NN.NN.vpk` for recovery. Do not uninstall the existing app.
- The automatic transaction replaces only eboot.bin and param.sfo, after backing both up and verifying all checksums, with a same-volume rename and restart. Known mixed transactions can roll back on startup. Unknown or incomplete transactions are not overwritten. An interrupted update or firmware restriction may still require VitaShell repair. A failed target is not automatically retried.
- This implementation is independent, using the same native update approach as VitaPlus. The full promotion helper for incompatible packages is deliberately not enabled yet. A physical test of consecutive updates, restart, and recovery is required before the mechanism is called stable.

Currently no release feed is populated. The first updater-enabled VPK must be installed manually; future properly packaged, higher-version releases become eligible.
