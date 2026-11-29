# Vita permissions review

The existing VPK uses vita_create_self(... UNSAFE). The experimental VD_UNSAFE_VPK=OFF option builds a restricted SELF without changing API calls or the standard VPK. This is a build-time experiment, not proof that the restricted VPK runs correctly.

Review targets:
- Direct updater reads and replaces ux0:app/VDSC00001 files; restricted permissions may prohibit self-update.
- Photo import mounts photo0: through SceAppUtilPhotoMount; camera uses the system camera dialog.
- Clipboard, audio input routing, power/clock and system memory/CPU diagnostics use VitaSDK system stubs.
- Credentials, notes, cache and settings use ux0:data/discord (account, cache, settings, logs, media, updates). The app does not need arbitrary access to other applications' data for these features.

Do not remove UNSAFE from the normal package until a real Vita and PS TV confirm login, voice, camera/photo import, clipboard, audio route, monitoring, and file writes. Automatic updates additionally require a trusted signing key. No hardware permission probe is claimed yet.
