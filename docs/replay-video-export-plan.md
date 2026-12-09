# 录像视频导出（v0.1.4）

视频导出已实现。客户端录像列表提供“导出视频”，复用普通与训练录像的内核重建，以及 ReplayView 的横竖屏构图。

## 已实现

- 现代横屏 1920×1080 / 1280×720；竖屏 1080×1920 / 720×1280；30 / 60 fps。默认横屏 1080p60，音效与 BGM 的初始选项沿用客户端设置。
- 独立 STA 线程的系统 MP4 保存面板、同名覆盖提示、独立导出进程、画面预览、响应流进度、视频时长、Esc / 关闭窗口取消，以及完成后打开视频或目录。进度按已读取的录像响应估算，不代表剩余编码时间。
- 保存前检查目标目录创建临时文件及替换目标文件的权限；仅在权限不足时通过 Windows UAC 提升独立导出进程。拒绝授权返回设置，不修改已有视频。只读、占用和不存在的目录分别报告系统错误。
- 横竖屏共享更紧凑的 5.8×6.7 场地取景范围（旧规则保留独立灵摆区所需宽度），缩小侧栏，主卡组与额外只显示数量；对手墓地、除外也使用数量栏。数量标记与动画终点、鼠标命中位置统一布局。双方场地区放在 EX 怪兽区的左右两侧；横屏把双方手牌放到场地左右两列，顶部显示我方、对方及手牌数量，牌多时纵向重叠，增加中央场地高度。
- Windows Media Foundation 同步 H.264 Main / AAC 编码；1080p30 / 60 为 8 / 16 Mbps，720p30 / 60 为 4 / 8 Mbps，AAC 为 48 kHz 双声道 128 kbps。
- 录像播放和导出均直接更新洗牌后的牌序与位置，跳过主卡组、手牌、额外卡组和场上盖卡的洗牌动画及等待。
- 固定分辨率渲染目标，窗口仅用于预览，不采集桌面。视频不包含播放控件、导出进度、鼠标和卡名浮窗。横屏自动预览当前效果卡，效果栏仅显示匹配到的当前效果，卡名不带编号；竖屏隐藏常驻详情。
- 60 Hz 动画时钟；每 tick 拉取 800 帧 48 kHz PCM，30 fps 每两 tick 编码一帧。回放线程发布等待，绘制线程逐 tick 确认；编码耗时不会改变播放速度或添加空闲画面。
- miniaudio 无设备模式同步解码音效、BGM，按客户端音量混合。卡图在渲染线程同步准备，避免异步占位和 GPU 纹理重复替换。
- 单帧读回与同步编码提供背压，不积累整场原始视频。临时文件放在目标同目录，成功收尾后替换；取消、脚本错误、响应不兼容或编码失败不替换已有文件。
- 导出进程绕过主客户端 MainLoop 和 SaveConfig，保留源录像与客户端配置；原版资源始终只读。导出统一现代浅色，不改用户默认经典主题。

## 命令行

在配置好资源路径的客户端目录运行：

```text
YGO-PRO-Training.exe --export-replay "D:\Replay\example.yrp" --export-output "D:\Videos\example.mp4" --export-size 1920x1080 --export-fps 60
```

参数：--export-no-effects、--export-no-music 分别关闭音效、BGM；--export-overwrite 允许成功后替换目标；--export-interactive 显示完成面板；--export-quiet 隐藏预览窗口。自动化可加 --export-report report.json、--export-poster poster.png（约第一秒）和 --export-cancel-after 45（45 个 tick 后取消）。成功返回 0，失败 1，取消 2。

## 代码入口

- gframe/video_export.h/.cpp：选项、同步时钟、Windows 编码、BGRA 转 BT.709 NV12，以及异步保存面板、写权限检查和按需提升的子进程启动。
- gframe/replay_video_export.cpp：录像重建线程、渲染目标、离线音频、预览、取消、收尾及报告。
- gframe/replay_mode.cpp / drawing.cpp：共享回放、等待同步、导出错误传播和适应场地宽度的回合提示。
- gframe/sound_manager.cpp：无设备音频与同步资源解码；image_manager.cpp：导出卡图同步加载。

## 验证入口

先编译客户端，再运行 python tests/run_video_export.py。该测试独立编码、解码 H.264/AAC，检查分辨率、帧率、色彩、方向、时钟、取消和目标文件保护。VideoExportTests.exe --inspect file.mp4 可独立解码检查视频帧数、起始时间、时长、图像变化与音频能量。

python tests/run_video_export_integration.py 使用 TrainingUndoTests 生成的真实训练录像（或 --replay 指定），验证横竖屏、720p / 1080p、30 / 60 fps、音效 / BGM / 静音、卡图、时长、取消、坏录像和配置文件哈希。测试会在开发运行目录临时生成 WAV 音乐并在退出时删除，不改原版目录。需要 Pillow；若原版已有 BGM，使用其实际曲目。通过 --output 可把报告与样片放到指定目录。加 --extended 会验证 TrainingUndoTests 保留的魔陷放置、抽卡洗牌、战斗和手坑连锁录像。

## 后续范围

首版不提供片段裁剪、批量导出、经典透视视频和可插拔编码后端。超长录像音画漂移、锁屏、无显示器及不同 GPU 的后台渲染仍需专项验证。不存在的卡图沿用客户端占位图；旧录像重建仍要求兼容的卡库和脚本。
