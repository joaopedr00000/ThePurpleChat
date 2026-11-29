# Security & privacy update — draft status

Implemented in the branch, not yet validated on hardware: AES-GCM vault with password-derived key, legacy read-only migration and temporary credentials; TLS 1.2 minimum, checked crypto setup and hostname/certificate verification; HTTPS credential destination restrictions; WebSocket RNG checks, malformed-frame and aggregate buffer bounds; DAVE version/epoch negotiation and media pause checks; signed update manifest verification and offline signing helper; host vault tests with ASan/UBSan and CI build gate.

Signing setup: the maintainer must securely generate and hold an Ed25519 private key outside the repository. Configure the corresponding raw 32-byte public key as 64 hex characters with CMake -DVD_UPDATE_PUBLIC_KEY=... . Sign each VPK using scripts/sign_release.py, publish its .manifest and .sig with SHA256SUMS.txt. Without a key the updater refuses updates; the signing workflow and rotation policy remain pending.

Remaining before stable release: integrate vault with UI password/rotation, calibrate PBKDF2 on Vita, suspend/idle locking, full per-account cryptographic/cache separation, login/import confirmation and session revocation, full DAVE replay and reconnection tests, accurate status UI, mic/camera and attachment privacy, private mode, log sanitization and retention, media decoder hardening, update recovery authentication and fault tests, UNSAFE permission analysis, dependency audit/SBOM, CodeQL/fuzzing, translated privacy settings, data deletion UI, and hardware regression. Existing LiveArea and audio assets were not intentionally changed.

## Focused follow-up (six selected items only)
- Vault v2 adds account/purpose-specific credential subkeys and migrates v1 after authenticated read; one master unlocks all accounts, not independent passwords.
- New image cache is AES-GCM authenticated with account-specific HMAC filenames. Temporary sessions do not persist new images; the legacy disposable image cache is purged, and RAM textures reset on account changes.
- Personal notes are encrypted on save with a separate account key, with old plaintext removed only after authenticated readback. Unopened legacy notes remain unconverted. Notes require an unlocked vault.
- Settings now contain Security & privacy and the existing performance overlay shows vault, gateway, media-key, microphone-mute and last-scanned encrypted cache size. GPU clock is not GPU utilization.
- Restricted experimental VPK option added, with standard permissions preserved until hardware validation; see docs/permissions-review.md.
- CycloneDX SBOM generator, host CodeQL and DAVE-frame fuzzing added; dependency findings in DEPENDENCIES.md. Unknown versions and coverage gaps are explicit.
No other requested enhancements were pursued in this follow-up. Validate both normal and restricted variants on Vita/PS TV; no hardware performance or stability conclusion is claimed. Existing updater trust-key limitation remains.

## Optional personal vault follow-up
Encrypted persistent sessions now default to automatic unlock with a random local wrapping key. Settings > Security & privacy enables or disables password protection without changing account/data keys. Existing password vaults require their current password to unlock or disable protection. Canceling a password unlock remains temporary. Automatic mode does not resist a complete copy of storage including its key; no hardware binding is claimed. Host tests cover reopen, wrong password, failed transition and unchanged data keys. Hardware testing remains pending.

## Passwordless login persistence regression
Fixed a Vita-specific regression: the original client explicitly documented that creating files with mode 0600 fails with EINVAL on real hardware. The new random key and keyring now use the supported 0666 mode, while remaining authenticated/encrypted as designed. The active token and account roster now commit together; long display names no longer block login saving. The app retries automatic storage initialization after validation and visibly reports failures. Host tests simulate the Vita creation-mode restriction and restart without a password. No hardware retest is claimed. Existing intentionally password-protected vaults still require their password to unlock/disable protection; cancellation does not bypass their protection.
