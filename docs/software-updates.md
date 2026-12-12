# macOS 软件更新

在「设置 → 软件更新」可开启或关闭自动检查。默认在应用运行且空闲时每六小时检查一次 GitHub 的最新正式 Release，也可以从菜单栏立即检查。选择「跳过此版本」只静默该版本的后台提示，手动检查仍可看到它。「稍后提醒」对该版本至少推迟 24 小时。当前开发版的下载按钮打开对应版本的 GitHub DMG，由用户安装。

## 签名发行版的自动安装

App 已接入 [Sparkle 2](https://sparkle-project.org/documentation/) 的标准更新窗口，同时支持跳过、手动安装和可选的后台自动安装。自动安装默认关闭，用户在「软件更新」中开启。Sparkle 在需要重新启动应用时等待当前截图或录屏结束。开发构建没有自动安装能力，避免将未签名安装包当成可信的后台更新。

发行人需要 Apple Developer ID Application、可用的公证配置、Sparkle Ed25519 签名密钥及一个固定的 HTTPS appcast 地址。私钥留在发行人控制的签名环境中，只向应用提供公钥。使用 [Sparkle 2.10.1 官方发行包](https://github.com/sparkle-project/Sparkle/releases/tag/2.10.1)，其 tar.xz 的 SHA-256 为 `1a856d2a9edb8e628de88121d7be04cf0e2167f8641650b78fca00b14244cf27`。

```sh
SNAPLIQ_SPARKLE_DIST=/path/to/verified/sparkle \
SNAPLIQ_UPDATE_FEED_URL=https://updates.example.com/snapliq/appcast.xml \
SNAPLIQ_UPDATE_PUBLIC_KEY='<Base64 public key>' \
SNAPLIQ_SIGNING_IDENTITY='Developer ID Application: Publisher (TEAMID)' \
SNAPLIQ_APP_PATH=outputs/signed/Snapliq.app \
zsh scripts/build-macos.sh
```

使用现有 bundle ID 和数据目录。发布时递增 `CFBundleVersion` 和显示版本，公证并装订应用，再将最终应用压成 ZIP。把 ZIP 放在本次更新目录，用 Sparkle 工具生成签名 appcast。`--download-url-prefix` 必须对应这个版本 ZIP 的实际 HTTPS 上传位置。先上传 ZIP、再发布 appcast，不要编辑已经签名的 XML。具体步骤见 [Sparkle 发布指南](https://sparkle-project.org/documentation/publishing/)。

```sh
/path/to/verified/sparkle/bin/generate_appcast \
  --maximum-deltas 0 \
  --download-url-prefix https://updates.example.com/snapliq/v0.2.11/ \
  /path/to/update-archives
```

将首次签名版分发给用户安装，旧开发版可通过 GitHub 更新提示迁移。上线签名渠道前，从两个连续版本实测手动检查、仅跳过当前版本、开启和关闭自动安装、录屏期间延后重启，以及篡改后拒绝安装。应用强制验证签名 feed 和更新归档，feed 验证失败不会逐渐降级。

Windows 的发行渠道目前仍使用 GitHub 下载按钮。
