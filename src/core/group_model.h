#pragma once

#include "core/geometry.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace fusion {

using MonitorId = std::string;

struct MonitorSnapshot {
    MonitorId id;
    std::string label;
    Rect bounds;
    Rect workArea;
    bool primary{false};
    bool internalHint{false};
    unsigned dpi{0};
    unsigned rotation{0};
    unsigned refreshNumerator{0};
    unsigned refreshDenominator{0};
    bool stableIdentity{true};
    std::optional<Rect> hiddenTaskbarWorkArea{};
};

struct MergeTree {
    MonitorId leaf;
    std::vector<MergeTree> children;
    bool enabled{true};
};

struct GroupNode {
    std::string id;
    std::vector<MonitorId> members;
    Rect bounds;
    Rect workArea;
    bool enabled{true};
    MergeTree tree;
};

struct GroupModel {
    std::uint64_t generation{1};
    std::vector<MonitorSnapshot> monitors;
    std::vector<GroupNode> groups;

    void resetToSingletons();
    [[nodiscard]] const MonitorSnapshot* monitor(const MonitorId& id) const noexcept;
    [[nodiscard]] const GroupNode* group(const std::string& id) const noexcept;
    [[nodiscard]] GroupNode* group(const std::string& id) noexcept;
    [[nodiscard]] bool hasMember(const MonitorId& id) const noexcept;
    [[nodiscard]] bool mergeGroups(const std::string& first, const std::string& second);
    [[nodiscard]] bool splitGroup(const std::string& groupId, bool all = false);
    [[nodiscard]] bool replay(const MergeTree& tree);
};

[[nodiscard]] bool isVerticalStack(const GroupNode& group, const GroupModel& model) noexcept;

} // namespace fusion
