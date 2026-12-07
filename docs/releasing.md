# Windows 发行文件与 GitHub Release

跨设备重新构建与轻量打包请先阅读 [Windows 构建与打包](windows-build.md)。构建入口、依赖锁与图标校验均在 tools/ 中随源码提供；以下 v0.1 交付记录保留作历史参考。

当前 v0.1 的源码与标签已经推送。发行包所对应的源码提交为 30640646ef3671f6f010b487f9296c868cf23770；目录整理不会修改应用二进制或版本标签。

## 交付目录

从仓库根目录查看：

```text
release/v0.1/
  YGO-PRO-Training-v0.1-windows-x64/  可直接运行的完整应用
    YGO-PRO-Training.exe
    pics/、sound/、script/、fonts/ 等运行资源
    SHA256SUMS.txt                   解压后文件的校验清单
  assets/                           上传 GitHub Release 的全部附件
    YGO-PRO-Training-v0.1-windows-x64.zip
    YGO-PRO-Training-v0.1-source.zip
    SHA256SUMS.txt                   两个 ZIP 的校验值
  verification/                     本地验证记录，不需要上传
    local-verification.json
  RELEASE_NOTES.md                   复制到 Release 描述的发布说明
  README.md                         本目录使用说明
  Publish-on-GitHub.url              使用默认浏览器打开新建 Release 页面
```

`bin/release/x64/` 是编译输出，包含库文件、调试符号和测试程序；交付时使用上述完整应用目录或 assets 中的 ZIP。

`release/` 已加入 Git 忽略规则，卡图、运行数据和发行压缩包不进入源码提交。重新打包时，`tools/package_windows.py` 和 `tools/package_source.py` 默认输出到上述位置；为保护已有版本，脚本遇到同名成品会停止，可用 `--output` 指定另一个目录。

## 网页发布（推荐）

1. 在已登录且对仓库有写权限的浏览器中打开 `Publish-on-GitHub.url`。
2. 选择已有标签 `v0.1`，标题填写 `YGO-PRO-Training v0.1`。不需要重新创建标签。
3. 将 `RELEASE_NOTES.md` 的内容复制到描述框。
4. 将 `assets/` 下的三个文件一起拖入附件区域，等待全部上传结束。
5. 不勾选 pre-release，将其设为最新版本，然后点击 Publish release。
6. 在公开 Release 页面确认完整应用包、源码包和 SHA256SUMS.txt 三个附件均可见。

网页发布使用浏览器的 GitHub 登录状态，不需要创建个人访问令牌。SSH 密钥用于 Git 推送；命令行 API 上传需要另行登录授权。

## GitHub CLI 发布（可选）

当前机器尚未安装 gh。需要命令行发布时，可运行：

```powershell
winget install --id GitHub.cli --exact --source winget
# 安装后重新打开终端，登录 GitHub；已有 SSH 推送配置可继续使用。
gh auth login --hostname github.com --git-protocol ssh --web

# 在仓库根目录运行，先创建草稿并上传全部附件。
gh release create v0.1 --repo UenoRuuku/YGOPRO-Training --verify-tag --draft --title "YGO-PRO-Training v0.1" --notes-file release/v0.1/RELEASE_NOTES.md release/v0.1/assets/YGO-PRO-Training-v0.1-windows-x64.zip release/v0.1/assets/YGO-PRO-Training-v0.1-source.zip release/v0.1/assets/SHA256SUMS.txt

# 确认三个附件已经上传后发布。
gh release view v0.1 --repo UenoRuuku/YGOPRO-Training
gh release edit v0.1 --repo UenoRuuku/YGOPRO-Training --draft=false --latest
```

如果同名 Release 草稿已存在，应继续向该草稿上传附件，避免重复创建。

## 本版备注

- 完整包约 1.31 GB，单个附件低于 GitHub 的 2 GiB 限制。
- 包内包含 15,597 张卡图和 33 个音效。
- 当前版本未使用公开信任的证书签名，发布说明已注明可能出现 Windows 提示。

官方参考：

- GitHub 发布流程：https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository
- Release 附件限制：https://docs.github.com/en/repositories/releasing-projects-on-github/about-releases
- GitHub CLI 创建 Release：https://cli.github.com/manual/gh_release_create
- GitHub CLI 网页登录：https://cli.github.com/manual/gh_auth_login
