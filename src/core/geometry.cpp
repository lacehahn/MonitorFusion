#include "core/geometry.h"

#include <algorithm>
#include <limits>

namespace fusion {

bool Rect::valid() const noexcept { return right > left && bottom > top; }
std::int64_t Rect::width() const noexcept { return static_cast<std::int64_t>(right) - left; }
std::int64_t Rect::height() const noexcept { return static_cast<std::int64_t>(bottom) - top; }
std::int64_t Rect::area() const noexcept {
    if (!valid()) return 0;
    const auto w = width();
    const auto h = height();
    if (w > std::numeric_limits<std::int64_t>::max() / h) {
        return std::numeric_limits<std::int64_t>::max();
    }
    return w * h;
}

bool Rect::contains(Rect other) const noexcept {
    return valid() && other.valid() && left <= other.left && top <= other.top &&
        right >= other.right && bottom >= other.bottom;
}

bool canMerge(const Rect& a, const Rect& b) noexcept {
    if (!a.valid() || !b.valid()) return false;
    const bool horizontal = a.top == b.top && a.bottom == b.bottom &&
        (a.right == b.left || b.right == a.left);
    const bool vertical = a.left == b.left && a.right == b.right &&
        (a.bottom == b.top || b.bottom == a.top);
    return horizontal || vertical;
}

Rect enclosing(const Rect& a, const Rect& b) noexcept {
    return {std::min(a.left, b.left), std::min(a.top, b.top),
            std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

MergeResult mergeRectangles(const Rect& a, const Rect& b) noexcept {
    if (!a.valid() || !b.valid()) return {std::nullopt, MergeFailure::InvalidRectangle};
    if (!canMerge(a, b)) return {std::nullopt, MergeFailure::NotCompleteSharedEdge};
    return {enclosing(a, b), MergeFailure::None};
}

} // namespace fusion
