# Storage layout

The distribution build creates only the new app directory `ux0:data/discord` and its subdirectories. It never deletes or migrates `ux0:data/cordless`. The earlier clean-start test revision intentionally removed it and must not be distributed. Existing new-format sessions and settings remain intact. The system gallery and other apps are untouched.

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
  updates/
    transaction/ (only while staging)
```

The old test marker, if present, is ignored. The distribution build stops before login if required directories cannot be created or accessed; it does not inspect or modify legacy updater journals. A new installation without a new-format session requires login. No automatic reset is performed.

Media uploads may also select supported MP4 files placed under the app media directory, in addition to the system media directories. These original media files are not part of the encrypted image cache. In automatic mode the vault key is stored locally; see [privacy](../PRIVACY.md). Import files should be removed after successful encrypted persistence. Logs and settings are not necessarily encrypted; redact logs before sharing.
