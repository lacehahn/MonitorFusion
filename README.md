# MonitorFusion

MonitorFusion 是一款面向 Windows 11 的原生 Win32 多显示器窗口管理工具。你可以把完整等长共边的屏幕组成逻辑合并组，再让应用窗口铺满整组。Windows 继续使用原有的扩展桌面和显示器排列。

![两台上下对齐的副屏沿完整共边形成一个矩形合并组](docs/media/display-fusion.svg)

## 功能

- **显示器分组**：按物理坐标绘制拓扑，支持同时管理多个合并组、多级合并、逐级拆分和一键拆为单屏。
- **窗口控制**：支持手动跨屏、恢复最近窗口和可独立关闭的自动跨屏最大化。
- **原生副屏任务栏**：按屏隐藏 Explorer 的副任务栏。在确认隐藏任务栏的占用区域后，支持窗口跨屏以及关闭自动跨屏时的单屏填满。
- **恢复配置**：保存分组和任务栏选择，设备恢复连接时重新验证。托盘提供重新打开、暂停和退出。

## 使用

1. 启动 `MonitorFusion.exe`。单击拓扑卡片选择一组，再用 Ctrl+单击、Shift+单击或右键选择第二组。也可以用 Tab 或鼠标打开「选择显示器」列表。绿色高亮标出完整共边，右侧显示合并前的工作区诊断。点击「合并」。
2. 在组内聚焦普通应用窗口。按 Ctrl+Alt+M 切换跨屏状态，按 Ctrl+Alt+R 还原。默认热键遇到冲突时，可在「选项 → 热键和应用筛选」修改最后一键。应用筛选使用可执行文件名，分号分隔，拒绝名单优先。
   也可以先聚焦目标应用，再回到 MonitorFusion 点右侧「跨屏最近窗口」或「恢复最近窗口」。按钮无需全局热键注册。
3. 如需监听原生最大化，在右侧「窗口与任务栏」同时开启「自动跨屏」和下方「自动跨屏最大化」。自动跨屏总开关默认关闭，暂停时会记住最大化开关设置。再次原生最大化将请求还原。
   要让网页或播放器全屏跨越上下单列合并组，开启「竖向跨屏全屏」，先用 MonitorFusion 把同一个窗口跨屏最大化，再用 F11 或播放器按钮进入全屏。窗口必须已经完成跨屏最大化，直接从普通窗口进入全屏会留在原屏。普通跨屏最大化为任务栏留出空间，符合条件的前台全屏覆盖已确认的原生任务栏区域。退出全屏或切换到其他窗口时任务栏恢复显示。无需扩展和注册，媒体比例由播放器决定。功能默认关闭，关闭时受管理的全屏窗口缩回原屏。
4. 要保留部分副屏上的原生任务栏，请先在 Windows「任务栏设置 → 任务栏行为」打开「在所有显示器上显示任务栏」，再从右侧「原生副屏任务栏」勾选要隐藏的显示器。取消勾选即可恢复，退出时恢复本程序隐藏的任务栏。主屏任务栏始终由 Windows 管理。
5. 关闭主窗口后，程序可从系统托盘再次打开。由选项或托盘的「退出」结束进程并尝试还原受管理窗口。可选的「登录时启动」由用户主动开启。

配置和滚动日志位于 `%LOCALAPPDATA%\MonitorFusion`。配置包含显示设备身份和树结构。设备不匹配时，相应组暂停并在设备重新连接后重新验证。未知配置版本保留原文件，损坏文件先备份。

原生任务栏的隐藏选择按设备身份保存。MonitorFusion 只有在确认保留条带完全等于自己隐藏的任务栏时，才在计算跨屏矩形时使用该条带。Windows 工作区保持原值。可见任务栏和无法确认的保留区域继续受保护。

![可见任务栏保留空间，已隐藏且验证的任务栏条带纳入单屏工作区](docs/media/native-taskbar.svg)

关闭「自动跨屏最大化」后，在符合上述条件的副屏点击窗口最大化，MonitorFusion 会将普通窗口放大至当前单屏边界。可再次点击最大化或使用恢复快捷方式回到原位置。

## 构建

Windows 使用 VS 2022 Developer PowerShell（x64）、MSVC、Windows SDK、CMake ≥ 3.25 和 Ninja。分别将下列命令中的 `windows-release` 替换为 `windows-debug` 可验证 Debug。

```powershell
cmake --preset windows-release
cmake --build --clean-first --preset windows-release
ctest --preset windows-release --output-on-failure
cmake --install build/windows-release --prefix build/delivery/MonitorFusion
```

Windows 构建使用 nlohmann/json 3.11.3。离线时，可通过 `CMAKE_PREFIX_PATH` 指向已安装的 3.11.3，或通过 `-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=<3.11.3 源码目录>` 指向预下载的源码。Release 静态链接 MSVC 运行库。

```sh
cmake --preset core-debug
cmake --build --preset core-debug
ctest --preset core-debug --output-on-failure
```

纯核心构建无需 JSON。测试构建生成 `fusion_display_probe.exe`，可输出当前真实拓扑、观察指定 HWND 的屏幕矩形和 DWM 可见矩形，以及读取指定 PID 的 GDI/USER 对象数量。

## 兼容性与项目文档

Windows 11 x64 是当前实机验证平台。跨屏和单屏填满针对可调整大小的普通窗口，窗口权限、最小尺寸和应用自管理行为可能影响结果。

- [架构](ARCHITECTURE.md) · [变更记录](CHANGELOG.md) · [已知限制](KNOWN_ISSUES.md)
- [测试报告](TEST_REPORT.md) · [实机验证步骤](HARDWARE_TEST.md)
