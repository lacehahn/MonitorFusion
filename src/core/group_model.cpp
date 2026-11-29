#include "core/group_model.h"

#include <algorithm>
#include <iterator>

namespace fusion {

void GroupModel::resetToSingletons() {
    groups.clear();
    for (const auto& monitor : monitors) {
        if (!monitor.bounds.valid() || hasMember(monitor.id)) continue;
        groups.push_back({"group-" + monitor.id, {monitor.id}, monitor.bounds,
                          monitor.workArea, true, {monitor.id, {}, true}});
    }
    ++generation;
}

const MonitorSnapshot* GroupModel::monitor(const MonitorId& id) const noexcept {
    const auto it = std::find_if(monitors.begin(), monitors.end(),
        [&](const auto& item) { return item.id == id; });
    return it == monitors.end() ? nullptr : &*it;
}

const GroupNode* GroupModel::group(const std::string& id) const noexcept {
    const auto it = std::find_if(groups.begin(), groups.end(),
        [&](const auto& item) { return item.id == id; });
    return it == groups.end() ? nullptr : &*it;
}

GroupNode* GroupModel::group(const std::string& id) noexcept {
    const auto it = std::find_if(groups.begin(), groups.end(),
        [&](const auto& item) { return item.id == id; });
    return it == groups.end() ? nullptr : &*it;
}

bool GroupModel::hasMember(const MonitorId& id) const noexcept {
    return std::any_of(groups.begin(), groups.end(), [&](const auto& group) {
        return std::find(group.members.begin(), group.members.end(), id) != group.members.end();
    });
}

bool isVerticalStack(const GroupNode& group, const GroupModel& model) noexcept {
    if (group.members.size() < 2 || !group.bounds.valid()) return false;
    // 有效合并组已验证无洞。每块屏都跨满组宽，才能保证只有上下接缝。
    return std::all_of(group.members.begin(), group.members.end(), [&](const auto& id) {
        const auto* monitor = model.monitor(id);
        return monitor && monitor->bounds.left == group.bounds.left && monitor->bounds.right == group.bounds.right;
    });
}

bool GroupModel::mergeGroups(const std::string& first, const std::string& second) {
    auto* a = group(first);
    auto* b = group(second);
    if (!a || !b || a == b || a->members.empty() || b->members.empty()) return false;
    const auto result = mergeRectangles(a->bounds, b->bounds);
    if (!result.bounds) return false;

    GroupNode merged;
    merged.id = "merge-" + std::to_string(generation + 1);
    merged.members = a->members;
    for (const auto& id : b->members)
        if (std::find(merged.members.begin(), merged.members.end(), id) != merged.members.end()) return false;
    merged.members.insert(merged.members.end(), b->members.begin(), b->members.end());
    merged.bounds = *result.bounds;
    merged.workArea = merged.bounds;
    merged.enabled = a->enabled && b->enabled;
    merged.tree.children = {a->tree, b->tree};
    merged.tree.children[0].enabled = a->enabled;
    merged.tree.children[1].enabled = b->enabled;
    merged.tree.enabled = merged.enabled;

    const auto firstId = first;
    const auto secondId = second;
    groups.erase(std::remove_if(groups.begin(), groups.end(), [&](const auto& item) {
        return item.id == firstId || item.id == secondId;
    }), groups.end());
    groups.push_back(std::move(merged));
    ++generation;
    return true;
}

namespace {
std::optional<std::string> applyTree(GroupModel& model, const MergeTree& tree) {
    if (tree.children.empty()) {
        const auto id = "group-" + tree.leaf;
        const auto* monitor = model.monitor(tree.leaf);
        if (tree.leaf.empty() || !monitor || !monitor->stableIdentity || !model.group(id)) return {};
        return id;
    }
    if (tree.children.size() != 2 || !tree.leaf.empty()) return {};
    const auto first = applyTree(model, tree.children[0]);
    const auto second = applyTree(model, tree.children[1]);
    if (!first || !second || !model.mergeGroups(*first, *second)) return {};
    auto& result = model.groups.back();
    result.enabled = tree.enabled;
    result.tree.enabled = tree.enabled;
    return result.id;
}
} // namespace

bool GroupModel::replay(const MergeTree& tree) {
    auto candidate = *this;
    if (!applyTree(candidate, tree)) return false;
    *this = std::move(candidate);
    return true;
}

bool GroupModel::splitGroup(const std::string& groupId, bool all) {
    const auto it = std::find_if(groups.begin(), groups.end(),
        [&](const auto& item) { return item.id == groupId; });
    if (it == groups.end() || it->members.size() <= 1) return false;
    GroupModel replacement;
    replacement.generation = generation;
    for (const auto& id : it->members) {
        const auto* monitorInfo = monitor(id);
        if (!monitorInfo) return false;
        auto item = *monitorInfo;
        item.stableIdentity = true; // 当前活动组拆分不依赖持久身份。
        replacement.monitors.push_back(std::move(item));
    }
    replacement.resetToSingletons();
    if (!all)
        for (const auto& child : it->tree.children)
            if (!replacement.replay(child)) return false;
    groups.erase(it);
    groups.insert(groups.end(), std::make_move_iterator(replacement.groups.begin()),
                  std::make_move_iterator(replacement.groups.end()));
    generation = replacement.generation;
    return true;
}

} // namespace fusion
