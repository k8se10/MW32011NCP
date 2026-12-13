# mw32011ncpmcp

An MCP server for developing MW32011NCP. It gives an AI assistant (or any MCP client) structured, **permission-controlled** access to the project, and it carries the project's hard rules with it: they are enforced in code and exposed as the `ncp://rules` resource and the `ncp_rules` tool.

## Install

```
pip install "mcp>=2"
```

Register it with your client, for example in `.mcp.json`:

```json
{ "mcpServers": { "mw32011ncpmcp": { "command": "python", "args": ["tools/ncp_mcp/server.py"] } } }
```

## Permissions

Tiers, lowest to highest: `read` < `config` < `build` < `git` < `push`. The tier comes from `policy.json` (copy `policy.default.json`; the local file is gitignored). The default is `build`. `NCP_MCP_TIER` can only **lower** the tier. The server never edits the policy, so an assistant cannot raise its own access. Per-tool `allow` and `deny` lists override the tier.

Dangerous actions (`git_commit`, `git_push`, release-flagged builds, enabling `[Plugins] Enabled=1`) return a one-time **confirmation token** bound to the exact arguments, valid 10 minutes. The assistant must show the summary to you and call again with the token. Edit `require_confirm` in the policy to change which ones need it. Every call is written to `tools/ncp_mcp/audit/audit.jsonl` (gitignored), and config edits keep timestamped backups.

## What it enforces

- No tool launches the game or attaches a debugger. Dumps are listed, never opened live.
- Builds are x64 only. Targets that deploy into the game folder are refused while the game runs; the server never kills processes.
- `git_stage` takes named paths only and refuses `.`, `-A`, wildcards, game binaries and archives, decompiled scripts, and loose images outside doc/asset folders.
- `git_commit` requires `type: description`, rejects session URLs, re-checks staged files, and appends the Co-Authored-By trailer.
- `git_push` only from `main`, only after `pull --rebase`, never forced.
- `config_set` edits existing keys only, refuses keys that must never change (for example `ImagePoolOverflowFallback=1`), warns when a `[Developer]` switch is left on, and needs a token for UNSECURED MODE.
- `patchnotes_add` never creates a second heading of a kind; `patchnotes_check` and `preflight` lint the rest.

## Tools

| Area | Tools |
|---|---|
| Rules and policy | `ncp_rules`, `policy_show`, `audit_tail` |
| Status | `ncp_status`, `deployed_status`, `preflight` |
| Config | `config_list`, `config_get`, `config_set` |
| Logs and dumps | `log_list`, `log_tail`, `log_summary`, `crash_dumps_list` |
| Repo | `repo_read`, `repo_search` |
| Tracker and docs | `issues_index`, `issue_get`, `versions_db`, `patchnotes_unreleased`, `patchnotes_check`, `patchnotes_add`, `docs_hygiene_check`, `plugin_api_info` |
| Build | `build_list`, `build` |
| Plugins | `plugin_build`, `plugin_preview` (offline harness, saves a picture), `plugin_deploy` |
| Git | `git_status`, `git_diff`, `git_stage`, `git_unstage`, `git_commit`, `git_push` |

Build output is build-verified, not tested in game, and the server says so in its results.
