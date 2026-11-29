#include "config/profile.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

int main() {
    using namespace fusion;
    const auto dir = std::filesystem::temp_directory_path() /
        ("MonitorFusion-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto file = dir / "config.json";
    auto require = [](bool ok) { if (!ok) throw std::runtime_error("profile regression"); };
    int result{};
    try {
        require(loadProfile(file).status == ProfileStatus::Missing);
        Profile input;
        input.automatic = true;
        input.automaticMaximize = false;
        input.verticalFullscreen = true;
        input.hiddenNativeTaskbars = {"monitor-b"};
        input.deny = {"app.exe"};
        input.groups = {{"", {{"monitor-a"}, {"monitor-b"}}, false}};
        require(saveProfile(file, input));
        const auto loaded = loadProfile(file);
        require(loaded.status == ProfileStatus::Ok && loaded.profile.automatic &&
                !loaded.profile.automaticMaximize && !loaded.profile.allowsAutomaticMaximize() &&
                loaded.profile.verticalFullscreen &&
                loaded.profile.hiddenNativeTaskbars == input.hiddenNativeTaskbars &&
                loaded.profile.deny == input.deny && !loaded.profile.groups.at(0).enabled &&
                loaded.profile.groups.at(0).children.at(1).leaf == "monitor-b");
        std::ofstream(file) << R"({"schemaVersion":1,"secondaryTaskbars":true,"automatic":true})";
        const auto legacy = loadProfile(file);
        require(legacy.status == ProfileStatus::Ok && legacy.profile.hiddenNativeTaskbars.empty() &&
                legacy.profile.automaticMaximize && legacy.profile.allowsAutomaticMaximize() &&
                !legacy.profile.verticalFullscreen);
        Profile paused = legacy.profile;
        paused.automatic = false;
        require(!paused.allowsAutomaticMaximize() && paused.automaticMaximize);
        paused.automatic = true;
        paused.enabled = false;
        require(!paused.allowsAutomaticMaximize());
        std::ofstream(file) << R"({"schemaVersion":2})";
        require(loadProfile(file).status == ProfileStatus::Unsupported);
        std::ofstream(file) << "{broken";
        require(loadProfile(file).status == ProfileStatus::Corrupt);
        require(std::distance(std::filesystem::directory_iterator(dir),
                              std::filesystem::directory_iterator()) == 2);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::filesystem::remove_all(dir);
    return result;
}
