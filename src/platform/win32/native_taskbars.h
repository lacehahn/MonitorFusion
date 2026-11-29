#pragma once

#include "core/group_model.h"

#include <windows.h>
#include <unordered_map>

namespace fusion::win32 {

// 只管理本进程曾隐藏的原生副任务栏，避免显示原本被系统或其他程序隐藏的窗口。
class NativeTaskbars {
public:
    struct Result {
        unsigned present{}, selected{}, failed{};
        std::unordered_map<MonitorId, Rect> released;
    };
    NativeTaskbars() = default;
    NativeTaskbars(const NativeTaskbars&) = delete;
    NativeTaskbars& operator=(const NativeTaskbars&) = delete;
    ~NativeTaskbars();
    Result apply(const GroupModel& model, const std::vector<MonitorId>& selected);
    [[nodiscard]] static std::unordered_map<MonitorId, Rect> fullscreenWorkAreas(const GroupModel& model);
    void restore();

private:
    struct Identity {
        DWORD pid{}, tid{};
        bool operator==(const Identity&) const = default;
    };
    static Identity identify(HWND window, DWORD explorer, bool includePrimary = false);
    static DWORD explorerPid();
    struct HiddenBar { Identity identity; MonitorId monitor; Rect strip; };
    std::unordered_map<HWND, HiddenBar> owned_;
};

} // namespace fusion::win32
