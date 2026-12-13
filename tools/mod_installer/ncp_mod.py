#!/usr/bin/env python3
"""ncp_mod: install and remove MW3 (x64) zone mods, with backups.

A mod package carries only its own scripts and small edits. The zone is rebuilt on this machine from the player's own
files with the zone tool (Unlinker/Linker), so no game content is shared. The result is written to <game>\\mods\\zones,
which the NCP mod loads in place of the game's own file ([General] ModZones, switched on by install). The game's files
are never changed. Each changed script, entity list and table has its original saved under <game>\\mods\\backup.
Removing a mod rebuilds with whatever is left; removing the last one deletes the rebuilt zone.

A package is a folder or .zip with mod.json:

    {"name": "my_mod", "version": "1", "author": "me",
     "zones": {"so_survival_mp_dome": {
        "add_scripts": ["maps/my_mod.gsc"],
        "hooks": [{"script": "maps/so_survival_mp_dome", "function": "main", "call": "maps\\\\my_mod::init"}],
        "add_entities": "entities.mapents",
        "remove_entities": [{"1673": "some_targetname"}],
        "table_rows": {"sp/so_survival/tier_2.csv": "rows.csv"}}}}

Scripts execute inside the game. Read them before installing a mod you did not write.

    python ncp_mod.py inspect <package>
    python ncp_mod.py install <package> [--yes]
    python ncp_mod.py uninstall <name>
    python ncp_mod.py list
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_TOOLS = HERE.parent / "iw5oat" / "build" / "bin" / "Release_x64"
DEFAULT_GAME = Path(r"D:\SteamLibrary\steamapps\common\Call of Duty Modern Warfare 3")
ZONE_KEYS = {"add_scripts", "hooks", "add_entities", "remove_entities", "table_rows"}
NAME = re.compile(r"^[a-z0-9_]{1,48}$")
ASSET = re.compile(r"^[a-z0-9_]+(/[a-z0-9_]+)*(\.csv)?$")


class Refused(Exception):
    pass


def safe(base: Path, relative: str) -> Path:
    """A file inside the package; nothing outside it."""
    path = (base / relative).resolve()
    if not path.is_relative_to(base.resolve()) or not path.is_file():
        raise Refused(f"package file missing or outside the package: {relative}")
    return path


def open_package(source: Path, scratch: Path) -> tuple[Path, dict]:
    if source.is_file() and source.suffix.lower() == ".zip":
        target = scratch / "package"
        with zipfile.ZipFile(source) as z:
            if len(z.infolist()) > 200 or sum(i.file_size for i in z.infolist()) > 32 << 20:
                raise Refused("package is too large")
            for info in z.infolist():
                out = (target / info.filename).resolve()
                if not out.is_relative_to(target.resolve()):
                    raise Refused(f"unsafe path in zip: {info.filename}")
            z.extractall(target)
        source = target
    manifest_path = source / "mod.json"
    if not manifest_path.is_file():
        raise Refused("no mod.json in the package")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    validate(source, manifest)
    return source, manifest


def validate(base: Path, manifest: dict) -> None:
    if not NAME.match(str(manifest.get("name", ""))):
        raise Refused("name must be lower case letters, digits and underscores")
    zones = manifest.get("zones")
    if not isinstance(zones, dict) or not zones:
        raise Refused("mod.json has no zones")
    for zone, edits in zones.items():
        if not NAME.match(zone) or zone.startswith("mp_") or zone.endswith("_mp"):
            raise Refused(f"{zone}: not a single player / Survival zone")
        unknown = set(edits) - ZONE_KEYS
        if unknown:
            raise Refused(f"{zone}: unknown keys {sorted(unknown)}")
        for script in edits.get("add_scripts", []):
            if not script.endswith(".gsc") or not ASSET.match(script[:-4]):
                raise Refused(f"bad script name {script}")
            safe(base, script)
        for hook in edits.get("hooks", []):
            if not (ASSET.match(hook.get("script", "")) and NAME.match(hook.get("function", "").lower())
                    and re.match(r"^[a-z0-9_\\]+::[a-z0-9_]+$", hook.get("call", ""))):
                raise Refused(f"bad hook {hook}")
        if "add_entities" in edits:
            safe(base, edits["add_entities"])
        for table, rows in edits.get("table_rows", {}).items():
            if not (table.endswith(".csv") and ASSET.match(table)):
                raise Refused(f"bad table name {table}")
            safe(base, rows)


# ---- edits ----------------------------------------------------------------------------------------------------------

def add_hook(text: str, function: str, call: str) -> str:
    """Puts `thread <call>();` as the first statement of `function` in a decompiled script."""
    match = re.search(rf"(?mi)^{re.escape(function)}\s*\([^)]*\)\s*\n\{{[^\n]*\n", text)
    if not match:
        raise Refused(f"function {function} not found for the hook")
    return text[:match.end()] + f"    thread {call}();\n" + text[match.end():]


def entities(text: str) -> list[str]:
    return re.findall(r"\{\n.*?\n\}", text.replace("\r\n", "\n"), re.S)


def edit_entities(original: str, add: str, remove: list[dict]) -> str:
    kept = entities(original)
    for wanted in remove:
        lines = [f'{key} "{value}"' for key, value in wanted.items()]
        before = len(kept)
        kept = [e for e in kept if not all(line in e.split("\n") for line in lines)]
        if len(kept) == before:
            print(f"  note: no entity matched {wanted}")
    return "\n".join(kept + entities(add)) + "\n"


def edit_table(original: str, rows: str) -> str:
    """Rows replace the row with the same first column, or are appended."""
    table = [line for line in original.replace("\r\n", "\n").split("\n") if line]
    index = {line.split(",", 1)[0]: i for i, line in enumerate(table)}
    for row in rows.replace("\r\n", "\n").split("\n"):
        if not row.strip():
            continue
        key = row.split(",", 1)[0]
        if key in index:
            table[index[key]] = row
        else:
            index[key] = len(table)
            table.append(row)
    return "\n".join(table) + "\n"


# ---- zone tool ------------------------------------------------------------------------------------------------------

def run(command: list, log: Path) -> None:
    result = subprocess.run([str(c) for c in command], capture_output=True, text=True, errors="replace", timeout=600)
    log.write_text(result.stdout + result.stderr, encoding="utf-8")
    if result.returncode != 0:
        raise Refused(f"{Path(str(command[0])).name} failed ({result.returncode}):\n" + (result.stdout + result.stderr)[-1500:])


def build_zone(zone: str, original: Path, mods: list[tuple[Path, dict]], tools: Path, work: Path) -> tuple[Path, dict]:
    """Returns the rebuilt zone and the originals of every asset that was changed."""
    dump, overrides = work / "dump", work / "overrides"
    # the zone tool picks the zone's name from the file name, so the backup copy keeps it
    run([tools / "Unlinker.exe", "--no-color", "-o", f"{dump.as_posix()}/?zone?", original], work / "unlink.log")
    dumped, decompiled = dump / zone, dump / "decompiled" / zone
    zone_list_path = dumped / "zone_source" / f"{zone}.zone"
    zone_list = zone_list_path.read_text(encoding="utf-8").rstrip("\n").split("\n")
    changed: dict[str, str] = {}  # asset file -> current text
    originals: dict[str, str] = {}

    def current(name: str, source: Path) -> str:
        if name not in changed:
            if not source.is_file():
                raise Refused(f"{zone} has no asset file {name}")
            originals[name] = changed[name] = source.read_text(encoding="utf-8", errors="surrogateescape")
        return changed[name]

    for base, manifest in mods:
        edits = manifest["zones"][zone]
        for script in edits.get("add_scripts", []):
            asset = script[:-4]
            if f"scriptfile,{asset}" in zone_list or (decompiled / script).is_file():
                raise Refused(f"{manifest['name']}: {script} already exists in {zone}; pick another name")
            zone_list.append(f"scriptfile,{asset}")
            changed[script] = safe(base, script).read_text(encoding="utf-8")
        for hook in edits.get("hooks", []):
            name = hook["script"] + ".gsc"
            changed[name] = add_hook(current(name, decompiled / name), hook["function"], hook["call"])
        if "add_entities" in edits or "remove_entities" in edits:
            found = sorted((dumped / "maps").rglob("*.mapents"))
            if not found:
                raise Refused(f"{zone} has no entity list")
            name = found[0].relative_to(dumped).as_posix()
            add = safe(base, edits["add_entities"]).read_text(encoding="utf-8") if "add_entities" in edits else ""
            changed[name] = edit_entities(current(name, found[0]), add, edits.get("remove_entities", []))
        for table, rows in edits.get("table_rows", {}).items():
            changed[table] = edit_table(current(table, dumped / table), safe(base, rows).read_text(encoding="utf-8"))

    for name, text in changed.items():
        out = overrides / name
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(text, encoding="utf-8", errors="surrogateescape", newline="\n")
    (work / "source").mkdir()
    (work / "source" / f"{zone}.zone").write_text("\n".join(zone_list) + "\n", encoding="utf-8")
    run([tools / "Linker.exe", "--no-color", "--x64", "--base-folder", overrides,
         "--source-search-path", (work / "source").as_posix(), "--asset-search-path", overrides.as_posix(),
         "--output-folder", (work / "out").as_posix(), "-l", original, zone], work / "link.log")
    built = work / "out" / f"{zone}.ff"
    if not built.is_file():
        raise Refused("the zone tool produced no file; see link.log")
    return built, originals


# ---- game folder ----------------------------------------------------------------------------------------------------

def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class Game:
    def __init__(self, root: Path):
        self.root = root
        self.mods = root / "mods"
        self.state_path = self.mods / "ncp_mods.json"
        if not (root / "zone").is_dir():
            raise Refused(f"no zone folder in {root}")
        self.state = json.loads(self.state_path.read_text(encoding="utf-8")) if self.state_path.is_file() \
            else {"order": [], "zones": {}}

    def zone_file(self, zone: str) -> Path:
        """The game's own zone, only ever read."""
        for folder in sorted((self.root / "zone").iterdir()):
            path = folder / f"{zone}.ff"
            if path.is_file():
                return path
        raise Refused(f"the game has no zone {zone}")

    def save(self) -> None:
        self.mods.mkdir(exist_ok=True)
        temp = self.state_path.with_suffix(".tmp")
        temp.write_text(json.dumps(self.state, indent=2), encoding="utf-8")
        os.replace(temp, self.state_path)

    def installed(self) -> list[tuple[Path, dict]]:
        out = []
        for name in self.state["order"]:
            base = self.mods / "installed" / name
            out.append((base, json.loads((base / "mod.json").read_text(encoding="utf-8"))))
        return out

    def stale(self) -> list[str]:
        """Zones rebuilt from a game file that has since changed (update or Steam verify)."""
        return [zone for zone, entry in self.state["zones"].items() if digest(self.zone_file(zone)) != entry["original"]]

    def patched_hooks(self, mods: list[tuple[Path, dict]], tools: Path) -> list[tuple[Path, dict]]:
        """The game's patch_<zone> replaces some of a zone's scripts, so a hook into one of those is applied to the
        patch zone as well; in the zone alone it would never run."""
        listed: dict[str, set[str]] = {}
        out = []
        for base, manifest in mods:
            manifest = json.loads(json.dumps(manifest))
            for zone, edits in list(manifest["zones"].items()):
                patch = f"patch_{zone}"
                if zone.startswith("patch_") or not edits.get("hooks"):
                    continue
                if patch not in listed:
                    try:
                        path = self.zone_file(patch)
                    except Refused:
                        listed[patch] = set()
                    else:
                        result = subprocess.run([str(tools / "Unlinker.exe"), "--no-color", "--list", str(path)],
                                                capture_output=True, text=True, errors="replace", timeout=600)
                        if result.returncode != 0:
                            raise Refused(f"could not read {patch}")
                        listed[patch] = set(re.findall(r"(?m)^scriptfile, (\S+)", result.stdout))
                hooks = [h for h in edits["hooks"] if h["script"] in listed[patch]]
                if hooks:
                    manifest["zones"].setdefault(patch, {}).setdefault("hooks", []).extend(hooks)
            out.append((base, manifest))
        return out

    def apply(self, mods: list[tuple[Path, dict]], tools: Path) -> None:
        """Rebuild every modded zone with the given mods. Nothing is written until every zone builds."""
        mods = self.patched_hooks(mods, tools)
        zones = set(self.state["zones"]) | {zone for _, manifest in mods for zone in manifest["zones"]}
        out_dir = self.mods / "zones"
        with tempfile.TemporaryDirectory(prefix="ncp_mod_") as temp:
            ready = []
            for zone in sorted(zones):
                original = self.zone_file(zone)
                users = [m for m in mods if zone in m[1]["zones"]]
                if not users:
                    ready.append((zone, None, {}))
                    continue
                work = Path(temp) / zone
                work.mkdir()
                built, originals = build_zone(zone, original, users, tools, work)
                ready.append((zone, built, originals))
            for zone, built, originals in ready:
                target = out_dir / f"{zone}.ff"
                if built is None:
                    target.unlink(missing_ok=True)
                    self.state["zones"].pop(zone, None)
                    print(f"  {zone}: the game loads its own file again")
                    continue
                for name, text in originals.items():  # per asset backups, for reading and comparing
                    out = self.mods / "backup" / zone / name
                    out.parent.mkdir(parents=True, exist_ok=True)
                    out.write_text(text, encoding="utf-8", errors="surrogateescape", newline="\n")
                out_dir.mkdir(parents=True, exist_ok=True)
                temp_file = target.with_suffix(".ff.new")
                shutil.copy2(built, temp_file)
                os.replace(temp_file, target)
                self.state["zones"][zone] = {"original": digest(self.zone_file(zone))}
                print(f"  {zone}: rebuilt into mods\\zones")


def enable_mod_zones(root: Path) -> None:
    ini = root / "mw3ncp_config.ini"
    if not ini.is_file():
        print("  note: no mw3ncp_config.ini yet; set ModZones=1 under [General] after the first launch with NCP")
        return
    text = ini.read_bytes()
    new, count = re.subn(rb"(?m)^ModZones=\d+", b"ModZones=1", text)
    if not count:  # a config from before the setting existed
        end = b"\r\n" if b"\r\n" in text else b"\n"
        new, count = re.subn(rb"(?m)^\[General\]\r?\n", lambda m: m.group(0) + b"ModZones=1" + end, text)
    if not count:
        print("  note: set ModZones=1 under [General] in mw3ncp_config.ini")
    elif new != text:
        ini.write_bytes(new)
        print("  switched on [General] ModZones in mw3ncp_config.ini")


def show(base: Path, manifest: dict) -> None:
    print(f"{manifest['name']} {manifest.get('version', '')} by {manifest.get('author', 'unknown')}")
    for zone, edits in manifest["zones"].items():
        print(f"\n== changes to {zone} ==\n{json.dumps(edits, indent=2)}")
    for path in sorted(base.rglob("*")):
        if path.is_file() and path.name != "mod.json":
            print(f"\n----- {path.relative_to(base).as_posix()} -----")
            # control characters are shown escaped so a file cannot redraw the terminal
            text = path.read_text(encoding="utf-8", errors="replace")
            print("".join(c if c in "\n\t" or c.isprintable() else repr(c)[1:-1] for c in text))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--game", type=Path, default=DEFAULT_GAME)
    parser.add_argument("--tools", type=Path, default=DEFAULT_TOOLS)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("inspect").add_argument("package", type=Path)
    install = sub.add_parser("install")
    install.add_argument("package", type=Path)
    install.add_argument("--yes", action="store_true", help="do not ask before installing")
    sub.add_parser("uninstall").add_argument("name")
    sub.add_parser("list")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="ncp_pkg_") as temp:
        try:
            if args.command == "inspect":
                show(*open_package(args.package, Path(temp)))
                return 0
            game = Game(args.game)
            if args.command == "list":
                for _, manifest in game.installed():
                    print(f"{manifest['name']} {manifest.get('version', '')}: {', '.join(manifest['zones'])}")
                for zone in game.stale():
                    print(f"  {zone}: the game's file has changed since it was rebuilt; reinstall its mods")
                return 0
            if subprocess.run(["tasklist"], capture_output=True, text=True).stdout.lower().count("iw5sp.exe"):
                raise Refused("close the game first")
            if args.command == "install":
                base, manifest = open_package(args.package, Path(temp))
                name = manifest["name"]
                show(base, manifest)
                if not args.yes and input("\nThese scripts will run inside your game. Install? [y/N] ").lower() != "y":
                    return 1
                others = [m for m in game.installed() if m[1]["name"] != name]
                game.apply(others + [(base, manifest)], args.tools)
                target = game.mods / "installed" / name
                shutil.rmtree(target, ignore_errors=True)
                shutil.copytree(base, target)
                game.state["order"] = [n for n in game.state["order"] if n != name] + [name]
                game.save()
                enable_mod_zones(game.root)
                print(f"installed {name}")
            else:
                mods = game.installed()
                gone = [m for m in mods if m[1]["name"] == args.name]
                if not gone:
                    raise Refused(f"{args.name} is not installed")
                game.apply([m for m in mods if m[1]["name"] != args.name], args.tools)
                game.state["order"].remove(args.name)
                game.save()
                shutil.rmtree(game.mods / "installed" / args.name, ignore_errors=True)
                print(f"removed {args.name}")
            return 0
        except (Refused, OSError, ValueError) as error:
            print(f"refused: {error}", file=sys.stderr)
            return 1


if __name__ == "__main__":
    sys.exit(main())
