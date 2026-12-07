# 本地 YGOPRO 资源关联

资源设置在卡库和 Irrlicht 初始化之前运行。首次启动选择原版目录，主菜单可重新打开设置；运行期间保存的路径下次启动生效。

resources.conf 仅包含格式版本和 UTF-8 原版绝对路径。保存前只检查必要文件可读性、SQLite 所需字段以及是否存在活动日志，不递归扫描脚本、不计算全库哈希、不复制或解压数据。配置通过临时文件原子替换，失败保留原配置。兼容 resources 1 的旧配置，忽略快照字段，旧快照不自动删除。

启动时直接将原版主卡库、扩展卡库和字符串读入内存，再应用训练版字符串及本地扩展覆盖。原版 expansions 只枚举直接子文件；ZIP/YPK 通过独立 Irrlicht 文件系统读取，卡库使用内存 SQLite，文件不落盘。

Lua 第一次请求时读取并缓存，缺失结果也缓存。本次运行中缓存不刷新，返回上一步通过同一入口取得脚本。尚未访问的脚本不属于缓存；原版更新完成后重启训练版即可刷新所有加载数据。不要在对局中更新原版。

卡图与场地图在本地覆盖无匹配时从原版读取。压缩包中的单张图片读取为内存文件，避免图片线程与脚本读取共用 ZIP 游标。音效优先读取原版，缺失时回退包内 WAV；BGM 从原版 sound/BGM 枚举。原版路径失效时要求重新关联。

## 命令行

- --set-resource-path <directory>：校验并保存路径，无游戏窗口。
- --check-resources：检查已配置目录是否可用，无游戏窗口。
- --resource-settings：打开资源设置面板。
- 兼容旧参数 --import-resources 和 --update-resources，分别等同保存路径和检查资源。

Update-Resources.cmd 调用相同客户端入口。可选 PowerShell 入口受本机脚本签名策略约束，不修改执行策略。检查不下载、不同步；原版自行更新后重启训练版即可。

## 无界面验证与打包

运行 python tests/run_resource_manager.py 和 python tests/run_training_undo.py。TrainingUndoTests.exe 支持一个参数指定资源配置目录，可用真实原版目录验证返回上一步与录像。模拟更新缓存的测试仅对测试创建的文件执行，不改动玩家原版安装。

打包运行 python tools/package_windows.py --version v0.1.1。默认输出 release/v0.1.1，打包器拒绝覆盖已有文件；旧版 v0.1 目录和标签保留。源码包只读取已提交的 Git 内容，开发提交后再生成以匹配二进制。
