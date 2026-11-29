# Login — ThePurpleChat

QR login is the preferred experimental sign-in path. Use only where permitted by the service. Native email/password and available two-factor methods are experimental; CAPTCHA is not supported. A saved session is validated on startup. Multiple accounts and encrypted persistence are supported without requiring a vault password. See [privacy](../PRIVACY.md).

An explicitly provided existing session may be imported from `ux0:data/discord/account/import.json`; advanced manual token entry is also available. These files contain sensitive credentials; never share them. Delete plaintext imports after successful sign-in. Do not paste scripts into a browser console or send session files to support.

The app's optional local unlock password is independent of the account password and the optional encrypted vault password. The distribution build preserves `ux0:data/cordless` and does not migrate its old credentials. See [storage](STORAGE.md).
