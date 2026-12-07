"""Build and verify card-image worker concurrency and ownership without a window."""
from pathlib import Path
import os, subprocess, sys, tempfile
ROOT = Path(__file__).resolve().parent.parent
vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
vs = subprocess.check_output([str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"], text=True).strip()
env = os.environ.copy()
env["PATH"] = str(ROOT / "build-tools/nasm") + os.pathsep + env["PATH"]
commands = [
    [str(ROOT / "premake5.exe"), "vs2022", "--no-dxsdk", "--use-simd=avx2", "--training-tests"],
    [str(Path(vs) / "MSBuild/Current/Bin/MSBuild.exe"), "build/CardImageLoaderTests.vcxproj", "/m:8", "/nologo", "/p:Configuration=Release", "/p:Platform=x64", "/verbosity:minimal"],
]
for command in commands:
    subprocess.run(command, cwd=ROOT, env=env, check=True, timeout=180)

with tempfile.TemporaryDirectory(prefix="card-image-tests-", dir=ROOT / "build-tools") as directory:
    subprocess.run([str(ROOT / "bin/release/x64/CardImageLoaderTests.exe"), str(ROOT / "textures/cover.jpg")],
        cwd=directory, env=env, check=True, timeout=30)
