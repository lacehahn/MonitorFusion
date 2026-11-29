#pragma once

#include "core/group_model.h"

#include <string>

namespace fusion {

enum class WorkAreaFailure { None, InvalidMemberWorkArea, InternalReservedStrip, EmptyResult };

struct WorkAreaResult {
    Rect area{};
    WorkAreaFailure failure{WorkAreaFailure::None};
    std::string detail;
    [[nodiscard]] bool valid() const noexcept { return failure == WorkAreaFailure::None && area.valid(); }
};

// Applies only strips on the outside of the group's exact rectangular bounds.
// A strip on an internal seam is rejected because crossing it would cover a taskbar/appbar.
[[nodiscard]] WorkAreaResult computeGroupWorkArea(const GroupNode& group, const GroupModel& model);
[[nodiscard]] std::optional<Rect> releaseTaskbarStrip(Rect bounds, Rect work, Rect hiddenBar);

} // namespace fusion
