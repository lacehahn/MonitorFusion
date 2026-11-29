#pragma once

#include "core/geometry.h"

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fusion {

using WindowId = std::uintptr_t;
struct WindowView {
    std::uint64_t identity{};
    Rect visible;
    bool zoomed{};
    bool minimized{};
    bool borderless{};
};
enum class WindowScope { CrossScreen, SingleScreen, Fullscreen };
struct WindowTarget {
    Rect work;
    std::uint64_t generation{};
    WindowScope scope{WindowScope::CrossScreen};
    bool verticallyStacked{};
    std::optional<Rect> fullscreenWork;
};
enum class WindowEvent { Changed, Destroyed, MoveStart, MoveEnd, Foreground };

class WindowPort {
public:
    virtual ~WindowPort() = default;
    virtual std::optional<WindowView> inspect(WindowId id) = 0;
    virtual std::optional<WindowTarget> target(WindowId id) = 0;
    virtual std::optional<WindowTarget> singleScreenTarget(WindowId) { return {}; }
    virtual std::optional<WindowTarget> fullscreenTarget(WindowId, const WindowView&) { return {}; }
    virtual bool capture(WindowId id, bool preservePrevious = false) = 0;
    virtual void resumePreviousPlacement(WindowId) {}
    virtual bool unmaximize(WindowId id) = 0;
    virtual bool resize(WindowId id, Rect work, WindowScope scope) = 0;
    virtual void setFullscreenPresentation(WindowId, bool) {}
    virtual bool restore(WindowId id, bool minimized, bool rollback) = 0;
    virtual bool restored(WindowId id, bool minimized, bool rollback) = 0;
    virtual void forget(WindowId id) = 0;
    virtual void failure(const char* action) = 0;
    virtual void completed(const char*, std::uint64_t) {}
};

class WindowController {
public:
    explicit WindowController(WindowPort& port) : port_(port) {}
    bool automatic{};
    bool verticalFullscreen{};
    std::uint64_t generation{};
    void seed(WindowId id);
    void toggle(WindowId id, std::uint64_t now);
    void fuse(WindowId id, std::uint64_t now);
    void restore(WindowId id, std::uint64_t now);
    void restoreAll(std::uint64_t now);
    void restoreCrossScreen(std::uint64_t now);
    void restoreFullscreen(std::uint64_t now);
    void event(WindowId id, WindowEvent kind, std::uint64_t now);
    void fullscreenForegroundChanged(WindowId foreground, std::uint64_t now);
    void tick(std::uint64_t now);
    [[nodiscard]] bool pending() const;
    [[nodiscard]] bool manages(WindowId id) const noexcept { return operations_.contains(id); }
    [[nodiscard]] bool managesCrossScreen(WindowId id) const noexcept;
private:
    enum class Phase { Unmaximizing, Resizing, Fused, Minimized, Restoring, LeavingFullscreen, Failed };
    struct Operation {
        WindowView origin;
        WindowTarget target;
        Phase phase;
        std::uint64_t deadline;
        std::uint64_t retryAt{};
        bool retried{};
        bool rollback{};
        bool keepMinimized{};
        std::uint64_t started{};
        std::optional<WindowTarget> previousTarget;
        Rect fullscreenInsetWork;
        std::uint64_t unavailableUntil{};
    };
    void restoreMatching(std::uint64_t now, std::optional<WindowScope> scope);
    bool validTarget(const std::optional<WindowTarget>& target) const;
    std::optional<WindowTarget> detectFullscreen(WindowId id, const WindowView& view, const WindowTarget& fused);
    void finishFullscreen(WindowId id, Operation& op, const WindowView& view, bool restored);
    void begin(WindowId id, const WindowView& view, WindowTarget target, std::uint64_t now);
    void apply(WindowId id, Operation& op, std::uint64_t now);
    void requestResize(WindowId id, Operation& op, std::uint64_t now);
    void inspectOperation(WindowId id, const WindowView& view, std::uint64_t now, bool timer);
    void fullscreenUnavailable(WindowId id, std::uint64_t now);
    static bool needsVerification(const Operation& op);
    void requestRestore(WindowId id, Operation& op, const WindowView& view, std::uint64_t now, bool rollback);
    void dismiss(WindowId id);
    WindowPort& port_;
    std::unordered_map<WindowId, Operation> operations_;
    std::unordered_map<WindowId, std::uint64_t> handledZoom_;
    std::unordered_map<WindowId, WindowView> handledFullscreen_;
    std::unordered_set<WindowId> moving_;
};
} // namespace fusion
