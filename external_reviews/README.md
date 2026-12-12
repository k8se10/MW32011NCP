# External reviews and research

Independent reviews of this project and research contributions from people outside the core team.

## Contributing

Open a pull request that adds your file to this folder. Both reviews of this code and research about the game (reverse-engineering findings, compatibility results, profiling data, netcode analysis) are welcome.

- Name files `YYYY-MM-DD_short_topic.md` (PDF is fine too).
- Say what you looked at (branch or release), how (source reading, build, live test) and what you did not check. Separate what you observed from what you infer.
- Do not include game content (binaries, decompiled scripts, assets) or personal data.
- Do not report a live vulnerability here. Follow [`SECURITY.md`](../SECURITY.md) or [`security/SECURITY.md`](../security/SECURITY.md) instead.
- Do not attach a debugger to, read the memory of, or dump a multiplayer (`iw5mp.exe`) process to gather results.

If an AI model wrote a review, say so and name it. Files here are the authors' own views. Inclusion is not endorsement, and findings are verified before they change the code.

## Index

| Date | File | Kind | Follow-up |
|---|---|---|---|
| 2026-12-12 | [independent source review](2026-12-12_independent_source_review.pdf) | AI review by ChatGPT, source-only, no build or live test (4.0/5 provisional) | Findings are being audited and fixed; see `PATCHNOTES.md`. Note: its Bluetooth claim came from a stale source comment (issue #77 is resolved), and the DXVK fork it describes as unshipped is embedded in the core DLL. |
