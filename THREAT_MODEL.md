# Threat model — experimental branch

Assets: Discord tokens, account metadata, local passwords, private messages and media, DAVE keys, release signing keys.

Threats: copied memory card, corrupted files, interrupted writes, untrusted network endpoints, malicious network inputs, update asset substitution, compromised console, and unintended cross-account disclosure.

Implemented candidates: authenticated vault with automatic or password-based root wrapping; read-only legacy migration; alternating verified slots; fail-closed TLS configuration; WebSocket input bounds; DAVE downgrade rejection; Ed25519 release manifests.

Limitations: storage rollback is not prevented against an attacker controlling the card; flash deletion is not physical erasure; vault encrypts the account roster and uses account/purpose-specific subkeys; one common root remains; old UI password remains separate; lock on suspend/idle, legacy plaintext notes migration, log sanitation, full account isolation, key rotation and DAVE replay defense are not complete. The private signing key must be provisioned outside the repository; unsigned updates are disabled. A compromised host can read unlocked RAM.

Validation required: host tests, VitaSDK build, real Vita and PS TV tests; hardware PBKDF2 timing and voice regression; fault injection on flash and updater; security review of protocol transitions and signed update recovery.

Automatic mode does not protect against a full storage copy containing both the random wrapping key and ciphertext. Optional password mode removes the local wrapping-key file after successful rewrapping, but previously copied or recoverable flash data may still be exposed. Neither mode is hardware-bound. Mode switching preserves the data root.
