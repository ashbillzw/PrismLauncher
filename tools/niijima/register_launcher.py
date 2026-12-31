"""Build a Windows runtime update ZIP and publish it beside latest.json."""
import argparse
from pathlib import Path
import re
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

from register_pack import (DEFAULT_REGISTRY, history, integrity_enabled, load_tables,
                           publish, read_json, registration_lock)

VERSION = Path(__file__).resolve().parents[2] / "launcher/resources/niijima/version.json"
EXE = "niijima-launcher.exe"
# Only program files. Never include settings, UserData, instances or the release config.
RUNTIME = re.compile(
    r"niijima-launcher(?:_filelink)?\.exe|[\w.-]+\.dll|jars/[\w.-]+\.jar|"
    r"(?:iconengines|imageformats|platforms|styles|tls)/[\w.-]+\.dll|"
    r"translations/[\w.-]+\.qm", re.ASCII | re.IGNORECASE)


def runtime_files(root):
    if not (root / EXE).is_file():
        raise ValueError(f"Missing {EXE}")
    for path in sorted(root.iterdir()):
        if path.is_symlink() or getattr(path, "is_junction", lambda: False)():
            raise ValueError(f"Linked item: {path}")
        if path.is_dir() and path.name in {"iconengines", "imageformats", "jars", "platforms", "styles", "tls", "translations"}:
            for child in sorted(path.iterdir()):
                name = child.relative_to(root).as_posix()
                if child.is_file() and not child.is_symlink() and RUNTIME.fullmatch(name):
                    yield name, child
        elif path.is_file() and RUNTIME.fullmatch(path.name):
            yield path.name, path


def register_launcher(runtime, packs, registry=DEFAULT_REGISTRY, config=None, version_file=VERSION):
    version = read_json(version_file.read_bytes())
    key, label = version["id"], version["version"]
    if not re.fullmatch(r"[1-9][0-9]*", key) or int(key) >= 2**64 or not isinstance(label, str) or not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9.+_-]*", label):
        raise ValueError("Invalid launcher version")
    verify = integrity_enabled(config, packs)
    packs.mkdir(parents=True, exist_ok=True)
    registry.parent.mkdir(parents=True, exist_ok=True)
    paths = list(dict.fromkeys([registry.resolve(), (packs / "latest.json").resolve()]))
    with registration_lock(paths), tempfile.TemporaryDirectory(dir=packs) as work:
        tables = load_tables(paths)
        entries = history(tables)
        legacy = f"launcher-{key}.zip"
        name = f"新岛启动器 v{label}-r{key}.zip"
        target = packs / (legacy if entries.get(key, {}).get("file") == legacy else name)
        if key not in entries and int(key) <= max(map(int, entries), default=0):
            raise ValueError("Launcher ID must advance")
        if key in entries and (entries[key]["version"] != label or entries[key]["file"] != target.name):
            raise ValueError("Launcher ID already assigned")
        stage = Path(work) / target.name
        with ZipFile(stage, "x", ZIP_DEFLATED) as archive:
            for name, path in runtime_files(runtime):
                archive.write(path, name)
        if target.exists():
            with ZipFile(stage) as new, ZipFile(target) as old:
                def content(z):
                    return [(i.filename, i.file_size, i.CRC) for i in z.infolist()]
                if content(new) != content(old):
                    raise ValueError("Changed launcher requires a new ID")
            stage = None
        publish(paths, tables, None, key, label, target, verify, stage)
    print(f"launcher {key} ({label}): {target}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path, help="Clean runtime from cmake --install")
    parser.add_argument("packs", type=Path)
    dest = parser.add_mutually_exclusive_group()
    dest.add_argument("--registry", type=Path, default=DEFAULT_REGISTRY)
    dest.add_argument("--standalone", action="store_true")
    parser.add_argument("--config", type=Path)
    args = parser.parse_args()
    register_launcher(args.runtime.resolve(), args.packs.resolve(),
                      args.packs / "latest.json" if args.standalone else args.registry, args.config)
