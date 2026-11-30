#pragma once

#include "core/group_model.h"

#include <filesystem>

namespace fusion {

struct Profile {
    bool enabled{true};
    bool automatic{};
    bool automaticMaximize{true};
    int minimumMaximizeShare{};
    bool verticalFullscreen{};
    int minimumFullscreenShare{};
    std::vector<MonitorId> hiddenNativeTaskbars;
    unsigned fuseKey{'M'};
    unsigned restoreKey{'R'};
    std::vector<std::string> deny;
    std::vector<std::string> allow;
    std::vector<MergeTree> groups;

    [[nodiscard]] bool allowsAutomaticMaximize() const noexcept {
        return enabled && automatic && automaticMaximize;
    }
};

enum class ProfileStatus { Ok, Missing, Corrupt, Unsupported, IoError };
struct ProfileLoad {
    Profile profile;
    ProfileStatus status{ProfileStatus::Missing};
};

[[nodiscard]] std::filesystem::path profilePath();
[[nodiscard]] ProfileLoad loadProfile(const std::filesystem::path& path);
[[nodiscard]] bool saveProfile(const std::filesystem::path& path, const Profile& profile);

} // namespace fusion
