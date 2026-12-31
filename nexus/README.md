# Nexus Mods page source

> [!CAUTION]
> ## Nexus is sunset
> **Since 31 December 2026, no new version is uploaded to Nexus Mods.** Don't add releases, changelogs or features to that page any more.
>
> - **Nexus keeps one file: the LTS, `v0.0.6-x64`.** People can simply use it, and update from inside the game whenever they want to. The LTS is on GitHub, too.
> - **Everything newer is on [GitHub](https://github.com/k8se10/MW32011NCP/releases) only**, or comes through the updater in the game.
> - **The automatic upload is switched off** (`.github/workflows/nexus-upload.yml`). Leave it off: it would put the next release in the LTS's place as the main file.
> - **Bug reports go to [GitHub Issues](https://github.com/k8se10/MW32011NCP/issues).**
>
> The page itself stays up, so that everybody who looks for the mod there finds the way.

This folder holds the text of that page. The notice posted there on 31 December 2026 is `lts-only-announcement.bbcode.txt`.

## Markdown is the source of truth; BBCode is a mirror

Nexus renders BBCode, not Markdown, so every rich-formatted field has two
files: a `.md` source you actually edit, and a `.bbcode.txt` mirror you paste
into Nexus. **Edit the `.md` file first, then hand-update its `.bbcode.txt`
mirror to match** — there's no build step, this is small and infrequent
enough that a disciplined manual mirror is simpler than tooling. The mapping
is direct and mechanical:

| Markdown | BBCode |
|---|---|
| `# Title` | `[center][size=6][b]Title[/b][/size][/center]` |
| `## Section` | `[size=4][b]Section[/b][/size]` |
| `**bold**` | `[b]bold[/b]` |
| `*italic*` | `[i]italic[/i]` |
| `` `code` `` | `[font=Courier New]code[/font]` |
| `[text](url)` | `[url=url]text[/url]` |
| `- list item` | `[list][*]item[/list]` |
| A horizontal section break | `[hr]` |

| File | Nexus field | Source |
|---|---|---|
| `summary.txt` | "Summary" (short blurb shown in search/listing) | Plain text, no Markdown/BBCode needed — edit directly. Hard 350-char Nexus limit. |
| `description.md` → `description.bbcode.txt` | "Description" (main page body) | Edit the `.md`, mirror to the `.bbcode.txt`. No hard length limit, but keep it scannable. |
| `changelog.md` → `changelog.bbcode.txt` | "Changelog" tab | Edit the `.md`, mirror to the `.bbcode.txt`. Condensed from `PATCHNOTES.md` — link there for full detail rather than reproducing everything. |
| `changelog-oneline.bbcode.txt` | Per-file-upload "changelog" box (the short one shown when uploading a new file version) | Simple enough (one bolded version tag per line) to author directly in BBCode — same content as `changelog.md`, compressed to one line per version. |
| `credits.md` → `credits.bbcode.txt` | "Credits" field (Permissions/Credits tab) | Edit the `.md`, mirror to the `.bbcode.txt`. |
| `page-metadata.md` | Category / tags / requirements / install-instructions fields | Plain Markdown, internal reference only — Nexus has no single free-text field for most of this, it's separate form fields/dropdowns when actually creating the page. |
| `zip-description.txt` | The per-file "Description" box on the Files tab | Plain text, edit directly. Describes what's IN that specific archive — update whenever a new archive is uploaded. |

## When this folder still changes

Only in two cases:

1. **Another release becomes the LTS.** Upload its zip by hand as the main file, archive the old one, and put the new version into
   `description.md`, `summary.txt` and `zip-description.txt` (mirror `description.md` to `description.bbcode.txt`).
2. **Something on the page is wrong**, a link for example.

The changelog files end with `v0.0.8-x64` and are not continued. Every change is in [PATCHNOTES.md](../PATCHNOTES.md).
