# AGENTS.md — MonitorFusion

## 0. 给开发 Agent 的指令

本文件是仓库级开发约定及 MVP 实现规范。先检查现有仓库、构建环境和未提交改动；空仓库则按本文初始化。不要覆盖用户已有代码，不要只输出设计或伪代码：按阶段实现、构建、测试并修复问题。遵循 KISS、RAII、职责分离，不为尚未出现的需求搭建复杂框架。若本文件与用户最新明确要求冲突，以用户要求为准。涉及驱动、注入、自动改变系统显示设置、引入大型依赖等范围变化须先取得用户同意。

每次交付报告：实际修改、构建/测试命令及结果、未验证事项、已知限制与下一步。不能运行 Windows GUI 或双屏实机测试时必须明确标注，不得将模拟测试描述为实机通过。项目文档用中文，代码标识符用英文，注释解释约束和原因。新增功能附测试，修复缺陷附回归测试。保留现有未提交修改；不擅自推送、发布或提交签名凭据。

## 1. 产品定义与范围

MonitorFusion 是 Windows 用户态窗口管理工具。系统保持扩展桌面，各物理屏幕仍被 Windows 独立识别；程序内部建立一个或多个矩形逻辑合并组，将普通应用最大化到组的可用矩形。不是系统级单屏伪装，也不是 DisplayFusion 源码复刻。

P0：枚举任意数量活动桌面显示区域（内屏、外屏、旋转屏）；按实际坐标绘制拓扑；选中并合并/拆分显示器或合并组；只允许完整等长共边的矩形合并；单个显示器仅属于一个组；组外窗口保持 Windows 原行为；对组内普通可调整大小窗口提供跨屏快捷键和自动最大化，支持还原；系统仅主显示器保留原生任务栏/开始按钮的模式；任务栏不被窗口覆盖；拔插、休眠恢复、退出时安全恢复窗口；配置保存、托盘、可关闭自动行为。

P1：多配置文件、应用排除列表、开机自启（默认关闭）、完善兼容性与诊断、可选包安装。MVP 允许配置中多个互不重叠的合并组，并非只支持两屏。主任务栏是系统全局设置，不承诺每组合成一条任务栏。

非目标：改变 EDID、显示器分辨率或排列、注册虚拟显示设备、镜像/录屏/纹理转发、游戏独占全屏、内核驱动、DLL 注入、全局键鼠劫持、替代 Explorer、控制安全桌面、绕过 UIPI、保证所有第三方程序的真正 WS_MAXIMIZE 状态、任意 L 型/有洞区域、裁剪或拉伸桌面内容。开始按钮隐藏不等于禁止 Win 键。

## 2. 技术栈与工程约束

- C++20，MSVC / Windows SDK；Windows 11 x64 为主要验证目标，Windows 10 22H2 x64 为兼容目标，不宣称未测试平台已支持。
- CMake >= 3.25，CMakePresets.json，CTest；核心库不依赖 Win32，可用 GCC/Clang 在 Linux 构建测试。Windows 后端使用 Unicode（W API）、NOMINMAX、WIN32_LEAN_AND_MEAN，明确链接 user32、gdi32、dwmapi、shell32、advapi32（按需增加）。
- 原生 Win32 窗口、菜单、控件、GDI 双缓冲（兼容 DC/位图、WM_PAINT、BitBlt）；不使用 Qt/Electron/DirectX 等。Manifest 声明 asInvoker 和 PerMonitorV2；创建 HWND 前完成 DPI 感知初始化（manifest 优先）。
- JSON：nlohmann/json，建议固定 v3.11.3 或仓库已有兼容固定版本，通过 CMake FetchContent 固定版本/提交；允许本地已安装包，记录离线依赖方法。不要在运行时联网。纯核心测试无需 JSON 依赖或下载。
- 日志：标准库有界滚动文件，记录操作错误、Win32 error/HRESULT、拓扑版本及状态；默认不记录窗口标题、用户内容或完整敏感路径；无遥测。
- RAII 管理 HANDLE、HWINEVENTHOOK、HDC、GDI 对象等；正确区分所有权，恢复 SelectObject 原对象后再销毁；不要释放借来的 HMONITOR/HWND。使用 std::optional 或显式 Result 表示失败，不吞错误。几何采用 int32_t 坐标及 int64_t 中间量，防止整数溢出。

## 3. 建议目录与依赖方向

```text
MonitorFusion/
  AGENTS.md
  README.md
  CMakeLists.txt
  CMakePresets.json
  .gitignore
  .github/workflows/ci.yml
  docs/{architecture.md,manual-test.md}
  resources/{app.manifest,app.rc}
  src/
    core/             # Rect, MonitorSnapshot, TopologyEngine, MergeEngine, WorkAreaPolicy
    controller/       # FusionController, WindowStateMachine, interfaces
    platform/win32/   # DisplayEnumerator, WindowManager, WinEventSource, TaskbarManager, Hotkey
    ui/               # TopologyCanvas, MainWindow, TrayController
    config/           # ProfileStore, schema migration
    main.cpp
  tests/              # geometry, workarea, group, state-machine, profile
```

依赖规则：core 不 include windows.h、不依赖 UI、JSON 或系统副作用；controller 依赖 core 与抽象端口；win32 实现端口，UI 仅提交命令/消费不可变快照；main 组装依赖。CMake 至少包含 fusion_core、fusion_core_tests、Windows 上的 MonitorFusion 目标。控制器可在无 Windows API 环境下使用 fake backend 测试。不要为每个小类型单独建文件。

## 4. 坐标、显示器与分组模型

统一使用 Windows 虚拟桌面物理像素、半开区间 [left,right) × [top,bottom)，支持负坐标与旋转后的桌面宽高；屏幕实际英寸、EDID 物理尺寸、刷新率及 UI DIP 都不参与合并判定。Rect 正面积，宽/高及运算先提升为 64 位，转换为 Win32 LONG 时检查范围。UI 坐标只在渲染/命中测试转换，不反写拓扑。

建议纯核心类型：Rect{int32_t left,top,right,bottom}; MonitorId（不透明字符串）；MonitorSnapshot{ id, label, bounds, workArea, primary, internalHint, dpiHint }; MonitorGroup{ id, memberIds, bounds, workArea, enabled }; TopologySnapshot{ generation, monitors, groups }。HMONITOR 与 Win32 设备映射保存在平台层，禁止持久化 HWND/HMONITOR/显示编号作为永久身份。

EnumDisplayMonitors + GetMonitorInfoW(MONITORINFOEXW) 提供活动桌面 RECT/rcWork 和 GDI source name；排除无效/非桌面伪监视器。QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS) + DisplayConfigGetDeviceInfo（SOURCE_NAME、TARGET_NAME）关联源与目标，获取设备路径、名称、输出技术，缓冲大小竞争时有界重试。镜像模式同一 source 的多个物理 target 只能算一个桌面矩形，禁止重复合并；无法可靠区分时标记并提示扩展模式。设备路径用于尽力持久识别，可能因端口/驱动变化失效；不可唯一匹配时暂停对应配置而不是猜测。内屏标记仅作提示，不写死内外屏位置。

每个活动桌面区域起始为 singleton；一个组成员唯一；有效组互不重叠；组 bounds 必须精确由成员无重叠、无洞覆盖；用 generation 使过时 UI 命令/窗口任务失效。拓扑刷新时重新验证已保存的合并树，不能仅使用旧坐标。

## 5. 合并算法：硬性产品规则

两矩形有且仅有完整相同边缘、方向相对时可合并。边长相同但错位、仅部分边缘接触、角点接触、间隙、重叠、无效矩形都不允许。横向只要求高度相同，纵向只要求宽度相同；不要求两屏同分辨率或刷新率。

```cpp
bool canMerge(const Rect& a, const Rect& b) {
    if (!a.valid() || !b.valid()) return false;
    const bool horizontal = a.top == b.top && a.bottom == b.bottom &&
        (a.right == b.left || b.right == a.left);
    const bool vertical = a.left == b.left && a.right == b.right &&
        (a.bottom == b.top || b.bottom == a.top);
    return horizontal || vertical;
}
```

merge 成功后以 min(left/top)、max(right/bottom) 得到矩形。每次二元合并 O(1)，使用 bounds 而非 workArea；没有像素级运算、交集裁剪或模糊容差。支持组与组/组与 singleton 合并。保存二叉合并树（叶=显示器 ID），拆分默认回到两个直接子组，另提供拆分为所有单屏。用户选择恰好两个当前组进行一次合并；2×2 通过先合并两行再合并行组实现。MVP 不自动搜索所有多选组合、不贪心全局合并、不以面积相等代替完整共边规则；有些可铺成矩形的布局并不能通过完整共边逐次合并，属于刻意限制。

候选邻接采用两两比较 O(n²)，正常桌面数量无需哈希索引。只有拓扑、合并组或工作区变化时重算；窗口事件只读取缓存矩形及 monitorId→groupId 索引。不得在窗口最大化路径执行全局拓扑搜索。提供结构化失败原因供 UI 展示（边不相接、边不等长/错位、组已变化、任务栏阻断等）。

## 6. 工作区域与任务栏政策（独立于几何）

MVP 使用 Windows 原生设置：设置 → 个性化 → 任务栏 → 任务栏行为，关闭所有显示器显示任务栏；由用户决定主屏。提供打开 `ms-settings:taskbar` 和 `ms-settings:display` 的按钮及提示。不要自动改注册表、重启 Explorer、隐藏 Shell_SecondaryTrayWnd、模拟点击系统设置或擅自更改主屏。Windows 的主任务栏位置是全局的；无法承诺每个组单独保留原生开始按钮。关闭多屏任务栏会同时影响非合并屏幕，UI 必须说明。自动隐藏任务栏不作为默认验证环境，遇到不稳定 workArea 暂停自动行为并提示。

使用每个成员的 rcMonitor 与 rcWork 计算四边保留条带（先验证 rcWork 正面积且在 bounds 内）。组的 bounds 用于几何合法性；组的 workArea 用于窗口定位。对每个非零 inset：若其对应的成员边与组同侧外边界重合，则累计该方向最大 inset，最后从整个组统一扣除各方向最大值；若保留条带位于组内部接缝，则该组的窗口跨屏功能暂停，提示用户关闭副屏任务栏或把主屏放到组外边界适当位置，绝不覆盖内部任务栏。组几何仍可绘制/保存。若最终工作区无面积、或与成员工作区之外区域相交，拒绝应用。允许外边界全宽/全高扣除造成少量空间浪费（例如左右并排仅一屏有底部任务栏）。不要从单个成员工作区取包围盒来计算全组可用区。AppBar 等保留区域也按同一政策处理。

举例：上屏 [0,-1080,1920,0]，下屏 [0,0,1920,1080]，下屏底部 48px 任务栏，组 bounds=[0,-1080,1920,1080]，workArea=[0,-1080,1920,1032]。若任务栏位于上屏底部接缝，禁止自动跨屏直至修复。其他屏幕主任务栏在组外则组不必人为扣除 48px。

## 7. 拓扑 UI 与操作

原生主窗口 + GDI Canvas：显示所有活动桌面矩形、编号、实际像素分辨率、主屏标记、内屏提示、组选中状态；同组使用同色边框且保留成员分隔线；显示组尺寸和可用区域，工作区错误时标记原因。根据所有 bounds 的包围盒按单一缩放比例居中并留 padding：scale=min(availableWidth/desktopWidth, availableHeight/desktopHeight)，x=(x-minX)*scale+offsetX，y 同理。只在 UI 使用浮点，命中测试采用同一逆变换或缓存绘制矩形；零尺寸窗口跳过绘制。WM_SIZE/WM_DPICHANGED 后刷新；WM_PAINT 双缓冲，变化后 InvalidateRect，不使用实时帧循环。

单击选中组、Ctrl+单击选择第二组；合并按钮只在两个不同组完整共边时可用；显示失败原因；支持拆分、关闭组自动最大化、打开 Windows 设置、全局开关、恢复已管理窗口。仅操作应用内分组，不提供拖动真实屏幕位置的隐式操作。托盘关闭主窗口不等于退出，退出命令明确恢复窗口并清理资源。全局热键建议 Ctrl+Alt+M 切换当前窗口跨屏、Ctrl+Alt+R 恢复当前窗口；注册失败可在设置修改，不能抢占系统热键。

## 8. 窗口管理：核心运行机制

普通权限用户会话，WinEventHook 使用 WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS；注册线程拥有消息循环。分别订阅 EVENT_OBJECT_LOCATIONCHANGE、EVENT_OBJECT_STATECHANGE、EVENT_OBJECT_DESTROY、EVENT_SYSTEM_FOREGROUND、EVENT_SYSTEM_MOVESIZESTART/END、EVENT_SYSTEM_MINIMIZESTART/END。不存在通用 EVENT_SYSTEM_MAXIMIZE；通过 IsZoomed + 状态转换判断。对象事件过滤 OBJID_WINDOW/CHILDID_SELF，系统事件按其文档语义过滤；DESTROY 在常规窗口有效性过滤之前清理记录。回调只投递事件到控制器，不做阻塞跨进程调用，防止重入。

窗口过滤：IsWindow、可见、非最小化、GA_ROOT、自身进程排除、WS_CHILD/WS_EX_TOOLWINDOW/WS_EX_NOACTIVATE 排除、通常要求 WS_THICKFRAME 和 WS_MAXIMIZEBOX；通过 DwmGetWindowAttribute(DWMWA_CLOAKED)、owner/class/process 进一步排除桌面、任务栏、开始菜单、输入法、工具提示、模态对话框及全屏窗口。不直接排除整个 explorer.exe（资源管理器应可用）；不假设所有特殊应用都可用。权限或应用尺寸限制导致失败时记录原因并停止重试，不提升权限绕过。

初次 native maximize 时，选择窗口所在显示器（MonitorFromWindow；仅当在有效启用的合并组内才处理）；手动热键可在普通窗口主动切换。保存 GetWindowPlacement（length 必须初始化）、原屏幕坐标矩形、进程 ID/线程及生命周期标记、原 showCmd、组 ID 与 generation；native maximize 后的 rcNormalPosition 已保存普通窗口位置，恢复快照将 showCmd 归一化为 SW_SHOWNORMAL 以还原合屏前普通窗口，失败回滚可用原始快照。WINDOWPLACEMENT 的工作区坐标绝不能直接传给 SetWindowPos；还原用 SetWindowPlacement，必要时另外使用经验证的屏幕坐标夹紧。

执行步骤：先 ShowWindowAsync(SW_RESTORE)；等待事件或有界定时器确认 !IsZoomed 且非最小化；获取 GetWindowRect 与 DWMWA_EXTENDED_FRAME_BOUNDS 计算可见边框补偿（统一物理像素；DWM 失败降级），SetWindowPos(SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS)；随后验证实际可见矩形，允许 DPI 后一次有界补偿；失败回滚。返回成功不等于异步操作完成。避免跨进程阻塞 SendMessage；不可避免时用有界超时并报告。窗口最终仍是普通放大窗口，IsZoomed=false，标题栏按钮/Win11 Snap 不能保证原生最大化语义；不修改第三方窗口样式、不注入。

状态机建议 Normal → RestoringNative → ApplyingRect → Fused → RestoringOriginal → Normal；另有 Minimized、Failed/取消路径。Fused 窗口再次 native maximize 时解释为还原请求；最小化保留组状态，恢复后在组仍有效时尝试恢复合屏；用户手动拖动/缩放则退出管理，尊重位置；关闭合屏/拆分/退出时仅还原仍由本软件管理的窗口，不改变未管理窗口。关闭前不应把最小化窗口强行弹出；拓扑失效时保证其恢复目标可见。手动热键为可靠还原兜底。应用自己改变尺寸且不接受合屏时有界失败，不持续争抢。

所有状态变化由单一控制器串行处理；每个窗口操作有 token、generation、deadline 与 expected rect；事件合并（如 50ms）、操作超时（如 1500ms）用消息循环定时器实现，不使用 sleep 阻塞 UI 或全局忽略时间窗。检查 IsWindow 和 PID/thread，响应 DESTROY 并丢弃旧 token；HWND 可复用，不能仅以 HWND 永久标识。重复 LOCATIONCHANGE 对已满足目标的窗口不得触发新操作。失败保留可恢复状态并给出诊断。默认不主动移动启动前已最大化窗口，除非用户明确操作。

## 9. 热插拔、系统通知与持久化

使用隐藏顶级窗口（非仅 message-only window）接收 WM_DISPLAYCHANGE、WM_SETTINGCHANGE、WM_DEVICECHANGE、WM_POWERBROADCAST，按需要注册设备通知；注册 TaskbarCreated 以重建托盘，更新工作区。显示环境通知防抖约 300ms，重读真实拓扑，递增 generation，取消旧操作。失效组暂停合屏，已管理窗口恢复到原窗口位置，若原显示器消失则使用最近可用显示器的 rcWork 将窗口限制在可访问范围；重新连接后重建匹配组，但不默认强制移动用户当前窗口。休眠/远程会话变化或枚举失败安全降级，不把空快照作为有效拓扑。

配置路径 `%LOCALAPPDATA%\MonitorFusion\config.json`，UTF-8、schemaVersion=1，保存设备 ID/路径、合并树、组启用状态、全局开关、热键、排除规则。坐标由实时拓扑派生，不以配置旧坐标强制布局。原子写入（同目录临时文件 + 安全替换）、坏 JSON 备份并使用安全默认、未知版本提示而非覆盖。不要持久化 HWND、窗口标题或完整窗口状态；崩溃后不盲目移动其他进程窗口。自动最大化默认关闭，用户创建有效组后明确启用；开机自启默认关闭。单实例（命名 mutex 按用户/会话作用域），正常退出卸载 hooks/hotkeys/托盘并有界恢复。

## 10. 构建约定与测试

实现如下 presets（空仓库需创建），README 记录依赖与准确命令：

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Windows preset 选择已安装的 MSVC（默认 VS 2022 generator、x64；支持更新版通过对应 preset/开发者环境），Debug/Release 多配置明确指定 configuration。Linux core-only preset 使用 Ninja 或明确记录的生成器，不构建 Windows UI，也不拉 JSON：

```sh
cmake --preset core-debug
cmake --build --preset core-debug
ctest --preset core-debug --output-on-failure
```

`BUILD_TESTING` 控制测试，建议 `FUSION_CORE_ONLY` 控制平台无关构建。单元测试用 CTest + 小型显式断言/失败退出码（Release 也必须生效），不依赖外网测试框架；GitHub Actions windows runner 构建 Debug/Release 并运行非交互测试，Linux 可选核心测试。GUI 双屏行为必须手动验证，CI 不代表实机通过。

必测几何用例：
- 上下等宽不同高度；左右等高不同宽度；交换输入顺序结果相同；负坐标；竖屏/旋转；混合 DPI 但物理像素边完全相同。
- 不等长、相同长度但错位、角点、1px 间隙、1px 重叠、零/负面积、极端 int32 坐标/溢出防护，均正确处理；不因 UI 缩放误判。
- 2×2 逐次合并、1×3、L 型拒绝、多个独立组、拆分不丢失成员、重复成员拒绝、旧 generation 事件拒绝；合并失败不修改原状态。
- 任务栏外边界扣除（包括左右组部分底边）、内部接缝阻断、主屏在组外、多个保留条带、无效 workArea；合并算法独立于任务栏。
- UI 变换/逆变换，负坐标与极端窗口尺寸；配置往返、损坏 JSON、设备 ID 不匹配、版本不支持（配置测试仅在启用依赖时运行）。
- fake backend 状态机：最大化→恢复→调整→验证、事件递归、重复事件、超时回滚、权限失败、二次最大化还原、最小化恢复、手动拖动、DESTROY/HWND 复用、热插拔中取消、正常退出恢复。测试不可假定异步 API 返回即成功。

实机验收（docs/manual-test.md 记录 OS、分辨率、DPI、应用版本、实际结果）：笔记本内屏+外屏上下及左右、至少一组宽/高不同不能合并、2×2 多屏（有设备再验证）、100%/150% 混合 DPI、Chrome/Edge/Notepad/Explorer/VS Code、窗口最大化及还原、Win11 Snap 限制、最小化、普通/管理员窗口差异、任务栏只在主屏且不覆盖、拔插 HDMI/USB-C、合盖/睡眠、Explorer 重启、退出、连续操作无死循环。没有对应硬件或 Windows 会话则标记未测试。

## 11. 实现阶段（按顺序推进）

1. Bootstrap：CMake/presets/README、纯核心 Rect、合并树、工作区政策、测试；先确保核心测试可运行。
2. 显示拓扑 UI：Win32 枚举/设备映射、GDI Canvas、选择/合并/拆分、只读任务栏提示、配置；验证组 bounds 与实际坐标。
3. 手动窗口 PoC：热键、窗口过滤、位置及还原、DPI/DWM 补偿、托盘；先证明普通窗口跨屏可靠，不先加入自动 hook。
4. 自动模式：WinEventHook、异步状态机、事件合并、超时、二次最大化、最小化；自动模式可随时关闭。单元测试 fake backend。
5. 环境变化及产品化：热插拔、睡眠、退出恢复、日志、单实例、CI、手动验收；修复真实环境问题后再考虑 P1。

阶段完成条件：实际代码已实现，相关测试通过或明确报告环境阻塞，README 与手动测试文档更新。若在 Codex Linux 沙箱只完成核心，必须明确 Windows 部分未编译/未实测，不得伪造通过。保留后续任务清单，不要在无测试证据时宣称项目完整可发布。

## 12. 官方资料（实现时优先核对）

- WinEventHook: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook
- QueryDisplayConfig: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-querydisplayconfig
- DisplayConfigGetDeviceInfo: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-displayconfiggetdeviceinfo
- MONITORINFO: https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-monitorinfo
- SetWindowPos: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos
- WINDOWPLACEMENT: https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-windowplacement
- GetWindowPlacement: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getwindowplacement
- SetWindowPlacement: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowplacement
- High DPI: https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows
- DwmGetWindowAttribute: https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmgetwindowattribute

本规范是待实现的工程设计，不代表代码已经编译或验证。遇到 Windows 版本/应用兼容差异时，以公开 API 及实际测试为准，保留手动跨屏热键作为自动最大化的降级方案。
