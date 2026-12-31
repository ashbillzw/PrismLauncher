"""Stamp and register a Niijima distribution ZIP. Run on the Windows packaging host."""
import argparse
import hashlib
from contextlib import ExitStack, contextmanager
import json
import msvcrt
import os
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import BadZipFile, ZipFile

MARKER = "overrides/niijima-pack.json"
INDEX = "modrinth.index.json"
DEFAULT_REGISTRY = Path.home() / ".niijima/releases/latest.json"


def read_json(data):
    return json.loads(data.decode("utf-8-sig"))


def encode(data):
    return (json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode()


@contextmanager
def registration_lock(paths):
    # Maintenance and standalone writers may share either index.
    with ExitStack() as stack:
        for path in sorted(paths):
            lock = path.with_suffix(".registration.lock")
            handle = stack.enter_context(open(lock, "a+b", opener=lambda p, flags: os.open(p, flags | os.O_TEMPORARY)))
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        yield


def payload_entries(archive):
    return sorted((e.filename, e.CRC, e.file_size) for e in archive.infolist() if e.filename != MARKER and not e.is_dir())


def channel_table(table):
    if "channels" not in table:
        flat = {k: table.pop(k) for k in list(table) if k.isdecimal()}
        table["channels"] = {"master": flat}
    for field in ("channels", "cdks", "launcher"):
        if field in table and not isinstance(table[field], dict):
            raise ValueError(f"Invalid index field: {field}")
    return table


def integrity_enabled(config, packs):
    if config is None:
        config = packs / "niijima-release.json"
        if not config.exists():
            return True
    enabled = read_json(config.read_bytes()).get("verifyDownloads", True)
    if not isinstance(enabled, bool):
        raise ValueError("verifyDownloads must be a boolean")
    return enabled


def file_hash(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def load_tables(paths):
    tables = [channel_table(read_json(p.read_bytes()) if p.exists() else {}) for p in paths]
    for table in tables:
        if "cdks" not in table:
            table["cdks"] = dict(tables[0].get("cdks", {}))
        for code, channel in table["cdks"].items():
            if channel == "ashbill":
                table["cdks"][code] = "admin"
    return tables


def history(tables, channel=None):
    entries = {}
    for table in tables:
        releases = table.get("launcher", {}).get("update", {}) if channel is None else table["channels"].get(channel, {})
        for key, entry in releases.items():
            if not re.fullmatch(r"[1-9][0-9]*", key) or int(key) >= 2**64 or not isinstance(entry, dict):
                raise ValueError(f"Invalid release {channel}/{key}")
            prior = entries.setdefault(key, entry)
            if any(prior.get(k) != entry.get(k) for k in ("version", "file")):
                raise ValueError(f"Conflicting release {channel}/{key}")
    return entries


def publish(paths, tables, channel, key, version, target, verify, stage):
    digest = file_hash(stage or target) if verify else None
    for table in tables:
        entries = table.setdefault("launcher", {}).setdefault("update", {}) if channel is None else table["channels"].setdefault(channel, {})
        record = entries.setdefault(key, {"version": version, "file": target.name})
        if digest:
            if record.get("sha256", digest) != digest:
                raise ValueError(f"Existing checksum differs for {channel}/{key}")
            record["sha256"] = digest
    # Validate all immutable records before exposing a new artifact. Write the indexes last.
    if stage is not None:
        stage.rename(target)
    for path, table in zip(paths, tables):
        if path.exists() and read_json(path.read_bytes()) == table:
            continue
        with tempfile.TemporaryDirectory(dir=path.parent) as staging:
            tmp = Path(staging) / "latest.json"
            tmp.write_bytes(encode(table))
            os.replace(tmp, path)


def extend_options_range(source, target, previous, key):
    """Update the next build's template only for a verified consecutive master release."""
    if source.parent.name != "build" or source.name not in ("pack-test.zip", "pack.zip"):
        raise ValueError("not a standard build output")
    root = source.parent.parent / "pack/overrides"
    template = root / "niijima-pack.json"
    raw = template.read_bytes()
    data = read_json(raw)
    settings, = [f for f in data["migration"]["files"] if f["path"] == "options.txt" and f["mode"] == "mergeChangedKeys"]
    ranges = []
    for rule in settings["defaults"]:
        if rule.get("channel", "master") != "master":
            continue
        for i, item in enumerate(rule.get("fromPackIds", [])):
            match = re.fullmatch(r"@([1-9]\d*)-([1-9]\d*)", item)
            lo, hi = map(int, match.groups()) if match else (int(item), int(item))
            if not 0 < lo <= hi < int(key):
                raise ValueError("invalid or non-advancing range")
            if hi == int(key) - 1:
                ranges.append((rule, i, lo))
    if len(ranges) != 1:
        raise ValueError("no unique range ending at the preceding pack-id")
    rule, index, start = ranges[0]
    name = rule["file"]
    if not re.fullmatch(r"ashbill/migration/options\.txt\.defaults\.\d+", name):
        raise ValueError("unexpected baseline path")

    # Only CRLF/LF may differ. Compare actual registered ZIPs after test overrides.
    baseline = (root / name).read_bytes().replace(b"\r\n", b"\n")
    for path, expected in ((previous, str(int(key) - 1)), (target, key)):
        with ZipFile(path) as archive:
            marker = read_json(archive.read(MARKER))
            if marker.get("channel", "master") != "master" or marker.get("pack-id") != expected:
                raise ValueError("distribution ID mismatch")
            if not baseline or archive.read("overrides/options.txt").replace(b"\r\n", b"\n") != baseline:
                raise ValueError(f"options.txt differs from {name} at pack-id {expected}")
            if path == target and (marker.get("migration") != data["migration"]
                                   or archive.read("overrides/" + name).replace(b"\r\n", b"\n") != baseline):
                raise ValueError("build and working template differ")

    rule["fromPackIds"][index] = f"@{start}-{key}"
    with tempfile.TemporaryDirectory(dir=root) as staging:
        tmp = Path(staging) / template.name
        tmp.write_bytes(encode(data).replace(b"\n", b"\r\n" if b"\r\n" in raw else b"\n"))
        if template.read_bytes() != raw:
            raise ValueError("template edited during registration")
        os.replace(tmp, template)
    print(f"Migration defaults: {name} verified through master/{key} for the next build")


def register(source, packs, registry=DEFAULT_REGISTRY, channel="master", pack_id=None, config=None):
    verify = integrity_enabled(config, packs)
    packs.mkdir(parents=True, exist_ok=True)
    registry.parent.mkdir(parents=True, exist_ok=True)
    if channel == "ashbill":
        channel = "admin"
    with ZipFile(source) as archive:
        manifest = read_json(archive.read(INDEX))
        version = manifest["versionId"]
        if channel in ("master", "admin") and manifest.get("files"):
            raise ValueError("Launcher channels require a full ZIP")
        if channel in ("master", "admin") and str(version).endswith(".a") != (channel == "admin"):
            raise ValueError("Administrator suffix does not match the channel")
        if archive.namelist().count(MARKER) != 1:
            raise ValueError("Expected one Niijima pack marker")
        metadata = read_json(archive.read(MARKER))
        payload = payload_entries(archive)
        if not isinstance(metadata, dict):
            raise ValueError("Missing or invalid Niijima pack marker")
    if not channel or not all(c.isascii() and (c.isalnum() or c in "-_") for c in channel):
        raise ValueError("Invalid channel name")
    if channel.lower() in ("pcl", "fcl", "modrinth", "admin-pcl", "pcl-admin"):
        raise ValueError("This format is not a launcher channel")
    filename = ("" if channel in ("master", "admin") else f"{channel}-") + f"新岛铁道 v{version}.zip"
    if not isinstance(version, str) or not version.strip() or any(c in '<>:"/\\|?*' or ord(c) < 32 for c in version):
        raise ValueError("Invalid versionId for a ZIP filename")
    paths = list(dict.fromkeys([registry.resolve(), (packs / "latest.json").resolve()]))
    with registration_lock(paths), tempfile.TemporaryDirectory(dir=packs) as work:
        tables = load_tables(paths)
        entries = history(tables, channel)
        # A retry of an older admin release must keep its registered URL.
        if channel == "admin" and any(r["version"] == version and r["file"] == "admin-" + filename
                                      for r in entries.values()):
            filename = "admin-" + filename
        target = packs / filename
        if target.resolve() == source.resolve():
            raise ValueError("Source ZIP must be separate from distribution ZIP")
        matches = [k for k, v in entries.items() if v["version"] == version or v["file"] == filename]
        if matches and (len(matches) != 1 or entries[matches[0]]["version"] != version or entries[matches[0]]["file"] != filename):
            raise ValueError("Conflicting registration for this version or filename")
        key = matches[0] if matches else str(max(map(int, entries), default=0) + 1)
        if pack_id is not None:
            explicit = str(pack_id)
            if (matches and key != explicit) or (not matches and pack_id <= max(map(int, entries), default=0)):
                raise ValueError("Requested pack-id conflicts with the channel history")
            key = explicit
        if not 0 < int(key) < 2**64 or metadata.get("pack-id", key) != key or metadata.get("channel", channel) != channel:
            raise ValueError("Invalid or mismatched pack-id")
        metadata.pop("token", None)
        metadata["pack-id"] = key
        if channel != "master":
            metadata["channel"] = channel
        work = Path(work)
        stage = None
        if target.exists():
            with ZipFile(target) as archive:
                existing = read_json(archive.read(MARKER))
                existing.pop("token", None)
                if existing != metadata or payload_entries(archive) != payload:
                    raise ValueError("Existing distribution ZIP does not match the registration")
        else:
            stage = work / filename
            shutil.copyfile(source, stage)
            marker = work / MARKER
            marker.parent.mkdir()
            marker.write_bytes(encode(metadata))
            subprocess.run(["7z", "a", "-up1q1r2x2y2z2w2", str(stage), MARKER], cwd=work, check=True)
            with ZipFile(stage) as archive:
                if archive.namelist().count(MARKER) != 1 or read_json(archive.read(MARKER)) != metadata:
                    raise ValueError("Failed to stamp pack-id")
        publish(paths, tables, channel, key, version, target, verify, stage)
        if channel == "master" and not matches:
            try:
                prior = entries.get(str(int(key) - 1))
                if not prior or Path(prior["file"]).name != prior["file"]:
                    raise ValueError("preceding release unavailable")
                extend_options_range(source, target, packs / prior["file"], key)
            except (OSError, BadZipFile, KeyError, ValueError, TypeError) as exc:
                print(f"WARNING: master/{key} registered, migration range unchanged: {exc}. "
                      "Check the released options.txt and update niijima-pack.json manually.")
    print(f"{channel} pack-id {key}: {target}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zip", type=Path)
    parser.add_argument("packs", type=Path)
    parser.add_argument("--channel", default="master")
    parser.add_argument("--pack-id", type=int, help="Align a release with a numbered version on another channel")
    dest = parser.add_mutually_exclusive_group()
    dest.add_argument("--registry", type=Path, default=DEFAULT_REGISTRY, help="Additional maintenance index")
    dest.add_argument("--standalone", action="store_true", help="Only update the distribution index")
    parser.add_argument("--config", type=Path)
    args = parser.parse_args()
    register(args.zip.resolve(), args.packs.resolve(), args.packs / "latest.json" if args.standalone else args.registry,
             channel=args.channel, pack_id=args.pack_id, config=args.config)

