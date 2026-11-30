#include "core/work_area.h"

#include <algorithm>

namespace fusion {

bool exceedsMonitorShare(Rect window, std::span<const Rect> monitors, int percent) noexcept {
    if (percent == 0) return true;
    if (!window.valid() || monitors.size() < 2 || percent < 0 || percent > monitorShareMaximum) return false;
    const auto pixels = [](Rect rect) -> std::uint64_t {
        return rect.valid() ? static_cast<std::uint64_t>(rect.width()) * rect.height() : 0;
    };
    const auto total = pixels(window);
    // 先除再乘，保留严格大于的整像素边界，同时支持 int32 坐标的完整范围。
    const auto limit = (total / 100) * percent + (total % 100) * percent / 100;
    return std::all_of(monitors.begin(), monitors.end(), [&](Rect screen) {
        const Rect overlap{std::max(window.left, screen.left), std::max(window.top, screen.top),
                           std::min(window.right, screen.right), std::min(window.bottom, screen.bottom)};
        return pixels(overlap) > limit;
    });
}

std::optional<Rect> releaseTaskbarStrip(Rect bounds, Rect work, Rect hiddenBar) {
    if (!bounds.contains(work) || !bounds.contains(hiddenBar) || !canMerge(work, hiddenBar)) return {};
    if (enclosing(work, hiddenBar) != bounds) return {};
    return bounds;
}

WorkAreaResult computeGroupWorkArea(const GroupNode& group, const GroupModel& model) {
    if (!group.bounds.valid()) return {{}, WorkAreaFailure::EmptyResult, "group bounds are invalid"};
    std::int64_t leftInset = 0, topInset = 0, rightInset = 0, bottomInset = 0;
    for (const auto& id : group.members) {
        const auto* monitor = model.monitor(id);
        if (!monitor || !monitor->bounds.contains(monitor->workArea)) {
            return {{}, WorkAreaFailure::InvalidMemberWorkArea, "member work area is outside monitor bounds"};
        }
        const auto work = monitor->hiddenTaskbarWorkArea.value_or(monitor->workArea);
        if (!monitor->bounds.contains(work))
            return {{}, WorkAreaFailure::InvalidMemberWorkArea, "effective work area is outside monitor bounds"};
        const auto l = static_cast<std::int64_t>(work.left) - monitor->bounds.left;
        const auto t = static_cast<std::int64_t>(work.top) - monitor->bounds.top;
        const auto r = static_cast<std::int64_t>(monitor->bounds.right) - work.right;
        const auto b = static_cast<std::int64_t>(monitor->bounds.bottom) - work.bottom;
        if (l > 0 && monitor->bounds.left == group.bounds.left) leftInset = std::max(leftInset, l);
        else if (l > 0) return {{}, WorkAreaFailure::InternalReservedStrip, "left reserved strip is internal"};
        if (t > 0 && monitor->bounds.top == group.bounds.top) topInset = std::max(topInset, t);
        else if (t > 0) return {{}, WorkAreaFailure::InternalReservedStrip, "top reserved strip is internal"};
        if (r > 0 && monitor->bounds.right == group.bounds.right) rightInset = std::max(rightInset, r);
        else if (r > 0) return {{}, WorkAreaFailure::InternalReservedStrip, "right reserved strip is internal"};
        if (b > 0 && monitor->bounds.bottom == group.bounds.bottom) bottomInset = std::max(bottomInset, b);
        else if (b > 0) return {{}, WorkAreaFailure::InternalReservedStrip, "bottom reserved strip is internal"};
    }
    const auto left = static_cast<std::int64_t>(group.bounds.left) + leftInset;
    const auto top = static_cast<std::int64_t>(group.bounds.top) + topInset;
    const auto right = static_cast<std::int64_t>(group.bounds.right) - rightInset;
    const auto bottom = static_cast<std::int64_t>(group.bounds.bottom) - bottomInset;
    if (right <= left || bottom <= top) return {{}, WorkAreaFailure::EmptyResult, "group work area is empty"};
    return {{static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
             static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom)},
            WorkAreaFailure::None, {}};
}

} // namespace fusion
