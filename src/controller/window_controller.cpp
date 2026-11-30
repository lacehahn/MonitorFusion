#include "controller/window_controller.h"
#include "core/work_area.h"

#include <algorithm>

namespace fusion {
namespace {
constexpr std::uint64_t limit = 1500;
constexpr std::uint64_t settle = 350;
constexpr std::uint64_t fullscreenExitSettle = 150;
constexpr std::uint64_t fullscreenResetSettle = 24;
constexpr std::uint64_t fullscreenReappearLimit = 300;
constexpr std::uint64_t fullscreenRecoveryInterval = 2000;
constexpr unsigned fullscreenRecoveryLimit = 3;
}

void WindowController::dismiss(WindowId id) {
    if (operations_.erase(id)) port_.forget(id);
}

void WindowController::seed(WindowId id) {
    if (const auto view = port_.inspect(id); view && view->zoomed)
        handledZoom_[id] = view->identity;
}

void WindowController::observeWindowSource(WindowId id) {
    if (!verticalFullscreen && (!automatic || !minimumMaximizeShare)) return;
    if (const auto view = port_.inspect(id)) rememberWindowSource(id, *view);
}

void WindowController::rememberWindowSource(WindowId id, const WindowView& view) {
    const bool observeMaximize = automatic && minimumMaximizeShare > 0 && !view.zoomed;
    if ((!verticalFullscreen && !observeMaximize) || view.borderless || view.minimized || !view.visible.valid() ||
        !port_.isForegroundWindow(id)) return;
    const WindowSource source{id, view, generation};
    if (verticalFullscreen) fullscreenSource_ = source;
    if (observeMaximize) maximizeSource_ = source;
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

void WindowController::tryFullscreen(WindowId id, const WindowView& view, std::uint64_t now, Operation* existing) {
    if (!verticalFullscreen || !view.borderless || view.zoomed || view.minimized || moving_.contains(id)) return;
    const auto previous = handledFullscreen_.find(id);
    if (previous != handledFullscreen_.end()) {
        if (previous->second.identity == view.identity && previous->second.visible == view.visible) return;
        handledFullscreen_.erase(previous);
    }
    const bool observed = fullscreenSource_ && fullscreenSource_->id == id &&
        fullscreenSource_->view.identity == view.identity && fullscreenSource_->generation == generation;
    if (!observed && (!existing || existing->target.scope != WindowScope::CrossScreen)) return;
    auto target = port_.fullscreenTarget(id, view);
    if (!validTarget(target) || !target->verticallyStacked) return;
    if (existing && existing->target.scope == WindowScope::CrossScreen && target->work != existing->target.work) return;
    handledFullscreen_[id] = view;
    // 原生全屏已把窗口缩回单屏。用切换前最后一次看到的窗口矩形计算占比。
    const auto from = observed ? fullscreenSource_->view.visible : existing->target.work;
    if (observed) fullscreenSource_.reset();
    if (minimumFullscreenShare > 0 &&
        (!target->monitorBounds || !exceedsMonitorShare(from, *target->monitorBounds, minimumFullscreenShare))) return;
    if (!port_.capture(id, existing != nullptr, WindowScope::Fullscreen)) { port_.failure("capture fullscreen"); return; }
    const auto inset = target->work;
    target->work = target->fullscreenWork.value_or(target->work);
    if (existing) existing->previousTarget = existing->target;
    else existing = &operations_.emplace(id, Operation{view, *target, Phase::Resizing, now + limit}).first->second;
    existing->fullscreenInsetWork = inset;
    existing->fullscreenRecoveries = 0;
    existing->nativeFullscreenEnded = false;
    existing->recoveringFullscreenBounds = false;
    existing->origin = view;
    existing->target = *target;
    existing->started = now;
    apply(id, *existing, now);
}

void WindowController::finishFullscreen(WindowId id, Operation& op, const WindowView& view, bool restored) {
    port_.setFullscreenPresentation(id, false);
    if (!validTarget(op.previousTarget) || view.zoomed || (!restored && view.borderless &&
        view.visible != op.previousTarget->work && view.visible != op.origin.visible)) {
        dismiss(id);
        return;
    }
    port_.resumePreviousPlacement(id);
    op.target = *op.previousTarget;
    op.previousTarget.reset();
    op.phase = view.minimized ? Phase::Minimized : Phase::Fused;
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
    if (op.target.scope == WindowScope::Fullscreen) port_.setFullscreenPresentation(id, false);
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
    requestResize(id, op, now);
}

void WindowController::requestResize(WindowId id, Operation& op, std::uint64_t now) {
    if (port_.resize(id, op.target.work, op.target.scope)) return;
    const auto view = port_.inspect(id);
    if (!view && op.target.scope == WindowScope::Fullscreen) { fullscreenUnavailable(id, now); return; }
    if (!view || view->identity != op.origin.identity) { dismiss(id); return; }
    if (op.target.scope == WindowScope::Fullscreen && !view->minimized && (!view->borderless || view->zoomed)) {
        inspectOperation(id, *view, now, false);
        return;
    }
    port_.failure("resize request");
    requestRestore(id, op, *view, now, true);
}

void WindowController::restore(WindowId id, std::uint64_t now) {
    const auto found = operations_.find(id);
    if (found == operations_.end()) return;
    if (found->second.phase == Phase::LeavingFullscreen) return;
    const auto view = port_.inspect(id);
    if (!view || view->identity != found->second.origin.identity) { dismiss(id); return; }
    auto& op = found->second;
    if (op.target.scope == WindowScope::Fullscreen && !view->minimized &&
        (!view->borderless || view->zoomed || (op.phase == Phase::Fused && view->visible != op.target.work))) {
        finishFullscreen(id, op, *view, false);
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
    for (auto& [id, op] : operations_) {
        if (op.previousTarget && (!scope || op.previousTarget->scope == *scope)) op.previousTarget.reset();
        if (!scope || op.target.scope == *scope) ids.push_back(id);
    }
    for (auto id : ids) restore(id, now);
}

bool WindowController::matchesNativeFullscreen(WindowId id, const Operation& op, const WindowView& view) {
    if (!verticalFullscreen || op.nativeFullscreenEnded || view.minimized || view.zoomed || !view.borderless ||
        op.target.generation != generation) return false;
    const auto native = port_.fullscreenTarget(id, view);
    return validTarget(native) && native->verticallyStacked && native->work == op.fullscreenInsetWork;
}

bool WindowController::recoverFullscreenBounds(WindowId id, Operation& op, std::uint64_t now) {
    if (!op.fullscreenRecoveries || now - op.fullscreenRecoveryStart >= fullscreenRecoveryInterval) {
        op.fullscreenRecoveryStart = now;
        op.fullscreenRecoveries = 0;
    }
    if (op.fullscreenRecoveries >= fullscreenRecoveryLimit) return false;
    ++op.fullscreenRecoveries;
    // 点击播放器控件时，浏览器可能把仍处于全屏的窗口重置为单屏。
    op.recoveringFullscreenBounds = true;
    apply(id, op, now);
    return true;
}

void WindowController::inspectOperation(WindowId id, const WindowView& view, std::uint64_t now, bool timer) {
    auto& op = operations_.at(id);
    if (view.identity != op.origin.identity) { dismiss(id); return; }
    op.unavailableUntil = 0;
    const bool fullscreen = op.target.scope == WindowScope::Fullscreen;
    if (!view.minimized && !view.borderless) handledFullscreen_.erase(id);
    if (op.phase == Phase::LeavingFullscreen) {
        if (!op.nativeFullscreenEnded && !view.minimized && (!view.borderless || view.zoomed)) {
            op.nativeFullscreenEnded = true;
            if (op.fastFullscreenRecovery) {
                op.fastFullscreenRecovery = false;
                op.deadline = now + fullscreenExitSettle;
            }
        }
        if (now < op.deadline) return;
        if (!op.nativeFullscreenEnded && !view.minimized && !view.zoomed && view.borderless && view.visible == op.target.work &&
            op.target.generation == generation) {
            op.phase = Phase::Fused;
            return;
        }
        if (matchesNativeFullscreen(id, op, view) && recoverFullscreenBounds(id, op, now)) return;
        if (op.nativeFullscreenEnded && !view.minimized && view.borderless) handledFullscreen_[id] = view;
        port_.completed("fullscreen exit settled", now - op.started);
        finishFullscreen(id, op, view, false);
        return;
    }
    if (fullscreen && !view.minimized && (!view.borderless || view.zoomed ||
        (op.phase == Phase::Fused && view.visible != op.target.work))) {
        // 浏览器退出全屏分多步恢复样式和位置。先停止重试，等它完成后再撤销我们自己的置顶。
        if (view.zoomed) handledZoom_[id] = view.identity;
        if (view.visible != op.origin.visible || !view.borderless) handledFullscreen_.erase(id);
        op.nativeFullscreenEnded = !view.borderless || view.zoomed;
        // 仍铺满单屏的无边框窗口只需短时间复核。真正退出时仍等待浏览器恢复样式。
        op.fastFullscreenRecovery = matchesNativeFullscreen(id, op, view);
        op.phase = Phase::LeavingFullscreen;
        op.started = now;
        op.deadline = now + (op.fastFullscreenRecovery ? fullscreenResetSettle : fullscreenExitSettle);
        // Chrome 可能在鼠标松开前就缩回单屏，导致播放器在同一次点击中重排控件。
        if (op.fastFullscreenRecovery && port_.fullscreenPointerInteraction(id, op.target.work))
            recoverFullscreenBounds(id, op, now);
        return;
    }
    if (op.target.generation != generation && op.phase != Phase::Restoring && op.phase != Phase::Failed) {
        requestRestore(id, op, view, now, false);
        return;
    }
    if (op.target.scope == WindowScope::CrossScreen &&
        (op.phase == Phase::Unmaximizing || op.phase == Phase::Resizing) && view.borderless &&
        !view.zoomed && !view.minimized && view.visible != op.target.work && port_.fullscreenTarget(id, view)) {
        // 没有验证完成的跨屏最大化不能接管应用刚进入的原生全屏。
        handledFullscreen_[id] = view;
        if (fullscreenSource_ && fullscreenSource_->id == id) fullscreenSource_.reset();
        dismiss(id);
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
            if (fullscreen && op.target.fullscreenWork == op.target.work) port_.setFullscreenPresentation(id, true);
            port_.completed(op.recoveringFullscreenBounds ? "fullscreen recovery verified" :
                            fullscreen ? "fullscreen rectangle verified" :
                            op.target.scope == WindowScope::CrossScreen ? "fused rectangle verified" :
                            "single screen rectangle verified", now - op.started);
            op.recoveringFullscreenBounds = false;
        }
        else if (now >= op.deadline) {
            port_.failure("resize timeout");
            requestRestore(id, op, view, now, true);
        } else if (timer && now >= op.retryAt && !op.retried) {
            op.retried = true;
            requestResize(id, op, now);
        }
        break;
    case Phase::Fused:
        if (view.minimized) {
            op.phase = Phase::Minimized;
            if (fullscreen) port_.setFullscreenPresentation(id, false);
        }
        else if (view.zoomed) requestRestore(id, op, view, now, false);
        else if (!fullscreen && view.visible != op.target.work) tryFullscreen(id, view, now, &op);
        break;
    case Phase::Minimized:
        if (!view.minimized) {
            op.started = now;
            if (view.zoomed) {
                op.phase = Phase::Unmaximizing;
                op.deadline = now + limit;
                if (!port_.unmaximize(id)) requestRestore(id, op, view, now, false);
            } else if (view.visible == op.target.work) {
                op.phase = Phase::Fused;
                if (fullscreen && op.target.fullscreenWork == op.target.work) port_.setFullscreenPresentation(id, true);
            }
            else apply(id, op, now);
        }
        break;
    case Phase::Restoring:
        if (port_.restored(id, op.keepMinimized, op.rollback)) {
            if (view.zoomed) handledZoom_[id] = view.identity;
            else handledZoom_.erase(id);
            port_.completed(op.rollback ? "rollback verified" : "restoration verified", now - op.started);
            if (fullscreen) finishFullscreen(id, op, view, true);
            else dismiss(id);
        } else if (now >= op.deadline) {
            op.phase = Phase::Failed;
            port_.failure("restore timeout");
        }
        break;
    case Phase::LeavingFullscreen: case Phase::Failed:
        break;
    }
}

void WindowController::fullscreenUnavailable(WindowId id, std::uint64_t now) {
    auto& op = operations_.at(id);
    if (!op.unavailableUntil) op.unavailableUntil = now + fullscreenReappearLimit;
    else if (now >= op.unavailableUntil) dismiss(id);
}

void WindowController::fullscreenForegroundChanged(WindowId foreground, std::uint64_t now, std::optional<Rect> bounds) {
    // 只有前台窗口占用同一片区域时才需要让出任务栏。其他显示器上的窗口不影响正在全屏的组。
    std::vector<WindowId> candidates;
    for (const auto& [id, op] : operations_) {
        if (op.target.scope == WindowScope::Fullscreen && op.target.fullscreenWork && !op.unavailableUntil &&
            op.target.generation == generation &&
            (op.phase == Phase::Fused || op.phase == Phase::Resizing || op.phase == Phase::Minimized))
            candidates.push_back(id);
    }
    for (const auto id : candidates) {
        auto& op = operations_.at(id);
        const auto full = *op.target.fullscreenWork;
        const bool separate = bounds && bounds->valid() && (bounds->right <= full.left || bounds->left >= full.right ||
                              bounds->bottom <= full.top || bounds->top >= full.bottom);
        const auto next = id == foreground || separate ? full : op.fullscreenInsetWork;
        if (next == op.target.work) continue;
        const auto view = port_.inspect(id);
        if (!view || view->identity != op.origin.identity || (!view->minimized && (view->zoomed || !view->borderless)))
            continue;
        port_.setFullscreenPresentation(id, false);
        op.target.work = next;
        op.started = now;
        if (view->minimized) op.phase = Phase::Minimized;
        else apply(id, op, now);
    }
}

void WindowController::event(WindowId id, WindowEvent kind, std::uint64_t now) {
    if (kind == WindowEvent::Destroyed) {
        dismiss(id);
        handledZoom_.erase(id);
        handledFullscreen_.erase(id);
        if (fullscreenSource_ && fullscreenSource_->id == id) fullscreenSource_.reset();
        if (maximizeSource_ && maximizeSource_->id == id) maximizeSource_.reset();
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
            found->second.target.scope == WindowScope::Fullscreen) {
            fullscreenUnavailable(id, now);
            return;
        }
        handledFullscreen_.erase(id);
        return;
    }
    rememberWindowSource(id, *view);
    if (!view->minimized && !view->borderless) handledFullscreen_.erase(id);
    if (operations_.contains(id)) {
        inspectOperation(id, *view, now, false);
        return;
    }
    if (!view->zoomed) {
        if (!view->minimized) handledZoom_.erase(id);
        tryFullscreen(id, *view, now);
        return;
    }
    if (view->minimized) return;
    const auto previous = handledZoom_.find(id);
    if (previous != handledZoom_.end() && previous->second == view->identity) return;
    handledZoom_[id] = view->identity;
    if (moving_.contains(id)) return;
    auto target = automatic ? port_.target(id) : std::nullopt;
    if (validTarget(target) && minimumMaximizeShare > 0) {
        const bool observed = maximizeSource_ && maximizeSource_->id == id &&
            maximizeSource_->view.identity == view->identity && maximizeSource_->generation == generation;
        if (!observed || !target->monitorBounds ||
            !exceedsMonitorShare(maximizeSource_->view.visible, *target->monitorBounds, minimumMaximizeShare))
            target.reset();
    }
    if (maximizeSource_ && maximizeSource_->id == id) maximizeSource_.reset();
    if (!validTarget(target)) target = port_.singleScreenTarget(id);
    if (validTarget(target) && !(target->scope == WindowScope::SingleScreen && view->visible == target->work))
        begin(id, *view, *target, now);
}

bool WindowController::needsVerification(const Operation& op) {
    return op.unavailableUntil || op.phase == Phase::Unmaximizing || op.phase == Phase::Resizing ||
        op.phase == Phase::Restoring || op.phase == Phase::LeavingFullscreen;
}

void WindowController::tick(std::uint64_t now) {
    std::vector<WindowId> ids;
    for (const auto& [id, op] : operations_)
        if (needsVerification(op)) ids.push_back(id);
    for (auto id : ids) {
        if (const auto view = port_.inspect(id)) inspectOperation(id, *view, now, true);
        else if (operations_.at(id).target.scope == WindowScope::Fullscreen) fullscreenUnavailable(id, now);
        else dismiss(id);
    }
}

bool WindowController::pending() const {
    return std::any_of(operations_.begin(), operations_.end(), [](const auto& entry) {
        return needsVerification(entry.second);
    });
}

bool WindowController::tracksFullscreen(WindowId id) const noexcept {
    const auto found = operations_.find(id);
    return found != operations_.end() && found->second.target.scope == WindowScope::Fullscreen;
}

bool WindowController::fastFullscreenCheck() const {
    return std::any_of(operations_.begin(), operations_.end(), [](const auto& entry) {
        const auto& op = entry.second;
        return op.phase == Phase::LeavingFullscreen && op.fastFullscreenRecovery && !op.unavailableUntil;
    });
}
} // namespace fusion
