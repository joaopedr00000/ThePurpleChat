# Multi-attachment download regression checklist

- Send 2 VPK/ZIP files in the same message; both file cards must appear and be independently downloadable.
- Send 10 attachments, including a no-extension file, zero-byte file, audio and image; verify order, filename, size, scrolling and D-pad picker.
- Tap download or use message menu > Download attachments, choose one file. Verify SHA-256 against original in ux0:download/Discord/<attachment-id>/<original-name>.
- Reopen an older message; download must fetch a fresh signed original URL by message and attachment ID. A CDN 403/404 retries once with newly fetched metadata. Never send the Discord token to the CDN.
- Test offline, deleted message, permission failure, incomplete transfer, low storage, duplicate filename, interrupted app, and account switch. No failed download should be renamed to final path.
- Verify existing first-image, video and audio previews. Extra media are downloadable cards, not extra inline players in this patch.
- No installation or execution of VPKs; no MIME/extension allowlist. Unsafe filesystem names are rejected. One transfer at a time. HTTPS certificate validation is unchanged.
- A process kill can leave a .<attachment-id>.part in the download root; remove this incomplete file with VitaShell before retrying.
- Physical Vita validation and build are required before releasing this change.

## Media viewer follow-up
- Each image/video now renders a separate thumbnail/poster and opens its own viewer. Confirm mixed VPK/photo/video messages, correct download identity, 1x–3x zoom, image pan, and video controls. Video download exits playback before starting the existing background transfer. Preview/playback availability is codec and proxy dependent; original file downloads are not.
- Media viewer refreshes signed URLs when opened and before playback; metadata errors are logged without signed URLs or tokens. Check 403 retry and physical storage errors on device.
