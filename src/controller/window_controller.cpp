#include "controller/window_controller.h"

#include <algorithm>

namespace fusion {
namespace {
constexpr std::uint64_t limit = 1500;
constexpr std::uint64_t settle = 350;
}

void WindowController::dismiss(WindowId id) {
    if (operations_.erase(id)) port_.forget(id);
}

void WindowController::seed(WindowId id) {
    if (const auto view = port_.inspect(id); view && view->zoomed)
        handledZoom_[id] = view->identity;
}

void WindowController::toggle(WindowId id, std::uint64_t now) {
    if (managesCrossScreen(id)) { restore(id, now); return; }
    fuse(id, now);
}

void WindowController::fuse(WindowId id, std::uint64_t now) {
    const auto view = port_.inspect(id);
    if (!view || view->minimized) return;
    const auto target = port_.target(id);
    if (!validTarget(target)) return;
    if (const auto found = operations_.find(id); found != operations_.end()) {
        auto& op = found->second;
        if (op.target.scope != WindowScope::SingleScreen || op.phase != Phase::Fused ||
            op.origin.identity != view->identity || view->zoomed) return;
        // 由单屏扩大到合并组时保留第一次最大化前的还原位置。
        op.target = *target;
        op.started = now;
        apply(id, op, now);
    } else begin(id, *view, *target, now);
}

bool WindowController::validTarget(const std::optional<WindowTarget>& target) const {
    return target && target->generation == generation && target->work.valid();
}

bool WindowController::managesCrossScreen(WindowId id) const noexcept {
    const auto found = operations_.find(id);
    return found != operations_.end() && found->second.target.scope == WindowScope::CrossScreen;
}

void WindowController::begin(WindowId id, const WindowView& view, WindowTarget target, std::uint64_t now) {
    if (!port_.capture(id)) { port_.failure("capture"); return; }
    auto& op = operations_.emplace(id, Operation{view, target, Phase::Unmaximizing, now + limit}).first->second;
    op.started = now;
    if (!view.zoomed) apply(id, op, now);
    else if (!port_.unmaximize(id)) {
        port_.failure("unmaximize");
        dismiss(id);
    }
}

void WindowController::requestRestore(WindowId id, Operation& op, const WindowView& view,
                                      std::uint64_t now, bool rollback) {
    op.phase = Phase::Restoring;
    op.deadline = now + limit;
    op.started = now;
    op.keepMinimized = view.minimized;
    op.rollback = rollback;
    if (!port_.restore(id, op.keepMinimized, rollback)) {
        op.phase = Phase::Failed;
        port_.failure("restore request");
    }
}

void WindowController::apply(WindowId id, Operation& op, std::uint64_t now) {
    op.phase = Phase::Resizing;
    op.deadline = now + limit;
    op.retryAt = now + settle;
    op.retried = false;
    if (!port_.resize(id, op.target.work)) {
        port_.failure("resize request");
        if (const auto view = port_.inspect(id); view && view->identity == op.origin.identity)
            requestRestore(id, op, *view, now, true);
        else dismiss(id);
    }
}

void WindowController::restore(WindowId id, std::uint64_t now) {
    const auto found = operations_.find(id);
    if (found == operations_.end()) return;
    const auto view = port_.inspect(id);
    if (!view || view->identity != found->second.origin.identity) { dismiss(id); return; }
    const auto& op = found->second;
    if (op.target.scope == WindowScope::Fullscreen && !view->minimized &&
        (!view->borderless || view->zoomed || (op.phase == Phase::Fused && view->visible != op.target.work))) {
        dismiss(id);
        return;
    }
    requestRestore(id, found->second, *view, now, false);
}

void WindowController::restoreAll(std::uint64_t now) {
    restoreMatching(now, std::nullopt);
}

void WindowController::restoreCrossScreen(std::uint64_t now) {
    restoreMatching(now, WindowScope::CrossScreen);
}

void WindowController::restoreFullscreen(std::uint64_t now) {
    restoreMatching(now, WindowScope::Fullscreen);
}

void WindowController::restoreMatching(std::uint64_t now, std::optional<WindowScope> scope) {
    std::vector<WindowId> ids;
    for (const auto& [id, op] : operations_)
        if (!scope || op.target.scope == *scope) ids.push_back(id);
    for (auto id : ids) restore(id, now);
}

void WindowController::inspectOperation(WindowId id, const WindowView& view, std::uint64_t now, bool timer) {
    auto& op = operations_.at(id);
    if (view.identity != op.origin.identity) { dismiss(id); return; }
    const bool fullscreen = op.target.scope == WindowScope::Fullscreen;
    if (fullscreen && !view.minimized && (!view.borderless || view.zoomed ||
        (op.phase == Phase::Fused && view.visible != op.target.work))) {
        // 退出全屏时应用负责恢复自己的窗口位置和样式。
        if (view.zoomed) handledZoom_[id] = view.identity;
        if (view.visible != op.origin.visible || !view.borderless) handledFullscreen_.erase(id);
        dismiss(id);
        return;
    }
    if (op.target.generation != generation && op.phase != Phase::Restoring && op.phase != Phase::Failed) {
        requestRestore(id, op, view, now, false);
        return;
    }
    switch (op.phase) {
    case Phase::Unmaximizing:
        if (view.minimized) op.phase = Phase::Minimized;
        else if (!view.zoomed) apply(id, op, now);
        else if (now >= op.deadline) {
            port_.failure("unmaximize timeout");
            requestRestore(id, op, view, now, true);
        }
        break;
    case Phase::Resizing:
        if (view.minimized) op.phase = Phase::Minimized;
        else if (view.zoomed) requestRestore(id, op, view, now, false);
        else if (view.visible == op.target.work) {
            op.phase = Phase::Fused;
            port_.completed(fullscreen ? "fullscreen rectangle verified" :
                            op.target.scope == WindowScope::CrossScreen ? "fused rectangle verified" :
                            "single screen rectangle verified", now - op.started);
        }
        else if (now >= op.deadline) {
            port_.failure("resize timeout");
            requestRestore(id, op, view, now, true);
        } else if (timer && now >= op.retryAt && !op.retried) {
            op.retried = true;
            if (!port_.resize(id, op.target.work)) requestRestore(id, op, view, now, true);
        }
        break;
    case Phase::Fused:
        if (view.minimized) op.phase = Phase::Minimized;
        else if (view.zoomed) requestRestore(id, op, view, now, false);
        break;
    case Phase::Minimized:
        if (!view.minimized) {
            op.started = now;
            if (view.zoomed) {
                op.phase = Phase::Unmaximizing;
                op.deadline = now + limit;
                if (!port_.unmaximize(id)) requestRestore(id, op, view, now, false);
            } else if (view.visible == op.target.work) op.phase = Phase::Fused;
            else apply(id, op, now);
        }
        break;
    case Phase::Restoring:
        if (port_.restored(id, op.keepMinimized, op.rollback)) {
            if (view.zoomed) handledZoom_[id] = view.identity;
            else handledZoom_.erase(id);
            port_.completed(op.rollback ? "rollback verified" : "restoration verified", now - op.started);
            dismiss(id);
        } else if (now >= op.deadline) {
            op.phase = Phase::Failed;
            port_.failure("restore timeout");
        }
        break;
    case Phase::Failed:
        break;
    }
}

void WindowController::event(WindowId id, WindowEvent kind, std::uint64_t now) {
    if (kind == WindowEvent::Destroyed) {
        dismiss(id);
        handledZoom_.erase(id);
        handledFullscreen_.erase(id);
        moving_.erase(id);
        return;
    }
    if (kind == WindowEvent::MoveStart) {
        if (!port_.inspect(id)) return;
        moving_.insert(id);
        dismiss(id);
        return;
    }
    if (kind == WindowEvent::MoveEnd) moving_.erase(id);
    const auto view = port_.inspect(id);
    if (!view) {
        if (const auto found = operations_.find(id); found != operations_.end() &&
            found->second.target.scope == WindowScope::Fullscreen) dismiss(id);
        handledFullscreen_.erase(id);
        return;
    }
    if (operations_.contains(id)) {
        inspectOperation(id, *view, now, false);
        return;
    }
    const auto previousFullscreen = handledFullscreen_.find(id);
    const bool repeatedFullscreen = previousFullscreen != handledFullscreen_.end() &&
        previousFullscreen->second.identity == view->identity &&
        (view->minimized || (view->borderless && previousFullscreen->second.visible == view->visible));
    if (!repeatedFullscreen) handledFullscreen_.erase(id);
    if (!view->zoomed) {
        if (!view->minimized) handledZoom_.erase(id);
        if (verticalFullscreen && view->borderless && !view->minimized && !repeatedFullscreen && !moving_.contains(id)) {
            const auto target = port_.fullscreenTarget(id, *view);
            if (validTarget(target) && target->verticallyStacked && target->work.height() > target->work.width() &&
                target->work != view->visible) {
                handledFullscreen_[id] = *view;
                begin(id, *view, *target, now);
            }
        }
        return;
    }
    if (view->minimized) return;
    const auto previous = handledZoom_.find(id);
    if (previous != handledZoom_.end() && previous->second == view->identity) return;
    handledZoom_[id] = view->identity;
    if (moving_.contains(id)) return;
    auto target = automatic ? port_.target(id) : std::nullopt;
    if (!validTarget(target)) target = port_.singleScreenTarget(id);
    if (validTarget(target) && !(target->scope == WindowScope::SingleScreen && view->visible == target->work))
        begin(id, *view, *target, now);
}

void WindowController::tick(std::uint64_t now) {
    std::vector<WindowId> ids;
    for (const auto& [id, op] : operations_)
        if (op.phase == Phase::Unmaximizing || op.phase == Phase::Resizing || op.phase == Phase::Restoring)
            ids.push_back(id);
    for (auto id : ids) {
        if (const auto view = port_.inspect(id)) inspectOperation(id, *view, now, true);
        else dismiss(id);
    }
}

bool WindowController::pending() const {
    return std::any_of(operations_.begin(), operations_.end(), [](const auto& entry) {
        const auto phase = entry.second.phase;
        return phase == Phase::Unmaximizing || phase == Phase::Resizing || phase == Phase::Restoring;
    });
}
} // namespace fusion
