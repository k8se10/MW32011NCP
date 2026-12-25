# First-party plugin signing

The mod's first-party plugins (`plugins\mw32011nsp_security.dll`, and add-ons released separately) are trusted by signature. A file name alone is never enough. **Anything signed with this key runs on every player's PC that has it, so sign only what is meant to.**

| Piece | Where |
|---|---|
| Certificate (public, identification only) | [`ncp_first_party.cer`](ncp_first_party.cer), self-signed ECDSA P-256, valid 10 years |
| Public key the loader checks | `loader/src/ncp_signing_pubkey.h` (compiled into `d3d9.dll`) |
| Signature | `<plugin>.dll.sig` beside the DLL: 64 bytes, ECDSA P-256 over the SHA-256 of the file |
| Private key | **Not in this repo, ever.** Kept on the maintainer's machine only (`%USERPROFILE%\.ncp-signing\`); `.gitignore` blocks `*.pfx`, `*.key`, `*.pem`, `*.p12` and the password file |
| Signing | `tools/sign_first_party_plugin.ps1` (run by the plugin's post-build step, by `tools/package_release.ps1` and by `tools/package_addon.ps1`) |

## What the loader does

A plugin loads in secured mode only if its `.sig` verifies. A missing, wrong or forged signature, or a modified DLL, makes it a third-party plugin: it loads only under `[Plugins] Enabled=1` (UNSECURED MODE) and the log says why. The file is write-locked from the check until it is loaded.

## What this does and does not protect

It stops a swapped, patched or renamed plugin from being trusted. It does not stop someone replacing `d3d9.dll` itself or the core, since those run before any check. It is an integrity check against a key only this project holds, not a substitute for the user's own trust in what they install.

If the private key is lost or ever exposed, generate a new pair, replace the public key in the loader and ship a new loader release. Plugins signed before then stop being trusted until re-signed.
