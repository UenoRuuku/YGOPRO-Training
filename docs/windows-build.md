# Windows 构建与打包

构建入口、依赖锁定清单、打包脚本和正式图标均随源码提交。Visual Studio、Python 和下载后的依赖不上传；每台设备用相同入口重建环境。

## 环境要求

- Windows x64，Git，Python 3.11 或更新版本。
- Visual Studio 2022 / Build Tools 2022，安装“使用 C++ 的桌面开发”、MSVC x64/x86 工具和 Windows SDK。
- 初始化阶段需要联网；已有完整下载缓存时可离线复用。

在仓库根目录执行：

```powershell
git submodule update --init script
python tools/setup_windows.py
python tools/build_windows.py
```

初始化脚本根据 tools/windows-dependencies.json 下载 16 项工具及依赖，固定版本/提交并逐个验证 SHA256。Premake、NASM 和库源码保存在项目的忽略目录中，不修改系统 PATH，也不下载或覆盖本项目已经提交的 ocgcore。构建脚本自动查找 Visual Studio，默认生成 Release / x64 / AVX2 / OpenGL 客户端。

可使用 --cache 指定其他下载缓存目录；怀疑已解压的库损坏时，运行 python tools/setup_windows.py --force 重新解压。构建日志保存在 build-tools/build.log。

## 准备轻量运行资源

首次打包前，从本机安装的原生 YGOPRO 获取字体、基础音效及卡组等小型资源。源目录只读取，不修改：

```powershell
python tools/prepare_windows_runtime.py --source 'C:\Path\To\OriginalYGOPRO'
python tools/package_windows.py --version v0.1.3 --output release/windows-preview
```

输出程序位于 bin/release/x64/YGO-PRO-Training.exe，完整便携目录及 ZIP 位于指定的 release 子目录。已有同名成品时打包脚本会停止，请更换 --output。

准备步骤不复制卡图、卡片数据库、卡片脚本和 BGM；这些资源在玩家首次运行时通过选择原版客户端目录直接读取。正式打包不包含开发者的 resources.conf。现有包内的配置不会被准备步骤覆盖。

## 图标一致性

正式 Windows 图标为 resource/gframe/ygopro.ico，资源定义为同目录的 ygopro.rc。编译工程直接引用这两个已提交的文件；gframe 下旧的忽略副本不再参与编译。更新图标后重新构建即可，不需要手动复制。

构建结束和打包开始时，都会读取 EXE 中 ID 1 的图标组及每个尺寸的图像资源，与正式 ICO 的实际字节逐项比对。漏编图标、使用旧 EXE 或图标不匹配都会报错，避免生成错误的发行包。也可单独检查：

```powershell
python tools/windows_icons.py bin/release/x64/YGO-PRO-Training.exe
```

这项检查覆盖 EXE 文件图标及客户端窗口图标使用的资源。若二进制检查通过，但资源管理器或固定的任务栏快捷方式仍显示旧图标，可重新创建快捷方式并重新启动资源管理器，排除设备上的显示缓存。

## 源码包与签名

源码包会包含已提交的 tools 脚本、依赖锁文件及当前使用的依赖源码，不再依赖未上传的 build-tools 私有脚本。生成前先提交源码，再运行 python tools/package_source.py --version v0.1.3 --output release/source-preview。

可信代码签名证书及私钥仍由发布设备单独配置；运行 python tools/build_windows.py --sign 会要求签名成功。私钥、机器路径、下载缓存和生成产物不进入 Git。

视频导出使用 Windows SDK 自带的 Media Foundation 接口，不附带 FFmpeg。可运行 python tests/run_video_export.py 验证编码后端，再运行 python tests/run_video_export_integration.py 验证真实录像；后者需要 Pillow 和已配置资源的开发运行目录。
