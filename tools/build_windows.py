"""Build the Windows client with the locked local tools and verify its icon."""
from pathlib import Path
import argparse
import os
import subprocess
from windows_icons import verify_icon

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--configuration", choices=("Debug", "Release"), default="Release")
    parser.add_argument("--platform", choices=("x64", "Win32"), default="x64")
    parser.add_argument("--sign", action="store_true", help="Require the configured Windows code-signing certificate")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This build entry point requires Windows")
    for name in ("premake5.exe", "build-tools/nasm/nasm.exe", "irrlicht/include/irrlicht.h", "lua/src/lua.h"):
        if not (ROOT / name).is_file():
            parser.error("Missing " + name + "; run python tools/setup_windows.py first")
    vswhere = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.is_file():
        parser.error("Install Visual Studio 2022 C++ tools and Windows SDK first")
    vs = subprocess.check_output([str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"], text=True).strip()
    if not vs:
        parser.error("Visual Studio C++ tools were not found")
    env = os.environ.copy()
    env["PATH"] = str(ROOT / "build-tools/nasm") + os.pathsep + env.get("PATH", "")
    (ROOT / "build-tools").mkdir(exist_ok=True)
    generate = [str(ROOT / "premake5.exe"), "vs2022", "--no-dxsdk", "--use-simd=avx2"]
    if args.sign:
        generate.append("--sign-windows")
    commands = [generate, [str(Path(vs) / "MSBuild/Current/Bin/MSBuild.exe"), "build/YGOPro.sln", "/m:8", "/nologo",
        "/p:Configuration=" + args.configuration, "/p:Platform=" + args.platform, "/verbosity:minimal", "/fileLogger",
        "/fileLoggerParameters:LogFile=build-tools/build.log;Verbosity=normal;Encoding=UTF-8"]]
    for command in commands:
        print("Running: " + subprocess.list2cmdline(command), flush=True)
        subprocess.run(command, cwd=ROOT, env=env, check=True)
    executable = ROOT / "bin" / args.configuration.lower() / ("x86" if args.platform == "Win32" else "x64") / "YGO-PRO-Training.exe"
    sizes = verify_icon(executable)
    print("BUILD SUCCEEDED; verified " + str(len(sizes)) + " embedded icon sizes", flush=True)


if __name__ == "__main__":
    main()
