"""Project rules that mw32011ncpmcp both ENFORCES in code and EXPOSES to the model.

Each rule has an id, a plain statement, why it exists, and whether the server hard-enforces it.
Keep this public-safe: it states rules, never incident details.
"""
from __future__ import annotations

RULES: list[dict] = [
    {"id": "no-launch-game", "enforced": True, "topic": "safety",
     "rule": "Never launch iw5sp.exe or iw5mp.exe. The user launches the game; read logs afterwards.",
     "why": "Live runs can touch an online-secured title and are the user's decision. This server has no launch tool by design."},
    {"id": "no-live-debugger", "enforced": True, "topic": "safety",
     "rule": "No live debugger attach (cdb/WinDbg/x64dbg resume). Static .dmp reading is the safe way.",
     "why": "Live attaches have frozen the machine before. crash_dumps_list only points at dumps; analyse them offline."},
    {"id": "x64-only", "enforced": True, "topic": "build",
     "rule": "Build and verify x64 only. Never build Win32/x86. x86-only code is removed by v0.1.0-x64.",
     "why": "The x86 line is frozen and gets no work of any size."},
    {"id": "stage-named-paths", "enforced": True, "topic": "git",
     "rule": "Stage explicit named paths only. Never `git add -A`, `.` or broad globs.",
     "why": "Blind staging pushes unrelated or forbidden files (screenshots, game data, decompiled scripts) to a public repo."},
    {"id": "no-game-content-in-git", "enforced": True, "topic": "git",
     "rule": "Never commit game binaries (.exe/.dll/.pdb/.dmp), game archives (.ff/.iwd), or decompiled game scripts (.gsc/.gscbin).",
     "why": "Copyrighted game content must stay out of the public repo and its history."},
    {"id": "commit-format", "enforced": True, "topic": "git",
     "rule": "Commit subject is `type: description` with type in feat|fix|docs|chore|refactor|test. The Co-Authored-By trailer is appended automatically.",
     "why": "Project convention (CLAUDE.md section 9)."},
    {"id": "no-secrets-in-git", "enforced": True, "topic": "git",
     "rule": "Never stage or commit signing keys or secrets (.pfx/.p12/.pem/.key, password files). The first-party signing private key lives outside the repo.",
     "why": "A leaked signing key lets anyone mint plugins the loader trusts in secured mode."},
    {"id": "no-session-urls", "enforced": True, "topic": "git",
     "rule": "Never put a Claude-Session line or any session URL in a commit message.",
     "why": "Session links in public history are an exposure. The server rejects them."},
    {"id": "no-feature-branches", "enforced": True, "topic": "git",
     "rule": "Commit and push straight to main. Push only after `git pull --rebase`.",
     "why": "Project convention; the known-issues sync workflow can also commit to main."},
    {"id": "greenlight-releases", "enforced": True, "topic": "release",
     "rule": "Never cut a release without the user's explicit greenlight. Release-flagged builds (-p:NcpReleaseBuild=true) need a confirmation token, and the install must be rebuilt WITHOUT the flag afterwards.",
     "why": "A release-flagged DLL reports itself as an official build and bypasses the 'Dev build' status line."},
    {"id": "fix-plugins", "enforced": "info", "topic": "release",
     "rule": "Fix plugins (FP1, FP2...) are for emergencies only, fully tested first (re_notes/fix_plugins/TEMPLATE.md), and every one is built into the next release. See LTS_POLICY.md.",
     "why": "They reach every player at once. package_addon.ps1 and package_release.ps1 refuse anything else."},
    {"id": "patchnotes-same-pass", "enforced": "warn", "topic": "docs",
     "rule": "Every user-facing change gets a PATCHNOTES.md entry in the same pass, with exactly one heading of each kind per release.",
     "why": "PATCHNOTES is the curated record; duplicate headings were a real recurring bug."},
    {"id": "diagnostics-gated", "enforced": "warn", "topic": "code",
     "rule": "Diagnostics, per-call logging and dev tooling ship behind off-by-default [Developer] ini keys. Never log per frame or per call unconditionally.",
     "why": "Unconditional diag logging produced 200-400 MB logs and stutter."},
    {"id": "sprintf-safety", "enforced": "info", "topic": "code",
     "rule": "Never format into a buffer sized by eye. proxy_d3d9 force-includes ncp_safe_sprintf.h (truncating sprintf_s/strcpy_s/strcat_s); security/ and tools/ are not covered.",
     "why": "This UCRT fails fast on overflow instead of truncating; it crashed launch six times."},
    {"id": "no-fixed-rvas", "enforced": "info", "topic": "code",
     "rule": "x64 hooks resolve by signature scan, including data tables; read table RVAs from sig-scanned instruction operands, never constants.",
     "why": "A game update invalidates fixed addresses."},
    {"id": "mp-audit", "enforced": "info", "topic": "code",
     "rule": "Gameplay hooks install only under iw5sp.exe. Any exe-agnostic call site must be audited for MP safety, not just the installer gate.",
     "why": "Two real MP regressions came from exe-agnostic paths outside the gated installer."},
    {"id": "no-aim-assist", "enforced": "info", "topic": "scope",
     "rule": "No aim assist and no reading live gameplay-entity memory for aiming or targeting. The plugin Core API deliberately exposes no entity data.",
     "why": "Permanently removed scope; it is the class of behaviour that risks account bans."},
    {"id": "re-the-contract", "enforced": "info", "topic": "method",
     "rule": "For every hook or call into the game, reverse-engineer the native contract (inputs, required state, real callers, proven identities). Verify an assumption before building on it; compare against the x86 original when porting.",
     "why": "Inferred identities (for example a dispatcher case) were wrong more than once."},
    {"id": "never-disable-essential", "enforced": True, "topic": "config",
     "rule": "Never re-enable [Experimental] ImagePoolOverflowFallback, and never disable the image pool pump or ImagePoolRealExpansion as a 'fix'.",
     "why": "The first caused a full-system crash; the others are required for texture upscaling to load."},
    {"id": "unsecured-mode", "enforced": True, "topic": "config",
     "rule": "[Plugins] Enabled=1 puts the mod in UNSECURED MODE. Setting it needs an explicit confirmation token.",
     "why": "Third-party plugins get full access to the game and to NCP."},
    {"id": "public-docs-clean", "enforced": "check", "topic": "docs",
     "rule": "Public docs must stay free of internal incident detail, session links and game content. Run docs_hygiene_check before committing doc changes.",
     "why": "The repo is public and history is effectively permanent."},
    {"id": "done-means-verified", "enforced": "info", "topic": "method",
     "rule": "Report outcomes faithfully: build-verified is not tested in game. Say which one a change is.",
     "why": "Several earlier 'fixed' claims turned out to be unverified."},
]

FORBIDDEN_STAGE_SUFFIXES = (".pfx", ".p12", ".pem", ".key", ".snk", ".jks", ".exe", ".dll", ".pdb", ".dmp", ".ff", ".iwd", ".iwi", ".gsc", ".gscbin", ".lib", ".exp", ".obj", ".zip")
# .iwi under custom_assets and .dll under third_party are intentional repo content; handled by ALLOWED_STAGE_PREFIXES.
ALLOWED_STAGE_PREFIXES = (
    "proxy_d3d9/custom_assets/",
    "assets/zones/",
    "proxy_d3d9/third_party/",
    "dxvk/",
    "tools/iw5oat/",
)
FORBIDDEN_STAGE_FRAGMENTS = ("decompiled", "/_extracted", "game_scripts", "crashdumps", "hangdump_")

# Config keys the server refuses to set, with the reason.
CONFIG_DENY = {
    ("Experimental", "ImagePoolOverflowFallback"): ("1", "Caused a full-system crash. Never re-enable."),
    ("Experimental", "ImagePoolRealExpansion"): ("0", "Essential for texture loading. Never disable as a fix."),
    ("Experimental", "ImagePoolPump"): ("0", "Essential for texture loading. Never disable as a fix."),
}
CONFIRM_CONFIG = {("Plugins", "Enabled"): ("1", "config_set_unsecured_plugins")}


def rules_text(topic: str | None = None) -> str:
    out = []
    for r in RULES:
        if topic and topic.lower() not in (r["topic"], r["id"]):
            continue
        enf = r["enforced"]
        tag = {True: "ENFORCED", "warn": "WARNS", "check": "CHECKABLE", "info": "GUIDANCE"}.get(enf, str(enf))
        out.append(f"[{tag}] {r['id']} ({r['topic']}): {r['rule']}\n    why: {r['why']}")
    return "\n".join(out) if out else f"No rules for topic {topic!r}. Topics: " + ", ".join(sorted({r['topic'] for r in RULES}))
