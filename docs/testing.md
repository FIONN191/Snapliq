# 测试与证据口径

普通检查：先运行 zsh scripts/test-macos.sh，再运行 zsh scripts/test-services-macos.sh。前者编译共享几何与原生图片处理测试；后者验证本地 OCR、视频暂停/静态时长、桥接和扩展协议。测试不重建或重签当前运行应用。

交互性能测试会覆盖桌面、移动鼠标、注入 Command + X / Enter / Esc 并临时改写剪贴板。必须在无人操作时主动运行；不要加入常规 CI。测试将保存并恢复当前剪贴板、退出自身创建的测试窗口，失败时也执行清理。强行结束进程或断电无法保证 finally 执行，输出目录中的 clipboard-backup.plist 可通过 ClipboardPreserve 恢复；该文件包含用户数据，不应上传。

条件：已授权且运行的候选 App、接受并启用 Command + X、测试工具拥有辅助功能权限、Chrome 完全退出。请先完成任何浏览器未保存工作。脚本不会自动退出 Chrome 或改变系统权限。

本次设备单屏逻辑 1470×956、导出 2940×1912。重现命令：
```sh
python3 scripts/benchmark-interactive-macos.py --run-interactive --samples 100 \
  --configuration "MacBook Air M2 16GB; macOS 15.7.7; 1470x956 logical / 2940x1912 capture; 60Hz"
```
换设备需调整 --crop x1 y1 x2 y2、--expected-pixels width height 和配置描述。不能把示例尺寸硬套到其他屏幕。确认测试前有没有运行录屏或打开选区；不要影响用户进行中的任务。

TimedKey 在 CGEvent key-down 提交前记录 systemUptime，与应用日志的同一单调时钟比较。四项为触发→反馈提交、触发→干净底图、触发→选区可用事件、Enter 提交→PNG 写入完成。包括 OS 分发与主线程调度。此方法不测物理键盘扫描、显示合成器真正呈现或光子延迟；后两者需要额外呈现探针或高速摄影。保留首样本，P50/P95 用线性插值。

tests/macos/SelectionUITests.swift 使用生成底图执行真实 AppKit OCR：提取后立即结束截图，释放选区会话与底图，保留可编辑文字结果；结果窗口打开时可再次截图并复制图片，关闭结果不恢复旧遮罩，提前关闭也不会被异步完成重新打开。运行 `zsh scripts/test-selection-ui-macos.sh --run-interactive`，检查结束后恢复原剪贴板。AirDropSmoke.swift 只用于系统分享取消清理检查，测试中不能选择实际接收设备。LiveRecordingTests.swift 使用真实系统捕获，录下的桌面/系统声音可能涉及用户内容，应仅保留本地，不纳入源码包。测试程序不是最终应用权限身份的替代品。

Windows：CMake 与 PowerShell 构建/核心测试已接入 GitHub Actions，历史构建已有通过记录。尚无 Windows 实机，云端编译不提供媒体解码、方向、混合 DPI、音频设备、控制条排除或 UIA 的实际桌面运行结论。首次 Windows 验证应先编译、截图真实 PNG/剪贴板，再做短屏幕/窗口 MP4 解码、暂停与声音，最后做多屏及异常停止。

WindowClosureTests.swift 使用真实 SCK 独立窗口来源，关闭自身创建的测试窗口，检查停止回调、文件封装、时长与 idle 状态；该模块测试已通过，最终 UI 的更多来源类型仍应覆盖。

正式验收仍需：多物理屏幕/混合 DPI、全屏和 Spaces、真实 AX/UIA 控件命中、麦克风输入、更多窗口类型/休眠/设备变化/权限撤销、小时级录制资源走势、macOS 26/27 材质、跨设备 AirDrop、签名公证及升级安装。已有单屏通过项不能推断这些通过。

## 0.2.7 中英切换

`zsh scripts/test-localization-macos.sh` 使用独立测试应用偏好域，验证默认中文、英文持久化、无效值回退和主线程语言通知，不修改已安装 Snapliq 的语言。追加 `--run-ui` 在 AppKit 中操作真实设置语言下拉框，并验证截图选区、OCR 编辑内容和录屏控制状态在切换后保留。界面测试只使用生成图片，不捕获桌面、不启动系统录制、不注入全局按键；录屏控制状态检查不等于真实录制中的切换验收。

Windows 的语言选择存储在应用自己的注册表偏好中。语言辅助函数的映射、回退和并发读写纳入 CTest；原生界面与打包由 Windows CI 编译验证，真实 Windows 10/11 界面布局仍需要实机检查。系统文件选择器、系统分享和底层系统错误遵循操作系统语言。

## 0.2.1 native interaction checks
Noninteractive latest-pointer/caching tests are included in scripts/test-services-macos.sh. Opt in to actual native controls with `zsh scripts/test-native-interactive-macos.sh --run-interactive smart` or `--run-interactive recording`. The smart test briefly moves and restores the pointer and verifies a native button behind its own overlay. The recording test operates a generated window and saves a local MP4; it uses AXPress on stable control identifiers. These helpers do not inherit or prove the final app bundle TCC authorization. The recording harness runs the real NSApplication event loop, which is necessary for reliable external AX delivery.

## 0.2.2 macOS desktop region recording
`zsh scripts/test-region-recording-macos.sh` runs geometry validation. `--run-interactive` additionally creates a generated native four-color window and a host overlay, records an asymmetric crop through the real ScreenCaptureKit/encoder modules, verifies decoded color probes and dimensions, checks pause/resume/finalization and full ffmpeg decode, then tests the native region-selection UI. These module hosts have separate TCC identities from the final App. The installed SDK states sourceRect is in display logical points and destinationRect is in pixels. Region recording currently supports a single display on macOS; cross-display video and Windows region video are not implemented.

Desktop-only delivery: `zsh scripts/build-macos.sh`, then `zsh scripts/package-macos-dmg.sh`, then `python3 scripts/package-development.py --desktop-only`. This builds the versioned app and DMG/ZIP without rebuilding or submitting the Chrome companion. Do not overwrite the authorized 0.2.1 app.

## 0.2.4 悬浮球偏好

`zsh scripts/test-orb-macos.sh` 在隔离偏好域和隐藏 AppKit 窗口中验证四边吸附、自由位置、32–96 大小、锁定拖动及误点击、恢复位置、旧位置迁移和材质缩放。不会注册全局快捷键、捕获屏幕或改写实际应用偏好。Windows 的 `orb_layout_tests` 纳入 CMake/CTest，也可在 macOS 用 `clang++ -std=c++20 -Wall -Wextra -Werror apps/windows/orb-layout-tests.cpp -o .build/orb-layout-tests` 编译后运行。

最终 App 的指针拖动、跨屏、混合 DPI 和全屏/Spaces 仍需要桌面实测。原生隐藏窗口和纯几何测试不能代替真实鼠标操作；详见当前版本验收报告。

## 0.2.8 悬浮球尺寸防护

`scripts/test-orb-macos.sh` 追加外部窗口尺寸回归：在设置入口之外分别调用普通／动画 frame 和 content-size setter，验证悬浮球不会变成竖条、横条或任意大小的矩形。覆盖锁定／解锁、32–96 大小重复切换、隐藏状态、材质半径和品牌布局；截图工具栏的矩形尺寸仍可单独调整。

本机实际应用检查使用 `cua-driver`，先定位 Snapliq 的 pid 与悬浮球 window_id，再通过 AX 设置尺寸。0.2.7 接受 8×240 请求；0.2.8 不再提供可写的 AXSize，WindowServer 独立读回仍为设置的 32×32。只观察目标窗口，不截取全屏、系统通知中心或其他应用。

## 0.2.5 Windows 原生与分发测试

Windows `ctest` 新增 `windows_native_smoke`，调用生产 `capture.cpp` 的裁剪、PNG 编码和文件保存，再用 WIC 解码比较非对称像素。测试覆盖负坐标裁剪、奇数宽高、通道/方向、中文路径、拒绝覆盖、显式覆盖和失败后的临时文件清理。

同一测试调用生产 `recorder-video.h`：生成带行填充的非对称 BGRA 图案，经 Media Foundation 实际 H.264/MP4 编码和解码，检查四角颜色/方向、时间戳和两秒静止画面的结束帧。该测试不访问屏幕、麦克风或剪贴板，也不证明真实 WGC 或 WASAPI 设备通过。

`scripts/build-windows.ps1 -Installer` 生成 EXE、安装器、免安装 ZIP、中文说明和 SHA256SUMS。附加 `-VerifyInstaller` 仅可在干净的 GitHub Actions runner 运行，安装到随机临时目录，核验已安装文件的版本与哈希，正常卸载并检查程序文件已移除。通过 CI 不等于 Windows 10/11 实机验收；首次真实使用仍需短片回放检查画面和两类声音。

## 截图操作与自动命名

- 运行 `zsh scripts/test-macos.sh` 验证共享标题筛选、坐标和 PNG 写入。Windows 使用同一个 C++ 标题测试。
- 运行 `zsh scripts/test-screenshot-workflow-macos.sh` 用生成图片验证中英文标题、独立选区、负坐标显示器和并发同名写入。额外传入已挂载目录可验证其他卷。测试仅在指定目录中新建并清理独立的 UUID 子目录。
- 加 `--ui` 还会短暂显示生成的截图界面，验证未框选操作、中英文、窄屏布局、取消、智能命名、另存为预填、编辑后防重名、独立剪贴板 PNG、提取文字后的遮罩关闭。测试使用独立偏好和受控的保存目标，不截取用户桌面或操作系统分享面板。
- Windows 的 `windows_native_smoke` 覆盖同名编号和 WIC 解码，`windows_localization_ui` 对生成的操作栏检查命中范围、初始屏幕、选区和设置。仍需实机验证真实快捷键、系统保存对话框、OCR 语言包和外接硬盘。
