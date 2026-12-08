"""Build and exercise the Windows MP4 encoder without a game window."""
from pathlib import Path
import os,subprocess
ROOT=Path(__file__).resolve().parent.parent
vswhere=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
vs=subprocess.check_output([str(vswhere),'-latest','-products','*','-requires','Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath'],text=True).strip()
for args in ([str(ROOT/'premake5.exe'),'vs2022','--no-dxsdk','--use-simd=avx2','--training-tests'],[str(Path(vs)/'MSBuild/Current/Bin/MSBuild.exe'),'build/VideoExportTests.vcxproj','/m:8','/nologo','/p:Configuration=Release','/p:Platform=x64','/verbosity:minimal'],[str(ROOT/'bin/release/x64/VideoExportTests.exe')]):
    subprocess.run(args,cwd=ROOT,check=True,timeout=180)
