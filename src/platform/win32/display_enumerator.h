#pragma once

#include "core/group_model.h"

#include <string>
#include <vector>

namespace fusion::win32 {

struct DisplaySnapshot {
    GroupModel model;
    std::vector<std::string> diagnostics;
    bool reliable{};
};

[[nodiscard]] DisplaySnapshot enumerateDisplays();

} // namespace fusion::win32
