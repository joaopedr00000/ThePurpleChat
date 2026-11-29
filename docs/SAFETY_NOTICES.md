# Signed startup safety notices

This is independent of the updater. The app checks a fixed public GitHub URL after the update check, before any Discord login (including saved sessions). No Discord token is sent. GitHub can still observe ordinary connection metadata such as IP addresses. No telemetry or custom server is used.

The signed document selects one fixed message: clear, advisory (unofficial client risk), or warning (recommend stopping use). No executable content, links, or arbitrary text are accepted. The user can exit with Circle or explicitly continue with Cross. A failed verification, missing file, network failure, or expired notice is reported as unavailable, not as safe. No key means the feature is disabled. No automatic block or logout is imposed.

## Configure
Generate an Ed25519 private key **outside** the repository, on the maintainer's trusted computer:
```sh
openssl genpkey -algorithm ED25519 -out ~/tpc-notice-private.pem
chmod 600 ~/tpc-notice-private.pem
openssl pkey -in ~/tpc-notice-private.pem -pubout -outform DER | tail -c 32 | xxd -p -c 32
```
Set the resulting 64 hex characters as the repository Actions variable `VD_NOTICE_PUBLIC_KEY` (not a private key). Rebuild and manually install the initial key-enabled VPK. Local build: pass `-DVD_NOTICE_PUBLIC_KEY=<64 hex>` to CMake. Requires VitaSDK libsodium. Never publish the private key. The release-signing key is separately configured.

## Publish
```sh
python3 scripts/sign_notice.py warning --private-key ~/tpc-notice-private.pem --hours 24
git add notices/current.signed
git commit -m "Publish signed safety warning"
git push
```
Use advisory or clear as appropriate. Refresh signed documents before expiry (maximum 48 hours). A missing/expired clear document results in an explicit unavailable message on configured builds. This is a startup-only check, not a push service. Accurate console UTC time is required. Previously signed notices can remain valid until expiration; signature verification cannot prove freshness beyond the bounded time interval. Do not treat clear as a guarantee against account restrictions. No workaround for regional or account restrictions.

Host tests validate the canonical format and expiry; actual TLS/Ed25519 on Vita, key provisioning and startup flow require hardware testing.
