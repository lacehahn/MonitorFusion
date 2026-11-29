#include "platform/win32/display_enumerator.h"

#include <windows.h>
#include <shellscalingapi.h>

#include <map>
#include <string>

namespace fusion::win32 {
namespace {
std::string narrow(const wchar_t* value) {
    if (!value) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), size, nullptr, nullptr)) return {};
    result.pop_back();
    return result;
}

using PathsBySource = std::map<std::wstring, std::vector<DISPLAYCONFIG_PATH_TARGET_INFO>>;

LONG readPaths(PathsBySource& sources) {
    for (int attempt = 0; attempt < 4; ++attempt) {
        UINT32 pathCount{}, modeCount{};
        LONG error = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (error != ERROR_SUCCESS) return error;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        error = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                                   &modeCount, modes.data(), nullptr);
        if (error == ERROR_INSUFFICIENT_BUFFER) continue;
        if (error != ERROR_SUCCESS) return error;
        for (UINT32 i = 0; i < pathCount; ++i) {
            const auto& path = paths[i];
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                             path.sourceInfo.adapterId, path.sourceInfo.id};
            error = DisplayConfigGetDeviceInfo(&source.header);
            if (error != ERROR_SUCCESS) return error;
            sources[source.viewGdiDeviceName].push_back(path.targetInfo);
        }
        return ERROR_SUCCESS;
    }
    return ERROR_INSUFFICIENT_BUFFER;
}

struct EnumContext { DisplaySnapshot& snapshot; const PathsBySource& sources; };

BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto& context = *reinterpret_cast<EnumContext*>(data);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    Rect bounds{info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.bottom};
    Rect work{info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom};
    if (!bounds.valid()) return TRUE;
    const auto fallback = narrow(info.szDevice);
    const bool primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    MonitorSnapshot item{fallback, fallback, bounds, work, primary};
    item.stableIdentity = false;
    UINT dpiY{};
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &item.dpi, &dpiY))) item.dpi = 0;
    if (const auto found = context.sources.find(info.szDevice); found != context.sources.end()) {
        if (found->second.size() == 1) {
            const auto& path = found->second.front();
            DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
            target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target),
                             path.adapterId, path.id};
            const LONG error = DisplayConfigGetDeviceInfo(&target.header);
            if (error == ERROR_SUCCESS) {
                const auto id = narrow(target.monitorDevicePath);
                const auto label = narrow(target.monitorFriendlyDeviceName);
                if (!id.empty()) { item.id = id; item.stableIdentity = true; }
                if (!label.empty()) item.label = label;
            } else {
                context.snapshot.diagnostics.push_back("DisplayConfigGetDeviceInfo: " + std::to_string(error));
            }
            const auto tech = path.outputTechnology;
            item.internalHint = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
                tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS ||
                tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
                tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
            item.rotation = static_cast<unsigned>(path.rotation);
            item.refreshNumerator = path.refreshRate.Numerator;
            item.refreshDenominator = path.refreshRate.Denominator;
        } else {
            item.label += " (mirror)";
            context.snapshot.diagnostics.push_back("Mirrored desktop source");
        }
    }
    context.snapshot.model.monitors.push_back(std::move(item));
    return TRUE;
}
} // namespace

DisplaySnapshot enumerateDisplays() {
    DisplaySnapshot result;
    PathsBySource sources;
    const auto error = readPaths(sources);
    if (error != ERROR_SUCCESS) {
        sources.clear();
        result.diagnostics.push_back("QueryDisplayConfig: " + std::to_string(error));
    }
    EnumContext context{result, sources};
    if (!EnumDisplayMonitors(nullptr, nullptr, collect, reinterpret_cast<LPARAM>(&context))) {
        result.diagnostics.push_back("EnumDisplayMonitors failed: " + std::to_string(GetLastError()));
        return result;
    }
    std::map<std::string, unsigned> identities;
    for (const auto& item : result.model.monitors) ++identities[item.id];
    unsigned temporary{};
    for (auto& item : result.model.monitors) {
        if (identities[item.id] > 1) {
            item.id = "ambiguous-" + std::to_string(++temporary);
            item.stableIdentity = false;
        }
    }
    result.reliable = !result.model.monitors.empty() && error == ERROR_SUCCESS;
    result.model.resetToSingletons();
    return result;
}

} // namespace fusion::win32
