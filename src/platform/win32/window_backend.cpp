#include "platform/win32/window_backend.h"

#include <dwmapi.h>
#include <algorithm>
#include <cwchar>
#include <limits>
#include <memory>

namespace fusion::win32 {
namespace {
thread_local HWND eventReceiver{};
constexpr UINT positionFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
HWND handle(WindowId id) { return reinterpret_cast<HWND>(id); }
Rect rect(RECT r) { return {r.left, r.top, r.right, r.bottom}; }
std::uint64_t identity(HWND window) {
    DWORD pid{};
    const auto thread = GetWindowThreadProcessId(window, &pid);
    if (!thread || pid == GetCurrentProcessId()) return 0;
    return (static_cast<std::uint64_t>(pid) << 32) | thread;
}

Rect visibleRect(HWND window, Rect fallback) {
    RECT frame{};
    return SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) &&
        rect(frame).valid() ? rect(frame) : fallback;
}

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                       static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::optional<std::wstring> executableName(HWND window) {
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    const std::unique_ptr<void, decltype(&CloseHandle)> process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    if (!process) return {};
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) return {};
    path.resize(length);
    const auto slash = path.find_last_of(L"\\/");
    return path.substr(slash == std::wstring::npos ? 0 : slash + 1);
}

void CALLBACK winEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!eventReceiver || !window || child != CHILDID_SELF) return;
    if (event >= EVENT_OBJECT_CREATE && object != OBJID_WINDOW) return;
    auto kind = WindowEvent::Changed;
    if (event == EVENT_OBJECT_DESTROY) kind = WindowEvent::Destroyed;
    else if (event == EVENT_SYSTEM_MOVESIZESTART) kind = WindowEvent::MoveStart;
    else if (event == EVENT_SYSTEM_MOVESIZEEND) kind = WindowEvent::MoveEnd;
    else if (event == EVENT_SYSTEM_FOREGROUND) kind = WindowEvent::Foreground;
    PostMessageW(eventReceiver, WinEvents::message, reinterpret_cast<WPARAM>(window), static_cast<LPARAM>(kind));
}
} // namespace

WindowBackend::~WindowBackend() {
    for (const auto& [id, placements] : saved_)
        if (placements.raisedFullscreen) setFullscreenPresentation(id, false);
}

std::optional<Rect> WindowBackend::foregroundBounds(HWND window) const {
    RECT bounds{};
    if (!window || !IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &bounds)) return {};
    const auto visible = visibleRect(window, rect(bounds));
    return visible.valid() ? std::optional(visible) : std::nullopt;
}

HWND WindowBackend::fullscreenInteractionWindow(HWND window) const {
    if (!window) return nullptr;
    const auto root = GetAncestor(window, GA_ROOT);
    if (!root) return window;
    const auto style = GetWindowLongPtrW(root, GWL_STYLE);
    const auto extended = GetWindowLongPtrW(root, GWL_EXSTYLE);
    const auto owner = GetWindow(root, GW_OWNER);
    if (!owner || !(style & WS_POPUP) || (style & WS_CAPTION) == WS_CAPTION ||
        (extended & WS_EX_DLGMODALFRAME)) return root;
    const auto found = saved_.find(reinterpret_cast<WindowId>(owner));
    if (found == saved_.end() || !found->second.fullscreen || identity(owner) != found->second.current.identity)
        return root;
    DWORD popupPid{}, ownerPid{};
    GetWindowThreadProcessId(root, &popupPid);
    GetWindowThreadProcessId(owner, &ownerPid);
    return popupPid && popupPid == ownerPid ? owner : root;
}

std::optional<WindowView> WindowBackend::inspect(WindowId id) {
    HWND window = handle(id);
    const auto tag = identity(window);
    if (!tag || !IsWindowVisible(window) || GetAncestor(window, GA_ROOT) != window) return {};
    RECT screen{};
    if (!GetWindowRect(window, &screen)) return {};
    const bool zoomed = IsZoomed(window) != FALSE;
    const bool minimized = IsIconic(window) != FALSE;
    const bool borderless = !zoomed && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION;
    return WindowView{tag, !zoomed && !minimized ?
        visibleRect(window, rect(screen)) : rect(screen), zoomed, minimized, borderless};
}

bool WindowBackend::eligible(HWND window, WindowScope scope, bool managed) {
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    const auto extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    constexpr auto required = WS_THICKFRAME | WS_MAXIMIZEBOX;
    const bool fullscreen = scope == WindowScope::Fullscreen;
    if ((style & WS_CHILD) || (extended & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return false;
    if (!fullscreen && (style & required) != required) return false;
    if (const auto owner = GetWindow(window, GW_OWNER); owner &&
        (!fullscreen || (identity(owner) >> 32) != (identity(window) >> 32))) return false;
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    wchar_t name[256]{};
    if (!GetClassNameW(window, name, 256)) return false;
    constexpr const wchar_t* excluded[] = {L"#32770", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
        L"Progman", L"WorkerW", L"Windows.UI.Core.CoreWindow", L"tooltips_class32", L"IME"};
    for (const auto* entry : excluded) if (wcscmp(name, entry) == 0) return false;
    if (!fullscreen && !managed && !IsZoomed(window)) {
        RECT screen{};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetWindowRect(window, &screen) &&
            GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &monitor) &&
            visibleRect(window, rect(screen)).contains(rect(monitor.rcMonitor))) return false;
    }
    if (!profile || (profile->allow.empty() && profile->deny.empty())) return true;
    const auto base = executableName(window);
    if (!base) return false;
    const auto includes = [&](const auto& list) {
        return std::any_of(list.begin(), list.end(), [&](const auto& item) {
            const auto expected = wide(item);
            return CompareStringOrdinal(base->c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
        });
    };
    return !includes(profile->deny) && (profile->allow.empty() || includes(profile->allow));
}

std::optional<WindowTarget> WindowBackend::target(WindowId id) {
    const auto window = handle(id);
    // 已由本程序扩大的单屏窗口不应被当成独占全屏窗口。
    if (!resolve || !eligible(window, WindowScope::CrossScreen, saved_.contains(id))) return {};
    return resolve(MonitorFromWindow(window, MONITOR_DEFAULTTONULL));
}

std::optional<WindowTarget> WindowBackend::singleScreenTarget(WindowId id) {
    const auto window = handle(id);
    if (!resolveSingleScreen || !IsZoomed(window) || !eligible(window, WindowScope::SingleScreen)) return {};
    return resolveSingleScreen(MonitorFromWindow(window, MONITOR_DEFAULTTONULL));
}

std::optional<WindowTarget> WindowBackend::fullscreenTarget(WindowId id, const WindowView& view) {
    const auto window = handle(id);
    if (!resolve || !isForegroundWindow(id)) return {};
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
    auto target = resolve(monitor);
    if (!target || !target->verticallyStacked) return {};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info) || view.visible != rect(info.rcMonitor) ||
        !eligible(window, WindowScope::Fullscreen)) return {};
    target->scope = WindowScope::Fullscreen;
    return target;
}

bool WindowBackend::isForegroundWindow(WindowId id) {
    return handle(id) == fullscreenInteractionWindow(GetForegroundWindow());
}

bool WindowBackend::fullscreenPointerInteraction(WindowId id, Rect area) {
    const auto found = saved_.find(id);
    if (found == saved_.end() || !found->second.chromeFullscreen) return false;
    POINT pointer{};
    if (!GetCursorPos(&pointer) || pointer.x < area.left || pointer.x >= area.right ||
        pointer.y < area.top || pointer.y >= area.bottom) return false;
    if (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0) return true;
    // WinEvent 可能在鼠标已松开后到达。底部控件附近仍按交互处理。
    constexpr int controlAreaDip = 96;
    const int dpi = static_cast<int>(GetDpiForWindow(handle(id)));
    return static_cast<std::int64_t>(area.bottom) - pointer.y <= MulDiv(controlAreaDip, dpi ? dpi : 96, 96);
}

bool WindowBackend::check(BOOL result) {
    error_ = result ? ERROR_SUCCESS : GetLastError();
    return result != FALSE;
}

bool WindowBackend::capture(WindowId id, bool preservePrevious, WindowScope scope) {
    if (preservePrevious && !saved_.contains(id)) return false;
    const auto window = handle(id);
    Saved item;
    item.identity = identity(window);
    item.placement.length = sizeof(item.placement);
    RECT screen{};
    if (!item.identity || !check(GetWindowPlacement(window, &item.placement)) ||
        !check(GetWindowRect(window, &screen))) return false;
    item.screen = rect(screen);
    auto& placements = saved_[id];
    if (preservePrevious) placements.previous = placements.current;
    else placements.previous.reset();
    placements.fullscreen = scope == WindowScope::Fullscreen;
    const auto base = placements.fullscreen ? executableName(window) : std::nullopt;
    placements.chromeFullscreen = base && CompareStringOrdinal(base->c_str(), -1, L"chrome.exe", -1, TRUE) == CSTR_EQUAL;
    placements.current = item;
    return true;
}

void WindowBackend::resumePreviousPlacement(WindowId id) {
    auto& placements = saved_.at(id);
    placements.current = *placements.previous;
    placements.previous.reset();
    placements.fullscreen = false;
    placements.chromeFullscreen = false;
}

bool WindowBackend::unmaximize(WindowId id) {
    return check(ShowWindowAsync(handle(id), SW_RESTORE));
}

bool WindowBackend::resize(WindowId id, Rect work, WindowScope scope) {
    ++resizeRequests;
    const auto window = handle(id);
    RECT bounds{};
    if (!check(GetWindowRect(window, &bounds))) return false;
    const auto frame = visibleRect(window, rect(bounds));
    const auto left = static_cast<std::int64_t>(work.left) + bounds.left - frame.left;
    const auto right = static_cast<std::int64_t>(work.right) + bounds.right - frame.right;
    const auto top = static_cast<std::int64_t>(work.top) + bounds.top - frame.top;
    const auto bottom = static_cast<std::int64_t>(work.bottom) + bounds.bottom - frame.bottom;
    const auto inRange = [](auto v) { return v >= INT_MIN && v <= INT_MAX; };
    if (!inRange(left) || !inRange(top) || !inRange(right) || !inRange(bottom) ||
        !inRange(right - left) || !inRange(bottom - top) || right <= left || bottom <= top) {
        error_ = ERROR_ARITHMETIC_OVERFLOW;
        return false;
    }
    // Chromium 会在 WM_WINDOWPOSCHANGING 中把同一监视器上的全屏窗口改回单屏大小。
    // 仅对已确认的全屏窗口跳过预调整通知，保留调整后的尺寸通知与回滚验证。
    const UINT flags = positionFlags | (scope == WindowScope::Fullscreen ? SWP_NOSENDCHANGING : 0);
    if (scope == WindowScope::Fullscreen && (IsZoomed(window) || IsIconic(window) ||
        (saved_.contains(id) && !IsWindowVisible(window)) ||
        (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION)) {
        error_ = ERROR_OPERATION_ABORTED;
        return false;
    }
    return check(SetWindowPos(window, nullptr, static_cast<int>(left), static_cast<int>(top),
                              static_cast<int>(right - left), static_cast<int>(bottom - top), flags));
}

void WindowBackend::setFullscreenPresentation(WindowId id, bool active) {
    const auto found = saved_.find(id);
    if (found == saved_.end()) return;
    auto& placements = found->second;
    const auto window = handle(id);
    if (identity(window) != placements.current.identity) return;
    constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                           SWP_NOSENDCHANGING | SWP_ASYNCWINDOWPOS;
    const bool topmost = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (!active && placements.raisedFullscreen) {
        if (topmost && !check(SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, flags))) {
            failure("restore fullscreen z-order");
            return;
        }
        placements.raisedFullscreen = false;
    } else if (active && !topmost && IsWindowVisible(window) && !IsIconic(window) && !IsZoomed(window) &&
               (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) {
        if (check(SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, flags))) placements.raisedFullscreen = true;
        else failure("raise fullscreen above taskbar");
    }
}

bool WindowBackend::restore(WindowId id, bool minimized, bool rollback) {
    auto& item = saved_.at(id).current;
    const auto window = handle(id);
    if (identity(window) != item.identity) return false;
    auto placement = item.placement;
    placement.flags = WPF_ASYNCWINDOWPLACEMENT;
    if (minimized) placement.showCmd = SW_SHOWMINNOACTIVE;
    else if (!rollback) placement.showCmd = SW_SHOWNOACTIVATE;
    item.expectedNormal = placement.rcNormalPosition;
    const auto& screen = item.screen;
    const RECT original{screen.left, screen.top, screen.right, screen.bottom};
    item.systemReposition = MonitorFromRect(&original, MONITOR_DEFAULTTONULL) == nullptr;
    return check(SetWindowPlacement(window, &placement));
}

bool WindowBackend::restored(WindowId id, bool minimized, bool rollback) {
    const auto& item = saved_.at(id).current;
    const auto window = handle(id);
    WINDOWPLACEMENT current{};
    current.length = sizeof(current);
    if (!GetWindowPlacement(window, &current) || (IsIconic(window) != FALSE) != minimized) return false;
    if (!minimized && (IsZoomed(window) != FALSE) != (rollback && item.placement.showCmd == SW_SHOWMAXIMIZED))
        return false;
    if (EqualRect(&current.rcNormalPosition, &item.expectedNormal)) return true;
    // SetWindowPlacement 可在原屏断开后把不可见的还原坐标移到仍在线的屏幕。
    return item.systemReposition && !minimized && MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
}

void WindowBackend::forget(WindowId id) {
    setFullscreenPresentation(id, false);
    saved_.erase(id);
}
void WindowBackend::failure(const char* action) {
    if (report) report(action, error_);
    error_ = ERROR_SUCCESS;
}
void WindowBackend::completed(const char* action, std::uint64_t elapsed) {
    if (measure) measure(action, elapsed);
}

bool WinEvents::start(HWND receiver) {
    if (eventReceiver) return false;
    eventReceiver = receiver;
    constexpr DWORD events[] = {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_STATECHANGE,
        EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, EVENT_OBJECT_DESTROY, EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MOVESIZESTART,
        EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND};
    for (const auto event : events) {
        auto hook = SetWinEventHook(event, event, nullptr, winEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!hook) { stop(); return false; }
        hooks_.push_back(hook);
    }
    return true;
}

void WinEvents::stop() {
    for (const auto hook : hooks_) UnhookWinEvent(hook);
    eventReceiver = nullptr;
    hooks_.clear();
}

} // namespace fusion::win32
