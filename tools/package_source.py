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
    parser.add_argument("--version", default="v0.1.1", choices=["v0.1", "v0.1.1"])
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
        for name in ("build.py", "setup-dependencies.py"):
            package.write(ROOT / "build-tools" / name, stem + "/build-tools/" + name)
        dependencies = json.loads((ROOT / "build-tools/dependencies.json").read_text(encoding="utf-8"))
        for dependency in dependencies:
            dependency.pop("archive", None)  # Do not disclose the local workspace path.
        package.writestr(stem + "/DEPENDENCIES.json", json.dumps(dependencies, indent=2) + "\n")
        script_commit = subprocess.check_output(["git", "-C", "script", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        package.writestr(stem + "/BUILD-INFO.txt", "Source commit: " + commit + "\nCard scripts: " + script_commit + "\nWindows x64 / MSVC 2022 / AVX2 / OpenGL / Release\n\nExact library sources are included. Install Visual Studio C++ tools, Windows SDK, Python, Premake 5 and NASM 3.02. Place premake5.exe in the root and NASM on PATH (or in build-tools/nasm/), copy resource/gframe/ygopro.rc and ygopro.ico into gframe/, then follow README.md. Runtime art and databases are in the separate Windows portable package.\n")
    print(target.resolve(), target.stat().st_size, "bytes", flush=True)


if __name__ == "__main__":
    main()
