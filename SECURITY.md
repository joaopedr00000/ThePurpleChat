# Security policy

ThePurpleChat is an unofficial client. Report suspected vulnerabilities using a private GitHub security advisory if available; do not publish real tokens, passwords, messages, session files or signing secrets. If private reporting is unavailable, open a minimal issue without sensitive details and request a private channel.

## Experimental security branch

This branch introduces an AES-256-GCM local vault with optional password protection, stricter TLS and WebSocket boundaries, DAVE negotiation checks, and signed-release manifest verification. None of these changes should be considered audited or hardware-validated solely because they are committed.

- Keep the signing private key outside the repository and build artifacts.
- Unsigned updates are not permitted by the new updater. Without a trusted public key the updater is disabled.
- A compromised or unlocked console can expose memory and intercept input.
- Never downgrade cryptography to restore connectivity.
- A successful PC test does not demonstrate Vita/PS TV compatibility.

See PRIVACY.md and THREAT_MODEL.md. Do not merge or publish a stable release until the required tests and hardware checks pass.

Automatic mode is encrypted but not hardware-bound: its separate local wrapping key must remain confidential. A full storage copy can defeat automatic-mode protection; recommend optional password protection for that threat. Old flash copies cannot be guaranteed erased.
