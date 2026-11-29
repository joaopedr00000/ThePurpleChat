# Storage layout

The first startup of the new storage revision creates the following directories and deletes only the old app directory `ux0:data/cordless`, including its contents. No migration or backup is performed automatically. This is a deliberate clean start; local settings, sessions, notes, favorites, cache, sounds and logs in that folder are lost. The user's remote account is not deleted. The system photo/video gallery and other apps' directories are not deleted.

```
ux0:data/discord/
  account/
    vault.a / vault.b / vault.keyring / session.key (as applicable)
    import.json / token.txt (optional manual imports)
    notes/
    favorites/
    folders/
  cache/
    images/
  logs/
    log.txt
    log.prev.txt
  media/
    sounds/
  settings/
    settings.bin
    lastview.txt
    .legacy-cleaned-v1
  updates/
    transaction/ (only while staging)
```

The marker is written only after the old directory has been removed and storage synced. Later startups preserve the new data and do not repeat the cleanup. The app refuses to enter login if setup fails, or if an old update recovery journal is present. A failed cleanup may have removed some old files before the error; it can be retried after resolving the problem. The reset is ordinary file deletion, not secure flash erasure.

Media uploads may also select supported MP4 files placed under the app media directory, in addition to the system media directories. These original media files are not part of the encrypted image cache. In automatic mode the vault key is stored locally; see [privacy](../PRIVACY.md). Import files should be removed after successful encrypted persistence. Logs and settings are not necessarily encrypted; redact logs before sharing.
