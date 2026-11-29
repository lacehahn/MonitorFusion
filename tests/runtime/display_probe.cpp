#include "platform/win32/display_enumerator.h"

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace {
void printRect(std::ostream& out, const fusion::Rect& r) {
    out << '[' << r.left << ',' << r.top << ',' << r.right << ',' << r.bottom << ')';
}
fusion::Rect rect(const RECT& r) { return {r.left, r.top, r.right, r.bottom}; }

struct BarProbe {
    unsigned primary{}, secondary{}, visibleSecondary{};
};

BOOL CALLBACK printBar(HWND window, LPARAM argument) {
    auto& probe = *reinterpret_cast<BarProbe*>(argument);
    wchar_t type[64]{};
    if (!GetClassNameW(window, type, 64)) return TRUE;
    const auto name = std::wstring_view(type);
    const bool primary = name == L"Shell_TrayWnd";
    if (!primary && name != L"Shell_SecondaryTrayWnd") return TRUE;
    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) return TRUE;
    const bool visible = IsWindowVisible(window) != FALSE;
    if (primary) ++probe.primary;
    else { ++probe.secondary; if (visible) ++probe.visibleSecondary; }
    std::cout << (primary ? "native-primary=" : "native-secondary=");
    printRect(std::cout, rect(bounds));
    std::cout << " visible=" << visible << '\n';
    return TRUE;
}
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 2 && std::wstring_view(argv[1]) == L"--taskbars") {
        BarProbe probe;
        if (!EnumWindows(printBar, reinterpret_cast<LPARAM>(&probe))) return 2;
        std::cout << "primary=" << probe.primary << " secondary=" << probe.secondary
                  << " visibleSecondary=" << probe.visibleSecondary << '\n';
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--resources") {
        const auto pid = static_cast<DWORD>(_wcstoui64(argv[2], nullptr, 0));
        const auto process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (!process) return 2;
        DWORD count{};
        const BOOL ok = GetProcessHandleCount(process, &count);
        std::cout << "gdi=" << GetGuiResources(process, GR_GDIOBJECTS)
                  << " user=" << GetGuiResources(process, GR_USEROBJECTS)
                  << " handles=" << count << '\n';
        CloseHandle(process);
        return ok ? 0 : 2;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--window") {
        const auto hwnd = reinterpret_cast<HWND>(_wcstoui64(argv[2], nullptr, 0));
        RECT screen{}, frame{};
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowRect(hwnd, &screen) || !GetWindowPlacement(hwnd, &placement)) return 2;
        std::cout << "screen=";
        printRect(std::cout, rect(screen));
        std::cout << " normalWorkspace=";
        printRect(std::cout, rect(placement.rcNormalPosition));
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
            std::cout << " visible=";
            printRect(std::cout, rect(frame));
        }
        unsigned coveredTaskbars{};
        auto below = GetWindow(hwnd, GW_HWNDNEXT);
        for (unsigned remaining = 4096; below && remaining; --remaining, below = GetWindow(below, GW_HWNDNEXT)) {
            wchar_t type[64]{};
            RECT native{};
            if (!IsWindowVisible(below) || !GetClassNameW(below, type, 64) || !GetWindowRect(below, &native)) continue;
            const std::wstring_view name(type);
            if ((name == L"Shell_TrayWnd" || name == L"Shell_SecondaryTrayWnd") &&
                rect(frame).contains(rect(native))) ++coveredTaskbars;
        }
        std::cout << " zoomed=" << IsZoomed(hwnd) << " minimized=" << IsIconic(hwnd)
                  << " topmost=" << ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0)
                  << " coveredTaskbars=" << coveredTaskbars
                  << " dpi=" << GetDpiForWindow(hwnd) << '\n';
        return 0;
    }
    std::ofstream file;
    if (argc == 2) file.open(std::filesystem::path(argv[1]));
    if (argc == 2 && !file) return 2;
    std::ostream& out = argc == 2 ? file : std::cout;
    const auto snapshot = fusion::win32::enumerateDisplays();
    const auto& model = snapshot.model;
    out << "reliable=" << snapshot.reliable << " activeDesktopRegions=" << model.monitors.size() << '\n';
    for (std::size_t i = 0; i < model.monitors.size(); ++i) {
        const auto& item = model.monitors[i];
        out << i + 1 << ' ' << item.label << " bounds=";
        printRect(out, item.bounds);
        out << " work=";
        printRect(out, item.workArea);
        out << " dpi=" << item.dpi << " rotation=" << item.rotation << " refresh=";
        if (item.refreshDenominator)
            out << std::fixed << std::setprecision(3)
                << static_cast<double>(item.refreshNumerator) / item.refreshDenominator;
        else out << "unknown";
        out << " primary=" << item.primary << " internalHint=" << item.internalHint
            << " stableIdentity=" << item.stableIdentity << '\n';
        for (std::size_t j = 0; j < i; ++j)
            out << "  pair " << j + 1 << '+' << i + 1 << " canMerge="
                << fusion::canMerge(item.bounds, model.monitors[j].bounds) << '\n';
    }
    APPBARDATA bar{};
    bar.cbSize = sizeof(bar);
    if (SHAppBarMessage(ABM_GETTASKBARPOS, &bar)) {
        out << "primaryTaskbar edge=" << bar.uEdge << " rect=";
        printRect(out, rect(bar.rc));
        out << '\n';
    }
    out << "taskbarAutoHide=" << ((SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE) != 0)
        << " secondaryTaskbarFound=" << (FindWindowW(L"Shell_SecondaryTrayWnd", nullptr) != nullptr) << '\n';
    for (const auto& message : snapshot.diagnostics) out << message << '\n';
    return snapshot.reliable && out ? 0 : 1;
}
