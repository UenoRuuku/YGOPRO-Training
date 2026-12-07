"""Fetch the locked Windows build dependencies; no global PATH changes."""
from pathlib import Path, PurePosixPath
from concurrent.futures import ThreadPoolExecutor
import argparse
import hashlib
import json
import shutil
import tarfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parent.parent
LOCK = Path(__file__).with_name("windows-dependencies.json")


def sha256(file):
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        for block in iter(lambda: stream.read(4 * 1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def inside(parent, relative):
    parts = PurePosixPath(relative).parts
    if not parts or PurePosixPath(relative).is_absolute() or any(p in ("..", ".") or ":" in p or "\\" in p for p in parts):
        raise ValueError("Unsafe dependency path: " + relative)
    target = parent.joinpath(*parts)
    if not target.resolve().is_relative_to(parent.resolve()):
        raise ValueError("Dependency path escapes target: " + relative)
    return target


def fetch(package, cache):
    archive = inside(cache, package["archive"])
    if archive.is_file() and sha256(archive) == package["sha256"]:
        print("CACHED " + package["name"], flush=True)
        return archive
    partial = archive.with_suffix(archive.suffix + ".partial")
    request = urllib.request.Request(package["url"], headers={"User-Agent": "YGOPRO-Training-setup"})
    try:
        with urllib.request.urlopen(request, timeout=45) as source, partial.open("wb") as dest:
            shutil.copyfileobj(source, dest)
        if sha256(partial) != package["sha256"]:
            raise ValueError("SHA256 mismatch: " + package["name"])
        partial.replace(archive)
    finally:
        partial.unlink(missing_ok=True)
    print("DOWNLOADED " + package["name"], flush=True)
    return archive


def unpack(package, archive, root, force=False):
    target = inside(root, package["target"])
    marker = target / ".dependency-source.json"
    if not force and marker.is_file() and json.loads(marker.read_text(encoding="utf-8")).get("sha256") == package["sha256"]:
        print("READY " + package["name"], flush=True)
        return
    target.mkdir(parents=True, exist_ok=True)

    def destination(name):
        # Validate before stripping the archive's top-level directory.
        inside(target, name)
        parts = PurePosixPath(name).parts[package["strip_components"]:]
        return inside(target, "/".join(parts)) if parts else None

    if zipfile.is_zipfile(archive):
        with zipfile.ZipFile(archive) as source:
            for info in source.infolist():
                dest = destination(info.filename)
                if dest is None:
                    continue
                if info.is_dir():
                    dest.mkdir(parents=True, exist_ok=True)
                else:
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    with source.open(info) as src, dest.open("wb") as dst:
                        shutil.copyfileobj(src, dst)
    else:
        with tarfile.open(archive) as source:
            for info in source:
                dest = destination(info.name)
                if dest is None:
                    continue
                if info.isdir():
                    dest.mkdir(parents=True, exist_ok=True)
                elif info.isfile():
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    with source.extractfile(info) as src, dest.open("wb") as dst:
                        shutil.copyfileobj(src, dst)
    marker.write_text(json.dumps(package, indent=2) + "\n", encoding="utf-8")
    print("EXTRACTED " + package["name"], flush=True)


def prepare(root):
    mini = root / "downloads/miniaudio-source/extras"
    (root / "miniaudio/extras").mkdir(parents=True, exist_ok=True)
    for name in ("miniaudio.c", "miniaudio.h"):
        shutil.copy2(mini / "miniaudio_split" / name, root / "miniaudio" / name)
    shutil.copytree(mini / "decoders", root / "miniaudio/extras/decoders", dirs_exist_ok=True)
    for src, dst in (
        ("jpeg/src/jversion.h.in", "jpeg/src/jversion.h"),
        ("png/scripts/pnglibconf.h.prebuilt", "png/pnglibconf.h"),
        ("premake/event/msvc-event-config.h", "event/include/event2/event-config.h"),
        ("event/WIN32-Code/nmake/evconfig-private.h", "event/include/evconfig-private.h"),
        ("build-tools/premake/premake5.exe", "premake5.exe"),
    ):
        shutil.copy2(root / src, root / dst)
    for child in (root / "premake").iterdir():
        if child.is_dir():
            shutil.copytree(child, root / child.name, dirs_exist_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=ROOT / "downloads")
    parser.add_argument("--force", action="store_true", help="Re-extract even when source markers match")
    args = parser.parse_args()
    lock = json.loads(LOCK.read_text(encoding="utf-8"))
    if lock["format"] != 1:
        parser.error("Unsupported dependency lock format")
    args.cache.mkdir(parents=True, exist_ok=True)
    packages = lock["packages"]
    with ThreadPoolExecutor(max_workers=4) as pool:
        archives = list(pool.map(lambda package: fetch(package, args.cache), packages))
    for package, archive in zip(packages, archives):
        unpack(package, archive, ROOT, args.force)
    prepare(ROOT)
    print("Dependencies ready. Build with: python tools/build_windows.py", flush=True)


if __name__ == "__main__":
    main()
