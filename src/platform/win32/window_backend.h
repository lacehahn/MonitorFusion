#pragma once

#include "controller/window_controller.h"
#include "config/profile.h"

#include <windows.h>
#include <functional>
#include <unordered_map>

namespace fusion::win32 {

class WindowBackend final : public WindowPort {
public:
    std::function<std::optional<WindowTarget>(HMONITOR)> resolve;
    std::function<std::optional<WindowTarget>(HMONITOR)> resolveSingleScreen;
    std::function<void(const char*, DWORD)> report;
    std::function<void(const char*, std::uint64_t)> measure;
    const Profile* profile{};
    std::uint64_t resizeRequests{};

    std::optional<WindowView> inspect(WindowId id) override;
    std::optional<WindowTarget> target(WindowId id) override;
    std::optional<WindowTarget> singleScreenTarget(WindowId id) override;
    std::optional<WindowTarget> fullscreenTarget(WindowId id, const WindowView& view) override;
    bool capture(WindowId id) override;
    bool unmaximize(WindowId id) override;
    bool resize(WindowId id, Rect work) override;
    bool restore(WindowId id, bool minimized, bool rollback) override;
    bool restored(WindowId id, bool minimized, bool rollback) override;
    void forget(WindowId id) override;
    void failure(const char* action) override;
    void completed(const char* action, std::uint64_t elapsed) override;

private:
    struct Saved {
        WINDOWPLACEMENT placement{};
        Rect screen;
        RECT expectedNormal{};
        std::uint64_t identity{};
        bool systemReposition{};
    };
    std::unordered_map<WindowId, Saved> saved_;
    DWORD error_{};
    bool eligible(HWND window, WindowScope scope, bool managed = false);
    bool check(BOOL result);
};

class WinEvents {
public:
    static constexpr UINT message = WM_APP + 1;
    WinEvents() = default;
    WinEvents(const WinEvents&) = delete;
    WinEvents& operator=(const WinEvents&) = delete;
    ~WinEvents() { stop(); }
    bool start(HWND receiver);
    void stop();
private:
    std::vector<HWINEVENTHOOK> hooks_;
};
} // namespace fusion::win32
