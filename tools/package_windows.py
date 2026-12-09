"""Create a clean Windows portable archive with version-specific resources."""
from pathlib import Path
import argparse
import hashlib
import shutil
import zipfile
from windows_icons import verify_icon

ROOT = Path(__file__).resolve().parent.parent
APP = "YGO-PRO-Training"
FOLDERS = ("fonts", "deck", "expansions", "textures", "pics", "sound", "script")
FILES = (APP + ".exe", "cards.cdb", "strings.conf", "lflist.conf")
LICENSES = (
    "ocgcore/LICENSE", "script/LICENSE", "lua/doc/readme.html",
    "event/LICENSE", "freetype/LICENSE.TXT", "freetype/docs/FTL.TXT",
    "freetype/docs/GPLv2.TXT", "jpeg/LICENSE.md", "jpeg/README.ijg",
    "png/LICENSE", "zlib/LICENSE", "lzma/COPYING", "lzma/COPYING.0BSD",
    "irrlicht/readme.txt", "miniaudio/external/ogg/COPYING",
    "miniaudio/external/opus/COPYING", "miniaudio/external/opusfile/COPYING",
    "miniaudio/external/vorbis/COPYING",
)


def sha256(file):
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        for block in iter(lambda: stream.read(4 * 1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="v0.1.4", choices=["v0.1", "v0.1.1", "v0.1.2", "v0.1.3", "v0.1.4"])
    parser.add_argument("--runtime", type=Path, default=ROOT / "bin/release/x64")
    parser.add_argument("--output", type=Path, default=None)
    args = parser.parse_args()
    runtime = args.runtime.resolve()
    lightweight = args.version != "v0.1"
    files = (APP + ".exe", "strings.conf") if lightweight else FILES
    folders = ("fonts", "deck", "textures", "sound") if lightweight else FOLDERS
    for name in files + folders:
        if not (runtime / name).exists():
            parser.error("Required runtime resource is missing: " + name)
    if not lightweight and not any((runtime / "pics").glob("*.jpg")):
        parser.error("Card images are missing")
    if not any((runtime / "sound").glob("*.wav")):
        parser.error("Sound effects are missing")
    try:
        verify_icon(runtime / (APP + ".exe"))
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))
    output = (args.output or ROOT / "release" / args.version).resolve()
    output.mkdir(parents=True, exist_ok=True)
    stem = APP + "-" + args.version + "-windows-x64"
    staging = output / stem
    assets = output / "assets"
    assets.mkdir(exist_ok=True)
    archive = assets / (stem + ".zip")
    if staging.exists() or archive.exists():
        parser.error("Output already exists; choose an empty --output directory")
    staging.mkdir()
    for name in files:
        shutil.copy2(runtime / name, staging / name)
    for name in folders:
        if lightweight and name == "sound":
            # Keep small fallback WAV effects, reference the original client's BGM directly.
            (staging / name).mkdir()
            for wav in sorted((runtime / name).glob("*.wav")):
                shutil.copy2(wav, staging / name / wav.name)
        else:
            shutil.copytree(runtime / name, staging / name,
                            ignore=shutil.ignore_patterns(".git", ".github", ".gitignore", "__pycache__", "*.log"))
    shutil.copytree(ROOT / "resource/themes", staging / "themes")
    (staging / "replay").mkdir()
    if lightweight:
        (staging / "expansions").mkdir()
        for helper in ("Update-Resources.cmd", "Update-Resources.ps1"):
            shutil.copy2(ROOT / "tools" / helper, staging / helper)
    shutil.copy2(ROOT / "resource/system-release.conf", staging / "system.conf")
    shutil.copy2(ROOT / "LICENSE", staging / "LICENSE")
    shutil.copy2(ROOT / "docs/releases" / (args.version + ".md"), staging / "README.md")
    for name in LICENSES:
        source = ROOT / name
        if not source.is_file():
            raise FileNotFoundError("Required license is missing: " + name)
        target = staging / "licenses" / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    # miniaudio and SQLite embed their license/public-domain notice in these headers.
    for name in ("miniaudio/miniaudio.h", "sqlite3/sqlite3.h"):
        source = ROOT / name
        lines = source.read_text(encoding="utf-8").splitlines()
        notice = lines[-180:] if name.startswith("miniaudio/") else lines[:35]
        target = staging / "licenses" / (name + ".txt")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text("\n".join(notice) + "\n", encoding="utf-8")
    content = sorted(p for p in staging.rglob("*") if p.is_file())
    manifest = staging / "SHA256SUMS.txt"
    with manifest.open("w", encoding="utf-8", newline="\n") as stream:
        for file in content:
            stream.write(sha256(file) + "  " + file.relative_to(staging).as_posix() + "\n")
    print("Staged", len(content), "files; writing archive...", flush=True)
    with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as package:
        for file in sorted(staging.rglob("*")):
            name = (Path(stem) / file.relative_to(staging)).as_posix()
            # JPEG/PNG/YPK resources are already compressed.
            compression = zipfile.ZIP_STORED if file.suffix.lower() in (".jpg", ".jpeg", ".png", ".ypk") else zipfile.ZIP_DEFLATED
            package.write(file, name, compress_type=compression)
    if archive.stat().st_size >= 2 * 1024**3:
        raise RuntimeError("Archive exceeds the GitHub release asset limit")
    print(archive, archive.stat().st_size, "bytes", flush=True)
    print("SHA256:", sha256(archive), flush=True)


if __name__ == "__main__":
    main()
