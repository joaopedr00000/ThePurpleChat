# Dependency security review

The build links vendored mbedTLS 3.6 static archives and mlspp core, Jansson, Opus, vita2d, FreeType, PNG, JPEG, WebP, zlib, bzip2, pthread, VitaSDK stubs, optional SpeexDSP and optional libsodium. The workflow uses VitaSDK channel 2026.08.

## Confirmed findings
- scripts/build_tls.sh specifies mbedTLS v3.6.2, upstream commit 107ea89daaefb9867ea9121002fbbdf926780e98. The prebuilt archive's exact provenance still needs reproducibility verification.
- Upstream documents a potential handshake authentication bypass affecting 3.6.2 under allocation or cryptographic failure: https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2025-03-2/
- An advisory covers missing hostname configuration in versions through 3.6.2: https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2025-03-1/ . ThePurpleChat sets and checks hostname; applicability of other issues still requires review.
- Additional upstream issues were fixed in 3.6.4, including PEM parsing and PKCS#7 side channels: https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2025-06-2/ and https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2025-06-5/ . Presence in a library does not prove the application exposes the affected code paths.
- mlspp archive has no verified upstream commit in the build script; treat provenance and advisory coverage as unresolved. Other VitaSDK libraries require version and archive identification before a complete CVE verdict.

## Evidence and ongoing checks
The VPK workflow generates a CycloneDX 1.5 SBOM for each variant with observed package metadata and archive SHA-256 values; missing versions are explicitly marked unknown. The security-analysis workflow includes CodeQL for host-compatible modules and sanitizer-backed DAVE-frame fuzzing. These are partial coverage; they are not a complete cross-compiled app audit.

No library has been upgraded in this focused change. The mbedTLS update requires rebuilding the Vita static archives with the custom platform hooks and testing TLS, QR login and MLS voice compatibility. No unknown dependency is considered safe by default.
