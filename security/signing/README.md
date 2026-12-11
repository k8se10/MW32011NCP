# First-party plugin signing

The mod's first-party plugins (today `plugins\mw32011nsp_security.dll`) are whitelisted by file name **and** by signature, so a file merely renamed to a greenlit name is not trusted.

| Piece | Where |
|---|---|
| Certificate (public, identification only) | [`ncp_first_party.cer`](ncp_first_party.cer), self-signed ECDSA P-256, valid 10 years |
| Public key the loader checks | `loader/src/ncp_signing_pubkey.h` (compiled into `d3d9.dll`) |
| Signature | `<plugin>.dll.sig` beside the DLL: 64 bytes, ECDSA P-256 over the SHA-256 of the file |
| Private key | **Not in this repo, ever.** Kept on the maintainer's machine only (`%USERPROFILE%\.ncp-signing\`); `.gitignore` blocks `*.pfx`, `*.key`, `*.pem`, `*.p12` and the password file |
| Signing | `tools/sign_first_party_plugin.ps1` (run by the plugin's post-build step and by `tools/package_release.ps1`) |

## What the loader does

A plugin with a greenlit name loads in secured mode only if its `.sig` verifies. A missing, wrong or forged signature, or a modified DLL, makes it a third-party plugin: it loads only under `[Plugins] Enabled=1` (UNSECURED MODE) and the log says why. The file is write-locked from the check until it is loaded.

## What this does and does not protect

It stops a swapped, patched or renamed plugin from riding the whitelist. It does not stop someone replacing `d3d9.dll` itself or the core, since those run before any check. It is an integrity check against a key only this project holds, not a substitute for the user's own trust in what they install.

If the private key is lost or ever exposed, generate a new pair, replace the public key in the loader and ship a new loader release. Plugins built before then stop being whitelisted until re-signed.
