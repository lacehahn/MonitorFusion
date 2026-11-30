#include "config/profile.h"
#include "core/work_area.h"

#include <windows.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <memory>
#include <set>

namespace fusion {
namespace {
using nlohmann::json;

json encode(const MergeTree& tree) {
    if (tree.children.empty()) return {{"monitor", tree.leaf}};
    return {{"enabled", tree.enabled},
            {"children", json::array({encode(tree.children[0]), encode(tree.children[1])})}};
}

MergeTree decode(const json& value, std::set<std::string>& members, unsigned depth) {
    if (depth > 48 || members.size() >= 128 || !value.is_object())
        throw std::runtime_error("Invalid merge tree size");
    MergeTree tree;
    if (value.contains("monitor")) {
        tree.leaf = value.at("monitor").get<std::string>();
        if (value.contains("children") || tree.leaf.empty() || !members.insert(tree.leaf).second)
            throw std::runtime_error("Duplicate or invalid monitor");
    } else {
        tree.enabled = value.value("enabled", true);
        const auto& children = value.at("children");
        if (!children.is_array() || children.size() != 2) throw std::runtime_error("Expected two children");
        for (const auto& child : children) tree.children.push_back(decode(child, members, depth + 1));
    }
    return tree;
}

bool keyValid(unsigned key) { return (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'); }

int readShare(const json& data, const char* key) {
    const auto share = data.find(key);
    if (share == data.end() || !share->is_number_integer()) return 0;
    const auto percent = share->get<std::int64_t>();
    return percent >= 0 && percent <= monitorShareMaximum && percent % monitorShareStep == 0
        ? static_cast<int>(percent) : 0;
}
} // namespace

std::filesystem::path profilePath() {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    return std::filesystem::path(path.get()) / L"MonitorFusion" / L"config.json";
}

ProfileLoad loadProfile(const std::filesystem::path& path) {
    std::error_code error;
    if (path.empty()) return {{}, ProfileStatus::IoError};
    const auto size = std::filesystem::file_size(path, error);
    if (error) return {{}, error == std::errc::no_such_file_or_directory ?
        ProfileStatus::Missing : ProfileStatus::IoError};
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return {{}, ProfileStatus::IoError};
    try {
        if (size > 1024 * 1024) throw std::runtime_error("Profile too large");
        const auto data = json::parse(stream, [](int depth, json::parse_event_t, json&) {
            if (depth > 110) throw std::runtime_error("Profile nesting");
            return true;
        });
        if (data.at("schemaVersion").get<int>() != 1) return {{}, ProfileStatus::Unsupported};
        Profile profile;
        profile.enabled = data.value("enabled", true);
        profile.automatic = data.value("automatic", false);
        profile.automaticMaximize = data.value("automaticMaximize", true);
        profile.minimumMaximizeShare = readShare(data, "minimumMaximizeShare");
        profile.verticalFullscreen = data.value("verticalFullscreen", false);
        profile.minimumFullscreenShare = readShare(data, "minimumFullscreenShare");
        profile.hiddenNativeTaskbars = data.value("hiddenNativeTaskbars", std::vector<MonitorId>{});
        profile.fuseKey = data.value("fuseKey", static_cast<unsigned>('M'));
        profile.restoreKey = data.value("restoreKey", static_cast<unsigned>('R'));
        if (!keyValid(profile.fuseKey) || !keyValid(profile.restoreKey) || profile.fuseKey == profile.restoreKey)
            throw std::runtime_error("Invalid hotkeys");
        profile.deny = data.value("deny", std::vector<std::string>{});
        profile.allow = data.value("allow", std::vector<std::string>{});
        const auto groups = data.value("groups", json::array());
        if (!groups.is_array()) throw std::runtime_error("Invalid groups");
        std::set<std::string> members;
        for (const auto& value : groups) {
            auto tree = decode(value, members, 0);
            if (tree.children.empty()) throw std::runtime_error("Expected a merged group");
            profile.groups.push_back(std::move(tree));
        }
        return {std::move(profile), ProfileStatus::Ok};
    } catch (const std::exception&) {
        stream.close();
        auto backup = path;
        backup += L".bad-" + std::to_wstring(GetTickCount64());
        if (!CopyFileW(path.c_str(), backup.c_str(), TRUE)) return {{}, ProfileStatus::IoError};
        return {{}, ProfileStatus::Corrupt};
    }
}

bool saveProfile(const std::filesystem::path& path, const Profile& profile) {
    if (path.empty()) return false;
    try {
        std::filesystem::create_directories(path.parent_path());
        auto groups = json::array();
        for (const auto& tree : profile.groups) groups.push_back(encode(tree));
        const json data{{"schemaVersion", 1}, {"enabled", profile.enabled}, {"automatic", profile.automatic},
            {"automaticMaximize", profile.automaticMaximize},
            {"minimumMaximizeShare", profile.minimumMaximizeShare},
            {"verticalFullscreen", profile.verticalFullscreen},
            {"minimumFullscreenShare", profile.minimumFullscreenShare},
            {"hiddenNativeTaskbars", profile.hiddenNativeTaskbars},
            {"fuseKey", profile.fuseKey}, {"restoreKey", profile.restoreKey},
            {"deny", profile.deny}, {"allow", profile.allow}, {"groups", std::move(groups)}};
        const auto bytes = data.dump(2) + "\n";
        auto temp = path;
        temp += L".tmp";
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written{};
        const auto count = static_cast<DWORD>(bytes.size());
        const bool ok = bytes.size() == count && WriteFile(file, bytes.data(), count, &written, nullptr) &&
                        written == count && FlushFileBuffers(file);
        CloseHandle(file);
        if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DeleteFileW(temp.c_str());
    } catch (const std::exception&) {
        return false;
    }
    return false;
}
} // namespace fusion
