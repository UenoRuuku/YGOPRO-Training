"""Archive committed sources and the exact local dependency sources for a release."""
from pathlib import Path
import argparse
import json
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parent.parent
DEPS = ("lua", "event", "freetype", "jpeg", "png", "zlib", "sqlite3", "lzma", "irrlicht", "miniaudio", "script")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="v0.1.4", choices=["v0.1", "v0.1.1", "v0.1.2", "v0.1.3", "v0.1.4"])
    parser.add_argument("--output", type=Path, default=None)
    args = parser.parse_args()
    args.output = args.output or ROOT / "release" / args.version
    # Read committed files, never arbitrary untracked workspace data or credentials.
    files = subprocess.check_output(["git", "ls-tree", "-r", "--name-only", "HEAD"], cwd=ROOT).decode("utf-8").splitlines()
    commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    stem = "YGO-PRO-Training-" + args.version + "-source"
    args.output.mkdir(parents=True, exist_ok=True)
    assets = args.output / "assets"
    assets.mkdir(exist_ok=True)
    target = assets / (stem + ".zip")
    with zipfile.ZipFile(target, "x", zipfile.ZIP_DEFLATED, compresslevel=6) as package:
        for name in files:
            if name == "script":
                continue
            data = subprocess.check_output(["git", "show", "HEAD:" + name], cwd=ROOT)
            package.writestr(stem + "/" + name, data)
        for name in DEPS:
            directory = ROOT / name
            if not directory.is_dir():
                raise FileNotFoundError(directory)
            for file in sorted(directory.rglob("*")):
                relative = file.relative_to(ROOT)
                if file.is_file() and not any(part in (".git", ".github", "__pycache__") for part in relative.parts):
                    package.write(file, stem + "/" + relative.as_posix())
        dependencies = json.loads((ROOT / "tools/windows-dependencies.json").read_text(encoding="utf-8"))
        package.writestr(stem + "/DEPENDENCIES.json", json.dumps(dependencies, indent=2) + "\n")
        script_commit = subprocess.check_output(["git", "-C", "script", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        package.writestr(stem + "/BUILD-INFO.txt", "Source commit: " + commit + "\nCard scripts: " + script_commit + "\nWindows x64 / MSVC 2022 / AVX2 / OpenGL / Release\n\nExact library sources are included. Install Visual Studio 2022 C++ tools, Windows SDK, Python 3.11+ and Git. Run python tools/setup_windows.py, then python tools/build_windows.py. Windows icon resources compile directly from resource/gframe/; do not copy them into gframe/. See docs/windows-build.md for runtime staging and packaging.\n")
    print(target.resolve(), target.stat().st_size, "bytes", flush=True)


if __name__ == "__main__":
    main()
