# Threat model — experimental branch

Assets: Discord tokens, account metadata, local passwords, private messages and media, DAVE keys, release signing keys.

Threats: copied memory card, corrupted files, interrupted writes, untrusted network endpoints, malicious network inputs, update asset substitution, compromised console, and unintended cross-account disclosure.

Implemented candidates: password-based authenticated vault; read-only legacy migration; alternating verified slots; fail-closed TLS configuration; WebSocket input bounds; DAVE downgrade rejection; Ed25519 release manifests.

Limitations: storage rollback is not prevented against an attacker controlling the card; flash deletion is not physical erasure; vault currently encrypts the account roster as one object (not independent per-account keys); old UI password remains separate; lock on suspend/idle, cache/notes protection, log sanitation, full account isolation, key rotation and DAVE replay defense are not complete. The private signing key must be provisioned outside the repository; unsigned updates are disabled. A compromised host can read unlocked RAM.

Validation required: host tests, VitaSDK build, real Vita and PS TV tests; hardware PBKDF2 timing and voice regression; fault injection on flash and updater; security review of protocol transitions and signed update recovery.
