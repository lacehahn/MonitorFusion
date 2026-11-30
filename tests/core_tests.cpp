#include "core/geometry.h"
#include "core/group_model.h"
#include "core/work_area.h"
#include "ui/topology_view.h"

#include <cstdlib>
#include <iostream>

using fusion::Rect;

static void expect(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

static void geometryTests() {
    expect(fusion::canMerge({0, 0, 1920, 1080}, {1920, 0, 3440, 1080}), "horizontal shared edge");
    expect(fusion::canMerge({0, -1080, 1920, 0}, {0, 0, 1920, 1200}), "vertical shared edge");
    expect(fusion::canMerge({-1920, 0, 0, 1080}, {0, 0, 1080, 1080}), "negative coordinate");
    expect(fusion::canMerge({0, 0, 1080, 1920}, {0, -1080, 1080, 0}), "portrait and landscape match width");
    expect(!fusion::canMerge({0, 0, 1920, 1080}, {1920, 0, 3440, 1079}), "different height");
    expect(!fusion::canMerge({0, 0, 1920, 1080}, {1920, 1, 3440, 1081}), "misaligned edge");
    expect(!fusion::canMerge({0, 0, 1920, 1080}, {1921, 0, 3441, 1080}), "one pixel gap");
    expect(!fusion::canMerge({0, 0, 1920, 1080}, {1919, 0, 3439, 1080}), "overlap");
    expect(!fusion::canMerge({0, 0, 1920, 1080}, {1920, 1080, 3440, 2160}), "corner only");
    expect(!fusion::canMerge({0, 0, 0, 1080}, {0, 0, 100, 100}), "zero area");
    const auto merged = fusion::mergeRectangles({0, 0, 1920, 1080}, {1920, 0, 3440, 1080});
    expect(merged.bounds && *merged.bounds == Rect{0, 0, 3440, 1080}, "merged bounds");
    expect(Rect{INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}.area() > 0, "wide int64 area");
    const auto swapped = fusion::mergeRectangles({1920, 0, 3440, 1080}, {0, 0, 1920, 1080});
    expect(swapped.bounds == merged.bounds, "merge is commutative");
}

static void groupTests() {
    fusion::GroupModel model;
    model.monitors = {
        {"a", "A", {0, 0, 100, 100}, {0, 0, 100, 100}, true, true},
        {"b", "B", {100, 0, 200, 100}, {100, 0, 200, 100}, false, false},
        {"c", "C", {0, 100, 100, 200}, {0, 100, 100, 200}, false, false},
        {"d", "D", {100, 100, 200, 200}, {100, 100, 200, 200}, false, false},
    };
    model.resetToSingletons();
    expect(model.groups.size() == 4, "singletons");
    const auto a = model.groups[0].id, b = model.groups[1].id;
    expect(model.mergeGroups(a, b), "merge groups");
    expect(model.groups.size() == 3, "group count after merge");
    auto mergedId = model.groups.back().id;
    expect(model.splitGroup(mergedId), "split group");
    expect(model.groups.size() == 4, "split restores members");
    expect(model.mergeGroups("group-a", "group-c"), "vertical merge");
    expect(!model.mergeGroups("group-a", "group-d"), "stale id rejected");
    expect(model.mergeGroups("group-b", "group-d"), "independent second column");
    const auto left = model.groups.front().id, right = model.groups.back().id;
    expect(model.mergeGroups(left, right), "2x2 recursive merge");
    const auto tree = model.groups.back().tree;
    const auto whole = model.groups.back().id;
    expect(model.splitGroup(whole) && model.groups.size() == 2, "split restores immediate children");
    model.resetToSingletons();
    expect(model.replay(tree) && model.groups.size() == 1, "replay valid tree");
    expect(model.splitGroup(model.groups.back().id, true) && model.groups.size() == 4, "split all");
    model.monitors.back().stableIdentity = false;
    const auto generation = model.generation;
    expect(!model.replay(tree) && model.groups.size() == 4 && model.generation == generation,
           "invalid replay is transactional");
    const fusion::MergeTree duplicate{"", {{"a"}, {"a"}}};
    expect(!model.replay(duplicate) && model.groups.size() == 4, "duplicate member rejected");
    expect(model.mergeGroups("group-a", "group-b"), "form horizontal group");
    expect(!model.mergeGroups(model.groups.back().id, "group-c"), "L shape rejected");
    expect(model.groups.size() == 3, "failed merge does not mutate model");
}

static void workAreaTests() {
    fusion::GroupModel model;
    model.monitors = {
        {"top", "Top", {0, -100, 200, 0}, {0, -100, 200, 0}, true, true},
        {"bottom", "Bottom", {0, 0, 200, 100}, {0, 0, 200, 80}, false, false},
    };
    model.resetToSingletons();
    expect(model.mergeGroups("group-top", "group-bottom"), "work area merge");
    auto result = fusion::computeGroupWorkArea(model.groups.back(), model);
    expect(result.valid() && result.area == Rect{0, -100, 200, 80}, "outer taskbar inset");

    fusion::GroupModel internal;
    internal.monitors = {
        {"left", "Left", {0, 0, 100, 100}, {0, 0, 90, 100}, true, true},
        {"right", "Right", {100, 0, 200, 100}, {100, 0, 200, 100}, false, false},
    };
    internal.resetToSingletons();
    expect(internal.mergeGroups("group-left", "group-right"), "internal setup");
    auto blocked = fusion::computeGroupWorkArea(internal.groups.back(), internal);
    expect(blocked.failure == fusion::WorkAreaFailure::InternalReservedStrip, "internal strip blocked");
    internal.monitors[0].workArea = {5, 0, 100, 93};
    internal.monitors[1].workArea = {100, 4, 195, 100};
    const auto outer = fusion::computeGroupWorkArea(internal.groups.back(), internal);
    expect(outer.valid() && outer.area == Rect{5, 4, 195, 93}, "external strips extend across group");
    internal.monitors[1].workArea = {100, 0, 210, 100};
    expect(!fusion::computeGroupWorkArea(internal.groups.back(), internal).valid(), "invalid work area rejected");

    fusion::GroupModel vertical;
    const Rect upper{3440, 0, 5360, 1080}, upperWork{3440, 0, 5360, 1020};
    const Rect bar{3440, 1020, 5360, 1080};
    vertical.monitors = {{"upper", "Upper", upper, upperWork},
                         {"lower", "Lower", {3440, 1080, 5360, 2160}, {3440, 1080, 5360, 2100}}};
    vertical.resetToSingletons();
    expect(vertical.mergeGroups("group-upper", "group-lower"), "vertical hardware regression setup");
    auto& group = vertical.groups.back();
    expect(!fusion::computeGroupWorkArea(group, vertical).valid(), "visible seam taskbar blocks");
    expect(!fusion::releaseTaskbarStrip(upper, upperWork, {3440, 1021, 5360, 1080}), "one-pixel gap rejected");
    expect(!fusion::releaseTaskbarStrip(upper, {3450, 0, 5360, 1020}, bar), "other reservations remain protected");
    vertical.monitors.front().hiddenTaskbarWorkArea = fusion::releaseTaskbarStrip(upper, upperWork, bar);
    const auto released = fusion::computeGroupWorkArea(group, vertical);
    expect(released.valid() && released.area == Rect{3440, 0, 5360, 2100}, "release hidden seam and reserve visible lower bar");
    expect(vertical.monitors.front().workArea == upperWork, "raw Windows work area preserved");
    vertical.monitors.front().hiddenTaskbarWorkArea.reset();
    expect(!fusion::computeGroupWorkArea(group, vertical).valid(), "restoring native taskbar blocks seam again");
}

static void topologyViewTests() {
    using fusion::ui::project;
    constexpr Rect desktop{-1920, -200, 1920, 880};
    constexpr Rect viewport{24, 40, 984, 440};
    const auto left = project(desktop, {-1920, -200, 0, 880}, viewport);
    const auto right = project(desktop, {0, -200, 1920, 880}, viewport);
    expect(left.width() == 480 && left.height() == 270, "preserves aspect ratio");
    expect(left.right == right.left && left.top == right.top, "projected seam exact");
    expect(!fusion::ui::containsPoint(left, left.right, left.top) &&
           fusion::ui::containsPoint(right, left.right, left.top), "half-open screen hit");
    expect(!project(desktop, desktop, {}).valid(), "empty canvas safe");
    expect(project({INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX},
                   {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}, {0, 0, 400, 200})
               == Rect{100, 0, 300, 200}, "extreme physical coordinates");
}

static void fullscreenLayoutTests() {
    using fusion::GroupModel;
    using fusion::MergeTree;
    const auto stack = [](Rect first, Rect second) {
        GroupModel model;
        model.monitors = {{"a", "A", first, first}, {"b", "B", second, second}};
        model.resetToSingletons();
        expect(model.mergeGroups("group-a", "group-b"), "fullscreen layout is a valid merge");
        return fusion::isVerticalStack(model.groups.back(), model);
    };
    expect(stack({-1920, -1080, 0, 0}, {-1920, 0, 0, 1080}), "1920x2160 vertical pair supports fullscreen");
    expect(stack({0, 0, 1080, 1000}, {0, 1000, 1080, 2000}), "equal widths with different native aspect ratios");
    expect(stack({0, 0, 1920, 960}, {0, 960, 1920, 1920}), "a square layout can still be a vertical stack");
    expect(stack({0, 0, 2560, 1080}, {0, 1080, 2560, 2160}), "a wide layout can still be a vertical stack");
    expect(!stack({0, 0, 1080, 2560}, {1080, 0, 2160, 2560}), "tall horizontal pair stays on one screen");

    GroupModel mixed;
    mixed.monitors = {
        {"a", "A", {-800, -700, 0, 0}, {-800, -700, 0, 0}},
        {"b", "B", {-800, 0, 0, 340}, {-800, 0, 0, 300}},
    };
    mixed.resetToSingletons();
    expect(mixed.mergeGroups("group-a", "group-b"), "mixed-height vertical group");
    const auto work = fusion::computeGroupWorkArea(mixed.groups.back(), mixed).area;
    const Rect screens[]{mixed.monitors[0].bounds, mixed.monitors[1].bounds};
    expect(fusion::exceedsMonitorShare(work, screens, 25) && !fusion::exceedsMonitorShare(work, screens, 30),
           "the smaller share of the pre-fullscreen work area is exactly thirty percent");
    expect(fusion::exceedsMonitorShare({-600, -150, -100, 150}, screens, 45) &&
           !fusion::exceedsMonitorShare({-600, -150, -100, 150}, screens, 50),
           "an ordinary narrow window with an exact 50/50 split passes at forty-five percent");
    expect(!fusion::exceedsMonitorShare({-1200, -150, -400, 150}, screens, 25),
           "off-screen content still counts toward the whole window denominator");

    GroupModel grid;
    grid.monitors = {
        {"a", "A", {0, 0, 1080, 1440}, {0, 0, 1080, 1440}},
        {"b", "B", {1080, 0, 2160, 1440}, {1080, 0, 2160, 1440}},
        {"c", "C", {0, 1440, 1080, 2880}, {0, 1440, 1080, 2880}},
        {"d", "D", {1080, 1440, 2160, 2880}, {1080, 1440, 2160, 2880}},
    };
    grid.resetToSingletons();
    expect(!fusion::isVerticalStack(grid.groups.front(), grid), "a single portrait screen is not a stack");
    const MergeTree twoRows{"", {{"", {{"a"}, {"b"}}}, {"", {{"c"}, {"d"}}}}};
    expect(grid.replay(twoRows) && !fusion::isVerticalStack(grid.groups.back(), grid),
           "tall grid stays on one screen despite its vertical seam");
}

int main() {
    geometryTests();
    groupTests();
    workAreaTests();
    topologyViewTests();
    fullscreenLayoutTests();
    std::cout << "fusion_core_tests: PASS\n";
}
