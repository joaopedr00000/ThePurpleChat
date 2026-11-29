# Dependencies — initial inventory (not a vulnerability audit)

CMake links vendored mbedTLS 3.6 static archives and mlspp core, Jansson, Opus, vita2d, FreeType, PNG, JPEG, WebP, zlib, bzip2, pthread, VitaSDK stubs, and optional SpeexDSP. The workflow uses VitaSDK channel 2026.08. Signed updates additionally require the VitaSDK libsodium port and a pinned public Ed25519 key. Host vault tests use the CI distribution's libmbedtls-dev (not the Vita binary).

Pending: resolve exact versions, source commits, build provenance, hashes, license inventory, vulnerability scan and complete SBOM. No dependency upgrades or CVE remediation are claimed by this inventory.
