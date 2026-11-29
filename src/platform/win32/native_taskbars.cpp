#include "platform/win32/native_taskbars.h"
#include "core/work_area.h"

#include <algorithm>
#include <unordered_set>

namespace fusion::win32 {

NativeTaskbars::~NativeTaskbars() { restore(); }

DWORD NativeTaskbars::explorerPid() {
    DWORD result{};
    if (const auto primary = FindWindowW(L"Shell_TrayWnd", nullptr))
        GetWindowThreadProcessId(primary, &result);
    return result;
}

NativeTaskbars::Identity NativeTaskbars::identify(HWND window, DWORD explorer) {
    if (!explorer) return {};
    DWORD pid{};
    const auto tid = GetWindowThreadProcessId(window, &pid);
    if (!tid || pid != explorer) return {};
    wchar_t name[64]{};
    if (!GetClassNameW(window, name, 64) || lstrcmpW(name, L"Shell_SecondaryTrayWnd") != 0)
        return {};
    return {pid, tid};
}

NativeTaskbars::Result NativeTaskbars::apply(const GroupModel& model, const std::vector<MonitorId>& selected) {
    struct Scan {
        DWORD explorer{};
        std::unordered_map<HWND, Identity> bars;
    } scan;
    scan.explorer = explorerPid();
    if (!scan.explorer || !EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Scan*>(data);
        if (const auto id = identify(window, result.explorer); id.pid)
            result.bars.emplace(window, id);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&scan))) return {};

    struct Destination { const MonitorSnapshot* monitor; Rect liveWork; };
    std::unordered_map<HMONITOR, Destination> destinations;
    for (const auto& monitor : model.monitors) {
        if (monitor.primary || !monitor.stableIdentity ||
            std::find(selected.begin(), selected.end(), monitor.id) == selected.end()) continue;
        const auto handle = MonitorFromPoint({monitor.bounds.left, monitor.bounds.top}, MONITOR_DEFAULTTONULL);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (handle && GetMonitorInfoW(handle, &info) && !(info.dwFlags & MONITORINFOF_PRIMARY) &&
            monitor.bounds == Rect{info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.bottom})
            destinations.emplace(handle, Destination{&monitor,
                {info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom}});
    }

    Result result{static_cast<unsigned>(scan.bars.size())};
    std::unordered_set<HWND> wanted;
    std::unordered_map<HMONITOR, unsigned> barsPerMonitor;
    for (const auto& [window, identity] : scan.bars) {
        (void)identity;
        ++barsPerMonitor[MonitorFromWindow(window, MONITOR_DEFAULTTONULL)];
    }
    for (const auto& [window, identity] : scan.bars) {
        const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
        if (const auto dest = destinations.find(monitor); dest != destinations.end()) {
            wanted.insert(window);
            ++result.selected;
            if (identify(window, scan.explorer) != identity) continue;
            const auto& screen = *dest->second.monitor;
            RECT native{};
            if (!GetWindowRect(window, &native)) continue;
            const Rect rectangle{native.left, native.top, native.right, native.bottom};
            if (IsWindowVisible(window)) {
                if (ShowWindowAsync(window, SW_HIDE)) owned_[window] = {identity, screen.id, rectangle};
                else ++result.failed;
            } else if (const auto own = owned_.find(window); own != owned_.end() && barsPerMonitor[monitor] == 1 &&
                       own->second.identity == identity && own->second.monitor == screen.id &&
                       own->second.strip == rectangle && dest->second.liveWork == screen.workArea) {
                if (const auto area = releaseTaskbarStrip(screen.bounds, screen.workArea, rectangle))
                    result.released.emplace(screen.id, *area);
            }
        }
    }
    std::erase_if(owned_, [&](const auto& entry) {
        const auto& [window, record] = entry;
        if (identify(window, scan.explorer) != record.identity) return true;
        if (wanted.contains(window)) return false;
        if (ShowWindowAsync(window, SW_SHOWNA)) return true;
        ++result.failed;
        return false;
    });
    return result;
}

void NativeTaskbars::restore() {
    const auto explorer = explorerPid();
    for (const auto& [window, record] : owned_)
        if (identify(window, explorer) == record.identity) ShowWindowAsync(window, SW_SHOWNA);
    owned_.clear();
}
} // namespace fusion::win32
