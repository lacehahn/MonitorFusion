#pragma once

#include "core/geometry.h"
#include <algorithm>
#include <cmath>

namespace fusion::ui {

// 绘制和命中测试共用投影，物理像素坐标不会被界面缩放改写。
inline Rect project(Rect desktop, Rect monitor, Rect viewport) {
    if (!desktop.valid() || !monitor.valid() || !viewport.valid()) return {};
    const double scale = std::min(static_cast<double>(viewport.width()) / static_cast<double>(desktop.width()),
                                  static_cast<double>(viewport.height()) / static_cast<double>(desktop.height()));
    const double x = viewport.left + (static_cast<double>(viewport.width()) - static_cast<double>(desktop.width()) * scale) / 2;
    const double y = viewport.top + (static_cast<double>(viewport.height()) - static_cast<double>(desktop.height()) * scale) / 2;
    const auto px = [&](int edge) { return static_cast<int>(std::lround(x + (static_cast<double>(edge) - desktop.left) * scale)); };
    const auto py = [&](int edge) { return static_cast<int>(std::lround(y + (static_cast<double>(edge) - desktop.top) * scale)); };
    return {px(monitor.left), py(monitor.top), px(monitor.right), py(monitor.bottom)};
}

inline bool containsPoint(Rect rect, int x, int y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

} // namespace fusion::ui
