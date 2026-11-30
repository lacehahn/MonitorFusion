#pragma once

#include "core/group_model.h"

#include <span>
#include <string>

namespace fusion {

enum class WorkAreaFailure { None, InvalidMemberWorkArea, InternalReservedStrip, EmptyResult };

inline constexpr int monitorShareStep = 5;
inline constexpr int monitorShareMaximum = 50;

struct WorkAreaResult {
    Rect area{};
    WorkAreaFailure failure{WorkAreaFailure::None};
    std::string detail;
    [[nodiscard]] bool valid() const noexcept { return failure == WorkAreaFailure::None && area.valid(); }
};

// Applies only strips on the outside of the group's exact rectangular bounds.
// A strip on an internal seam is rejected because crossing it would cover a taskbar/appbar.
[[nodiscard]] WorkAreaResult computeGroupWorkArea(const GroupNode& group, const GroupModel& model);
[[nodiscard]] bool exceedsMonitorShare(Rect window, std::span<const Rect> monitors, int percent) noexcept;
[[nodiscard]] std::optional<Rect> releaseTaskbarStrip(Rect bounds, Rect work, Rect hiddenBar);

} // namespace fusion
