"""Stage small runtime assets from an original YGOPRO installation (read only)."""
from pathlib import Path
import argparse
import shutil

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path, help="Original YGOPRO directory, never modified")
    args = parser.parse_args()
    source = args.source.resolve()
    output = ROOT / "bin/release/x64"
    if output.resolve().is_relative_to(source) or source.is_relative_to(output.resolve()):
        parser.error("The original installation and build output must be separate directories")
    for name in ("cards.cdb", "strings.conf", "script", "fonts", "deck", "sound"):
        if not (source / name).exists():
            parser.error("Missing original runtime resource: " + str(source / name))
    waves = sorted((source / "sound").glob("*.wav"))
    if not waves:
        parser.error("The original installation has no fallback WAV effects")
    output.mkdir(parents=True, exist_ok=True)
    for name in ("fonts", "deck", "textures"):
        src = ROOT / name if name != "fonts" and (ROOT / name).is_dir() else source / name
        shutil.copytree(src, output / name, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns(".git", ".github", "*.log", "__pycache__"))
    (output / "sound").mkdir(exist_ok=True)
    for wave in waves:
        shutil.copy2(wave, output / "sound" / wave.name)
    shutil.copy2(ROOT / "strings.conf", output / "strings.conf")
    if not (output / "system.conf").exists():
        shutil.copy2(ROOT / "resource/system-release.conf", output / "system.conf")
    print("Runtime ready: " + str(output))
    print("Card databases, scripts, card images and BGM will use the path selected on first launch.")


if __name__ == "__main__":
    main()
