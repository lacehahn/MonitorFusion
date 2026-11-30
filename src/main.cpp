#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <commctrl.h>

#include "core/work_area.h"
#include "platform/win32/display_enumerator.h"
#include "platform/win32/native_taskbars.h"
#include "platform/win32/window_backend.h"
#include "ui/fluent.h"
#include "ui/topology_view.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
constexpr int kMerge = 1002;
constexpr int kSplit = 1003;
constexpr int kRefresh = 1004;
constexpr int kTaskbar = 1005;
constexpr int kDisplay = 1006;
constexpr int kStatus = 1007;
constexpr int kOptions = 1008;
constexpr int kClose = 1009;
constexpr int kShow = 1010;
constexpr int kAutomatic = 1011;
constexpr int kRestoreAll = 1012;
constexpr int kSplitAll = 1013;
constexpr int kGroupEnabled = 1014;
constexpr int kStartup = 1015;
constexpr int kPreferences = 1016;
constexpr int kEnabled = 1017;
constexpr int kRestoreNativeTaskbars = 1018;
constexpr int kNativeMenu = 1019;
constexpr int kSelectDisplay = 1020;
constexpr int kFuseRecent = 1021;
constexpr int kRestoreRecent = 1022;
constexpr int kAutomaticMaximize = 1023;
constexpr int kVerticalFullscreen = 1024;
constexpr int kFullscreenShare = 1025;
constexpr int kMaximizeShare = 1026;
bool isShareSlider(int id) { return id == kMaximizeShare || id == kFullscreenShare; }
constexpr UINT kFirstNativeMonitor = 3000;
constexpr int kHotkeyFuse = 2001;
constexpr int kHotkeyRestore = 2002;
constexpr UINT_PTR kMotionTimer = 1, kTopologyTimer = 2, kTaskbarTimer = 3;
constexpr UINT kTray = WM_APP + 2;

struct AppState {
    fusion::win32::DisplaySnapshot snapshot;
    std::vector<std::string> selected;
    fusion::Profile profile;
    std::filesystem::path profileFile;
    bool writable{true};
    bool tray{};
    bool exiting{};
    bool suspended{};
    bool topologyReady{};
    bool eventsReady{};
    UINT motionInterval{};
    bool foregroundPending{};
    bool nativeTaskbarTimer{};
    bool preview{}, previewDark{};
    bool hotkeyFuseReady{}, hotkeyRestoreReady{};
    fusion::WindowId recentWindow{};
    std::uint64_t recentIdentity{};
    UINT taskbarCreated{};
    std::uint64_t exitDeadline{};
    std::uint64_t receivedEvents{}, coalescedEvents{}, refreshes{}, paints{};
    std::chrono::microseconds paintTime{};
    std::set<fusion::WindowId> pendingEvents;
    std::unordered_map<HMONITOR, fusion::WindowTarget> targets;
    std::unordered_map<HMONITOR, fusion::WindowTarget> singleScreenTargets;
    fusion::win32::WindowBackend backend;
    fusion::WindowController controller{backend};
    fusion::win32::WinEvents events;
    fusion::win32::NativeTaskbars taskbars;
    HWND window{};
    HWND status{};
    HFONT font{};
    HFONT heading{}, section{}, detail{};
    fusion::ui::Palette colors{};
    UINT dpi{96};
};

std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

void setStatus(AppState& state, const std::wstring& text) { SetWindowTextW(state.status, text.c_str()); }
HMENU controlId(int value) { return reinterpret_cast<HMENU>(static_cast<INT_PTR>(value)); }

int px(const AppState& state, int value) {
    return MulDiv(value, static_cast<int>(state.dpi), 96);
}

struct WorkspaceLayout {
    RECT topology, inspector, viewport;
};

WorkspaceLayout workspace(const AppState& state, RECT client) {
    const int margin = px(state, 24);
    const int gap = px(state, 16);
    const int side = px(state, 276);
    const int top = px(state, 106);
    const int bottom = std::max(top, static_cast<int>(client.bottom) - px(state, 60));
    const int split = std::max(margin, static_cast<int>(client.right) - margin - side);
    RECT topology{margin, top, split - gap, bottom};
    RECT inspector{split, top, client.right - margin, bottom};
    const int inset = px(state, 22);
    RECT viewport{topology.left + inset, topology.top + px(state, 82),
                  topology.right - inset, topology.bottom - inset};
    return {topology, inspector, viewport};
}

RECT mapArea(const AppState& state, RECT canvas) {
    InflateRect(&canvas, -px(state, 18), -px(state, 20));
    return canvas;
}

void positionControls(AppState& state) {
    RECT client{};
    GetClientRect(state.window, &client);
    const auto regions = workspace(state, client);
    const auto p = [&](int v) { return px(state, v); };
    const auto put = [&](int id, int x, int y, int w, int h) {
        if (const auto child = GetDlgItem(state.window, id)) MoveWindow(child, x, y, w, h, TRUE);
    };
    const auto right = static_cast<int>(client.right) - p(24);
    put(kOptions, right - p(82), p(32), p(82), p(34));
    put(kDisplay, right - p(202), p(32), p(112), p(34));
    put(kRefresh, right - p(278), p(32), p(68), p(34));
    put(kSelectDisplay, regions.topology.right - p(128), regions.topology.top + p(16), p(110), p(32));
    const int x = regions.inspector.left + p(18);
    const int w = regions.inspector.right - regions.inspector.left - p(36);
    const int y = regions.inspector.top;
    put(kMerge, x, y + p(174), (w - p(8)) / 2, p(32));
    put(kSplit, x + (w + p(8)) / 2, y + p(174), (w - p(8)) / 2, p(32));
    put(kNativeMenu, x, y + p(236), w, p(32));
    put(kAutomatic, x, y + p(274), w, p(32));
    put(kAutomaticMaximize, x, y + p(312), w, p(32));
    put(kMaximizeShare, x, y + p(368), w, p(27));
    put(kVerticalFullscreen, x, y + p(402), w, p(32));
    put(kFullscreenShare, x, y + p(458), w, p(27));
    put(kFuseRecent, x, y + p(494), (w - p(8)) / 2, p(32));
    put(kRestoreRecent, x + (w + p(8)) / 2, y + p(494), (w - p(8)) / 2, p(32));
    put(kStatus, p(38), std::max(0, static_cast<int>(client.bottom) - p(49)),
        std::max(0, static_cast<int>(client.right) - p(76)), p(32));
}

void applyTheme(AppState& state) {
    state.colors = fusion::ui::palette(state.previewDark);
    const BOOL dark = state.colors.dark;
    DwmSetWindowAttribute(state.window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    InvalidateRect(state.window, nullptr, TRUE);
    RedrawWindow(state.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void layout(AppState& state, UINT dpi) {
    state.dpi = dpi ? dpi : 96;
    const HFONT old[] = {state.font, state.heading, state.section, state.detail};
    state.font = fusion::ui::createFont(state.dpi, 14, FW_NORMAL);
    state.heading = fusion::ui::createFont(state.dpi, 34, FW_SEMIBOLD);
    state.section = fusion::ui::createFont(state.dpi, 18, FW_SEMIBOLD);
    state.detail = fusion::ui::createFont(state.dpi, 12, FW_NORMAL);
    if (state.status) SendMessageW(state.status, WM_SETFONT,
        reinterpret_cast<WPARAM>(state.font ? state.font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    for (const auto font : old) if (font) DeleteObject(font);
    positionControls(state);
    applyTheme(state);
}

void log(const AppState& state, const std::string& text) {
    if (state.preview || state.profileFile.empty()) return;
    std::error_code error;
    const auto dir = state.profileFile.parent_path();
    std::filesystem::create_directories(dir, error);
    if (error) return;
    const auto file = dir / L"MonitorFusion.log";
    const auto size = std::filesystem::file_size(file, error);
    if (!error && size >= 256 * 1024) {
        if (!MoveFileExW(file.c_str(), (dir / L"MonitorFusion.previous.log").c_str(), MOVEFILE_REPLACE_EXISTING))
            return;
    }
    std::ofstream out(file, std::ios::app);
    out << GetTickCount64() << " gen=" << state.snapshot.model.generation << ' ' << text << '\n';
}

void save(AppState& state) {
    if (state.preview) return;
    if (!state.writable || !fusion::saveProfile(state.profileFile, state.profile)) {
        log(state, "profile write failed or disabled");
        setStatus(state, L"配置未保存。请检查配置版本和文件权限。");
    }
}

void scheduleMotion(AppState& state) {
    if (!state.exiting && !state.foregroundPending && !state.controller.pending() && state.pendingEvents.empty()) return;
    const UINT interval = state.controller.fastFullscreenCheck() ? 15 : 50;
    if (state.motionInterval != interval && SetTimer(state.window, kMotionTimer, interval, nullptr))
        state.motionInterval = interval;
}

void rebuildTargets(AppState& state);
void updateSelection(AppState& state);

void updateReleasedAreas(AppState& state, const std::unordered_map<fusion::MonitorId, fusion::Rect>& released) {
    bool changed = false;
    for (auto& monitor : state.snapshot.model.monitors) {
        const auto found = released.find(monitor.id);
        const std::optional<fusion::Rect> area = found != released.end() ? std::optional(found->second) : std::nullopt;
        changed |= monitor.hiddenTaskbarWorkArea != area;
        monitor.hiddenTaskbarWorkArea = area;
    }
    if (!changed) return;
    state.controller.restoreAll(GetTickCount64());
    scheduleMotion(state);
    ++state.snapshot.model.generation;
    rebuildTargets(state);
    updateSelection(state);
    log(state, "verified hidden taskbar strips=" + std::to_string(released.size()));
}

fusion::win32::NativeTaskbars::Result syncTaskbars(AppState& state) {
    if (state.preview) return {};
    const auto& choices = state.profile.hiddenNativeTaskbars;
    if (state.exiting || state.suspended || choices.empty()) {
        if (state.nativeTaskbarTimer) KillTimer(state.window, kTaskbarTimer);
        state.nativeTaskbarTimer = false;
        updateReleasedAreas(state, {});
        state.taskbars.restore();
        return {};
    }
    if (!state.topologyReady) return {};
    // Explorer 偶尔会重新显示其任务栏。仅在有隐藏选择时低频重验。
    if (!state.nativeTaskbarTimer)
        state.nativeTaskbarTimer = SetTimer(state.window, kTaskbarTimer, 1000, nullptr) != 0;
    std::unordered_map<fusion::MonitorId, fusion::Rect> retained;
    bool dropping = false;
    for (const auto& monitor : state.snapshot.model.monitors) {
        if (!monitor.hiddenTaskbarWorkArea) continue;
        if (std::find(choices.begin(), choices.end(), monitor.id) == choices.end()) dropping = true;
        else retained.emplace(monitor.id, *monitor.hiddenTaskbarWorkArea);
    }
    if (dropping) updateReleasedAreas(state, retained);
    auto result = state.taskbars.apply(state.snapshot.model, choices);
    updateReleasedAreas(state, result.released);
    return result;
}

void rebuildTargets(AppState& state) {
    state.targets.clear();
    state.singleScreenTargets.clear();
    auto& model = state.snapshot.model;
    state.controller.generation = model.generation;
    const bool usable = state.profile.enabled && state.topologyReady && !state.suspended && !state.exiting;
    state.controller.automatic = usable && state.eventsReady && state.profile.allowsAutomaticMaximize();
    state.controller.minimumMaximizeShare = state.profile.minimumMaximizeShare;
    state.controller.verticalFullscreen = usable && state.eventsReady && state.profile.verticalFullscreen;
    state.controller.minimumFullscreenShare = state.profile.minimumFullscreenShare;
    APPBARDATA bar{};
    bar.cbSize = sizeof(bar);
    if (!state.topologyReady || state.suspended || state.exiting ||
        (SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE)) return;
    if (state.eventsReady) {
        for (const auto& monitor : model.monitors) {
            if (monitor.primary || !monitor.stableIdentity || !monitor.hiddenTaskbarWorkArea ||
                *monitor.hiddenTaskbarWorkArea == monitor.workArea) continue;
            const auto handle = MonitorFromPoint({monitor.bounds.left, monitor.bounds.top}, MONITOR_DEFAULTTONULL);
            if (handle) state.singleScreenTargets.emplace(handle, fusion::WindowTarget{
                *monitor.hiddenTaskbarWorkArea, model.generation, fusion::WindowScope::SingleScreen});
        }
    }
    if (!usable) return;
    auto fullscreenModel = model;
    const auto fullscreenAreas = state.controller.verticalFullscreen
        ? fusion::win32::NativeTaskbars::fullscreenWorkAreas(model) : std::unordered_map<fusion::MonitorId, fusion::Rect>{};
    for (auto& monitor : fullscreenModel.monitors) {
        if (const auto area = fullscreenAreas.find(monitor.id); area != fullscreenAreas.end())
            monitor.hiddenTaskbarWorkArea = area->second;
    }
    for (auto& group : model.groups) {
        if (!group.enabled || group.members.size() < 2) continue;
        const auto area = fusion::computeGroupWorkArea(group, model);
        if (!area.valid()) continue;
        group.workArea = area.area;
        const bool verticallyStacked = fusion::isVerticalStack(group, model);
        auto bounds = std::make_shared<std::vector<fusion::Rect>>();
        bounds->reserve(group.members.size());
        for (const auto& id : group.members) bounds->push_back(model.monitor(id)->bounds);
        std::optional<fusion::Rect> fullscreenWork;
        if (verticallyStacked && !fullscreenAreas.empty()) {
            const auto full = fusion::computeGroupWorkArea(group, fullscreenModel);
            if (full.valid() && full.area != area.area) fullscreenWork = full.area;
        }
        for (const auto& id : group.members) {
            const auto* monitor = model.monitor(id);
            if (monitor && monitor->stableIdentity) {
                const auto handle = MonitorFromPoint({monitor->bounds.left, monitor->bounds.top}, MONITOR_DEFAULTTONULL);
                if (handle) state.targets.emplace(handle, fusion::WindowTarget{
                    area.area, model.generation, fusion::WindowScope::CrossScreen, verticallyStacked,
                    fullscreenWork, bounds});
            }
        }
    }
    state.controller.observeWindowSource(reinterpret_cast<fusion::WindowId>(GetForegroundWindow()));
}

fusion::WorkAreaResult prospectiveWorkArea(const fusion::GroupNode& first, const fusion::GroupNode& second,
                                           const fusion::GroupModel& model) {
    fusion::GroupNode combined;
    combined.members = first.members;
    combined.members.insert(combined.members.end(), second.members.begin(), second.members.end());
    combined.bounds = fusion::enclosing(first.bounds, second.bounds);
    return fusion::computeGroupWorkArea(combined, model);
}

void updateSelection(AppState& state) {
    const auto& model = state.snapshot.model;
    const auto* first = state.selected.empty() ? nullptr : model.group(state.selected[0]);
    const auto* second = state.selected.size() == 2 ? model.group(state.selected[1]) : nullptr;
    const bool mergeable = state.topologyReady && first && second && fusion::canMerge(first->bounds, second->bounds);
    EnableWindow(GetDlgItem(state.window, kMerge), mergeable);
    EnableWindow(GetDlgItem(state.window, kSplit), first && !second && first->members.size() > 1);
    if (first && second) {
        if (!mergeable) setStatus(state, L"两组未完整等长共边，当前无法合并。");
        else if (!prospectiveWorkArea(*first, *second, model).valid())
            setStatus(state, L"可以合并。共边处的保留区域会暂停窗口跨屏。");
        else setStatus(state, L"完整等长共边，可以合并。");
    } else if (first) {
        const auto area = fusion::computeGroupWorkArea(*first, model);
        setStatus(state, area.valid()
            ? L"工作区 " + std::to_wstring(area.area.width()) + L" × " + std::to_wstring(area.area.height()) +
              (first->enabled ? L"    Ctrl+单击或右键可选择第二组。" : L"    本组跨屏已暂停。")
            : L"本组跨屏已暂停：内部保留条带或无效工作区。");
    } else setStatus(state, L"单击选择显示区。Ctrl+单击或右键添加第二组。");
    InvalidateRect(state.window, nullptr, FALSE);
}

void chooseGroup(AppState& state, std::string id, bool extend) {
    auto& selected = state.selected;
    if (!extend) selected = {std::move(id)};
    else if (const auto it = std::find(selected.begin(), selected.end(), id); it != selected.end())
        selected.erase(it);
    else {
        if (selected.size() == 2) selected.pop_back();
        selected.push_back(std::move(id));
    }
    updateSelection(state);
}

void refresh(AppState& state) {
    ++state.refreshes;
    auto next = fusion::win32::enumerateDisplays();
    state.controller.restoreAll(GetTickCount64());
    scheduleMotion(state);
    for (const auto& entry : next.diagnostics) log(state, entry);
    state.topologyReady = next.reliable;
    if (next.model.monitors.empty()) {
        state.taskbars.restore();
        rebuildTargets(state);
        setStatus(state, L"无法读取活动显示器。已暂停跨屏。");
        return;
    }
    next.model.generation = state.snapshot.model.generation + 1;
    unsigned paused{};
    for (const auto& tree : state.profile.groups)
        if (!next.model.replay(tree)) ++paused;
    std::vector<std::string> selection;
    for (const auto& picked : state.selected) {
        const auto* previous = state.snapshot.model.group(picked);
        if (!previous) continue;
        const auto same = std::find_if(next.model.groups.begin(), next.model.groups.end(), [&](const auto& candidate) {
            return candidate.members == previous->members;
        });
        if (same != next.model.groups.end()) selection.push_back(same->id);
    }
    state.snapshot = std::move(next);
    state.selected = std::move(selection);
    syncTaskbars(state);
    rebuildTargets(state);
    log(state, "display refresh count=" + std::to_string(state.snapshot.model.monitors.size()) +
        " paused=" + std::to_string(paused));
    updateSelection(state);
    APPBARDATA bar{};
    bar.cbSize = sizeof(bar);
    if (!state.topologyReady) setStatus(state, L"显示器身份暂不可用。已暂停跨屏。");
    else if (SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE)
        setStatus(state, L"任务栏已设置为自动隐藏。已暂停跨屏以保留任务栏空间。");
    else if (paused) setStatus(state, L"有已保存的组与当前布局不匹配，已暂停，重连后自动重验。");
    else if (std::any_of(state.snapshot.model.monitors.begin(), state.snapshot.model.monitors.end(),
                        [](const auto& monitor) { return !monitor.stableIdentity; }))
        setStatus(state, L"部分显示区身份不明确。请使用扩展桌面，镜像源仅按一个显示区显示。");
}

fusion::Rect desktopBounds(const AppState& state) {
    fusion::Rect desktop{};
    for (const auto& monitor : state.snapshot.model.monitors)
        desktop = desktop.valid() ? fusion::enclosing(desktop, monitor.bounds) : monitor.bounds;
    return desktop;
}

fusion::Rect physical(RECT rect) { return {rect.left, rect.top, rect.right, rect.bottom}; }
RECT native(fusion::Rect rect) { return {rect.left, rect.top, rect.right, rect.bottom}; }

std::string hitGroup(const AppState& state, int x, int y, RECT client) {
    const auto desktop = desktopBounds(state);
    const auto viewport = physical(mapArea(state, workspace(state, client).viewport));
    for (const auto& group : state.snapshot.model.groups)
        if (fusion::ui::containsPoint(fusion::ui::project(desktop, group.bounds, viewport), x, y)) return group.id;
    return {};
}

std::wstring dimensions(const fusion::Rect& rect) {
    return std::to_wstring(rect.width()) + L" × " + std::to_wstring(rect.height());
}

void drawButton(AppState& state, const DRAWITEMSTRUCT& item) {
    const auto& c = state.colors;
    const auto id = item.CtlID;
    const bool primary = id == kMerge;
    const bool enabled = !(item.itemState & ODS_DISABLED);
    const bool down = (item.itemState & ODS_SELECTED) != 0;
    const bool inspector = id == kMerge || id == kSplit || id == kNativeMenu || id == kAutomatic ||
        id == kSelectDisplay || id == kFuseRecent || id == kRestoreRecent ||
        id == kAutomaticMaximize || id == kVerticalFullscreen;
    auto rect = item.rcItem;
    if (const auto base = CreateSolidBrush(inspector ? c.panel : c.page)) {
        FillRect(item.hDC, &rect, base);
        DeleteObject(base);
    }
    const auto fill = primary && enabled ? (down && !c.contrast ? c.accent : c.accentFill)
        : down ? c.buttonPressed : enabled ? c.panel : c.canvas;
    const auto outline = enabled && (primary || (item.itemState & ODS_FOCUS)) ? c.accent : c.border;
    const auto text = primary && enabled ? c.onAccent : enabled ? c.text : c.muted;
    fusion::ui::rounded(item.hDC, rect, px(state, 6), fill, outline, (item.itemState & ODS_FOCUS) ? 2 : 1);
    InflateRect(&rect, -px(state, 6), -1);
    wchar_t label[100]{};
    GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
    fusion::ui::label(item.hDC, rect, label, state.font, text, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
}

LRESULT drawShareSlider(const AppState& state, const NMCUSTOMDRAW& item) {
    if (state.colors.contrast) return CDRF_DODEFAULT;
    if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (item.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    const auto slider = item.hdr.hwndFrom;
    const auto& c = state.colors;
    const bool enabled = IsWindowEnabled(slider) != FALSE;
    const auto accent = enabled ? c.accentFill : c.border;
    RECT thumb{};
    SendMessageW(slider, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    const auto middle = (thumb.top + thumb.bottom) / 2;
    const auto center = (thumb.left + thumb.right) / 2;
    if (item.dwItemSpec == TBCD_CHANNEL) {
        const auto half = px(state, 2);
        RECT track{item.rc.left, middle - half, item.rc.right, middle + half};
        fusion::ui::rounded(item.hdc, track, half, c.border, c.border);
        track.right = center;
        fusion::ui::rounded(item.hdc, track, half, accent, accent);
    } else if (item.dwItemSpec == TBCD_THUMB) {
        const auto radius = px(state, 8);
        fusion::ui::rounded(item.hdc, {center - radius, middle - radius, center + radius, middle + radius},
                           radius, accent, c.panel, px(state, 2));
    } else return CDRF_DODEFAULT;
    return CDRF_SKIPDEFAULT;
}

void drawWorkspace(AppState& state, HDC dc, RECT client) {
    using namespace fusion::ui;
    const auto& c = state.colors;
    const auto p = [&](int v) { return px(state, v); };
    const auto regions = workspace(state, client);
    const auto desktop = desktopBounds(state);
    const auto text = [&](int x, int y, int width, int height, const std::wstring& value, HFONT font,
                          COLORREF color, UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
        label(dc, {x, y, x + width, y + height}, value.c_str(), font, color, flags);
    };
    const auto& model = state.snapshot.model;
    const auto screenCount = model.monitors.size();
    const auto groupCount = std::count_if(model.groups.begin(), model.groups.end(),
                                         [](const auto& group) { return group.members.size() > 1; });
    text(p(24), p(13), p(430), p(47), L"显示器", state.heading, c.text);
    text(p(26), p(61), p(550), p(24),
         std::to_wstring(screenCount) + L" 个显示器  ·  " + std::to_wstring(groupCount) + L" 个合并组",
         state.font, c.muted);
    rounded(dc, regions.topology, p(12), c.panel, c.border);
    rounded(dc, regions.inspector, p(12), c.panel, c.border);
    const int tx = regions.topology.left + p(18), ty = regions.topology.top;
    text(tx, ty + p(17), regions.topology.right - tx - p(130), p(28), L"显示器布局", state.section, c.text);
    text(tx, ty + p(48), regions.topology.right - tx - p(14), p(22),
         L"单击选中一组，按住 Ctrl 再选第二组。", state.detail, c.muted);
    rounded(dc, regions.viewport, p(8), c.canvas, c.border);
    const int canvasState = SaveDC(dc);
    if (canvasState) IntersectClipRect(dc, regions.viewport.left + p(5), regions.viewport.top + p(5),
                                      regions.viewport.right - p(5), regions.viewport.bottom - p(5));
    const auto inner = mapArea(state, regions.viewport);
    const auto mapRect = [&](fusion::Rect box) { return native(project(desktop, box, physical(inner))); };
    for (const auto& group : model.groups) {
        const bool selected = std::find(state.selected.begin(), state.selected.end(), group.id) != state.selected.end();
        auto groupRect = mapRect(group.bounds);
        if (!physical(groupRect).valid()) continue;
        const bool fused = group.members.size() > 1;
        rounded(dc, groupRect, p(8), selected ? c.selected : c.panel, selected || fused ? c.accent : c.border,
                selected ? p(2) : 1);
        for (const auto& id : group.members) {
            const auto* monitor = model.monitor(id);
            if (!monitor) continue;
            const auto screen = mapRect(monitor->bounds);
            const int width = screen.right - screen.left, height = screen.bottom - screen.top;
            if (width < p(28) || height < p(28)) continue;
            if (fused) {
                RECT member = screen;
                InflateRect(&member, -p(3), -p(3));
                rounded(dc, member, p(5), selected ? c.selected : c.panel, c.border);
            }
            const auto index = monitor - model.monitors.data() + 1;
            const auto badge = std::to_wstring(index);
            RECT pill{screen.left + p(10), screen.top + p(9), screen.left + p(37), screen.top + p(33)};
            rounded(dc, pill, p(5), selected ? c.accentFill : c.canvas, selected ? c.accent : c.border);
            label(dc, pill, badge.c_str(), state.detail, selected ? c.onAccent : c.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (width >= p(104) && height >= p(79)) {
                const auto kind = monitor->primary ? L"  ·  主屏" : monitor->internalHint ? L"  ·  内屏" : L"";
                text(screen.left + p(11), screen.top + p(40), width - p(22), p(20),
                     wide(monitor->label) + kind, state.font, c.text);
                text(screen.left + p(11), screen.top + p(61), width - p(22), p(18),
                     dimensions(monitor->bounds) + (monitor->dpi
                        ? L"  ·  " + std::to_wstring(MulDiv(monitor->dpi, 100, 96)) + L"%" : L""),
                     state.detail, c.muted);
            }
        }
    }
    if (state.selected.size() == 2) {
        const auto* a = model.group(state.selected[0]);
        const auto* b = model.group(state.selected[1]);
        if (a && b && fusion::canMerge(a->bounds, b->bounds)) {
            const auto l = mapRect(a->bounds), r = mapRect(b->bounds);
            if (a->bounds.right == b->bounds.left || b->bounds.right == a->bounds.left) {
                const auto x = std::max(l.left, r.left);
                line(dc, {x, l.top + p(4)}, {x, l.bottom - p(4)}, c.success, p(3));
            } else {
                const auto y = std::max(l.top, r.top);
                line(dc, {l.left + p(4), y}, {l.right - p(4), y}, c.success, p(3));
            }
        }
    }
    if (canvasState) RestoreDC(dc, canvasState);
    const int x = regions.inspector.left + p(18), y = regions.inspector.top;
    const int w = regions.inspector.right - x - p(18);
    const auto* group = state.selected.empty() ? nullptr : model.group(state.selected.front());
    text(x, y + p(17), w, p(27), L"选择详情", state.section, c.text);
    if (state.selected.size() == 2) {
        const auto* other = model.group(state.selected.back());
        const bool allowed = group && other && fusion::canMerge(group->bounds, other->bounds);
        const auto area = allowed ? prospectiveWorkArea(*group, *other, model) : fusion::WorkAreaResult{};
        text(x, y + p(63), w, p(26), allowed ? L"可以合并" : L"无法合并", state.section, allowed ? c.success : c.text);
        text(x, y + p(100), w, p(62), !allowed ? L"两组边缘必须完全对齐且长度相等。"
             : area.valid() ? L"合并后的可用工作区为 " + dimensions(area.area) + L"。"
             : L"共边处有任务栏或其他保留区域，合并后窗口跨屏将暂停。",
             state.font, c.muted, DT_WORDBREAK);
    } else if (group) {
        const auto area = fusion::computeGroupWorkArea(*group, model);
        const auto* monitor = group->members.size() == 1 ? model.monitor(group->members.front()) : nullptr;
        text(x, y + p(59), w, p(29), monitor ? wide(monitor->label) : L"合并组 · " + std::to_wstring(group->members.size()) + L" 屏",
             state.section, c.text);
        text(x, y + p(97), w, p(23), L"显示范围  " + dimensions(group->bounds), state.font, c.muted);
        text(x, y + p(124), w, p(23), area.valid() ? L"可用工作区  " + dimensions(area.area) : L"工作区被内部保留区域阻挡",
             state.font, c.muted);
        if (!group->enabled) text(x, y + p(151), w, p(20), L"此合并组已暂停", state.detail, c.muted);
    } else {
        text(x, y + p(62), w, p(27), L"尚未选择", state.section, c.text);
        text(x, y + p(100), w, p(48), L"选中一个显示器或合并组，即可查看尺寸和可用工作区。", state.font, c.muted, DT_WORDBREAK);
    }
    line(dc, {x, y + p(208)}, {x + w, y + p(208)}, c.border);
    text(x, y + p(212), w, p(20), L"窗口与任务栏", state.detail, c.muted);
    const auto drawShare = [&](int id, int offset) {
        const auto slider = GetDlgItem(state.window, id);
        const auto percentage = SendMessageW(slider, TBM_GETPOS, 0, 0) * fusion::monitorShareStep;
        const auto shareLabel = percentage ? std::to_wstring(percentage) + L"%" : L"0% · 始终触发";
        text(x, y + p(offset), w, p(20), L"最小单屏占比", state.detail, c.muted);
        text(x, y + p(offset), w, p(20), shareLabel, state.detail, IsWindowEnabled(slider) ? c.text : c.muted,
             DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
    };
    drawShare(kMaximizeShare, 348);
    drawShare(kFullscreenShare, 438);
    const auto shortcutLabel = !state.preview && (!state.hotkeyFuseReady || !state.hotkeyRestoreReady)
        ? L"快捷键冲突，可在「选项」修改"
        : L"键盘  Ctrl+Alt+" + std::wstring(1, static_cast<wchar_t>(state.profile.fuseKey)) +
          L" / Ctrl+Alt+" + std::wstring(1, static_cast<wchar_t>(state.profile.restoreKey));
    text(x, y + p(530), w, p(20), shortcutLabel, state.detail, c.muted);
    RECT status{p(24), client.bottom - p(49), client.right - p(24), client.bottom - p(17)};
    rounded(dc, status, p(7), c.canvas, c.border);
}

void paint(AppState& state, HDC target, RECT client) {
    if (client.right <= 0 || client.bottom <= 0) return;
    const auto buffer = CreateCompatibleDC(target);
    if (!buffer) return;
    const auto bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    if (!bitmap) { DeleteDC(buffer); return; }
    const auto old = SelectObject(buffer, bitmap);
    const auto background = CreateSolidBrush(state.colors.page);
    if (background) {
        FillRect(buffer, &client, background);
        DeleteObject(background);
    }
    drawWorkspace(state, buffer, client);
    BitBlt(target, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, old);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

bool hasLeaf(const fusion::MergeTree& tree, const std::set<std::string>& members) {
    if (tree.children.empty()) return members.contains(tree.leaf);
    return std::any_of(tree.children.begin(), tree.children.end(),
                       [&](const auto& child) { return hasLeaf(child, members); });
}

void changeGroups(AppState& state, int action) {
    if (!state.topologyReady || state.selected.empty()) return;
    auto& model = state.snapshot.model;
    std::set<std::string> members;
    for (const auto& id : state.selected)
        if (const auto* group = model.group(id)) members.insert(group->members.begin(), group->members.end());
    if (std::any_of(members.begin(), members.end(), [&](const auto& id) {
        const auto* monitor = model.monitor(id);
        return !monitor || !monitor->stableIdentity;
    })) {
        setStatus(state, L"显示区身份不明确。请选择具有唯一设备身份的扩展显示区。");
        return;
    }
    if (action == kMerge) {
        if (state.selected.size() != 2 || !model.mergeGroups(state.selected[0], state.selected[1])) return;
    } else {
        if (state.selected.size() != 1) return;
        const auto& id = state.selected.front();
        if (action == kGroupEnabled) {
            auto* group = model.group(id);
            if (!group || group->members.size() < 2) return;
            group->tree.enabled = group->enabled = !group->enabled;
            ++model.generation;
        } else if (!model.splitGroup(id, action == kSplitAll)) return;
    }
    state.controller.restoreAll(GetTickCount64());
    scheduleMotion(state);
    rebuildTargets(state);
    std::erase_if(state.profile.groups, [&](const auto& tree) { return hasLeaf(tree, members); });
    for (const auto& group : model.groups) {
        if (group.members.size() > 1 && hasLeaf(group.tree, members))
            state.profile.groups.push_back(group.tree);
    }
    if (action == kMerge) state.selected = {model.groups.back().id};
    else if (action != kGroupEnabled) state.selected.clear();
    updateSelection(state);
    if (state.selected.empty()) setStatus(state, L"已拆分所选组。");
    save(state);
    log(state, "groups edited");
}

NOTIFYICONDATAW trayData(HWND window) {
    NOTIFYICONDATAW item{};
    item.cbSize = sizeof(item);
    item.hWnd = window;
    item.uID = 1;
    item.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    item.uCallbackMessage = kTray;
    item.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(item.szTip, L"MonitorFusion");
    return item;
}

void installTray(AppState& state) {
    auto item = trayData(state.window);
    state.tray = Shell_NotifyIconW(NIM_ADD, &item) != FALSE;
    if (!state.tray) log(state, "tray registration failed");
}

bool startupEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        L"MonitorFusion", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool changeStartup() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG result{};
    if (startupEnabled()) result = RegDeleteValueW(key, L"MonitorFusion");
    else {
        std::wstring path(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length && length < path.size()) {
            path.resize(length);
            path = L"\"" + path + L"\" --tray";
            result = RegSetValueExW(key, L"MonitorFusion", 0, REG_SZ,
                reinterpret_cast<const BYTE*>(path.c_str()), static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)));
        } else result = ERROR_INVALID_DATA;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

void showOptions(AppState& state, POINT point, bool taskbarsOnly = false) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    if (!taskbarsOnly) {
        AppendMenuW(menu, MF_STRING, kShow, L"显示主窗口");
        AppendMenuW(menu, MF_STRING | (state.profile.enabled ? MF_CHECKED : 0), kEnabled, L"启用跨屏");
        AppendMenuW(menu, MF_STRING | (state.profile.automatic ? MF_CHECKED : 0) |
            (state.profile.enabled ? 0 : MF_GRAYED), kAutomatic, L"自动跨屏");
        AppendMenuW(menu, MF_STRING | (state.profile.automaticMaximize ? MF_CHECKED : 0) |
            (state.profile.enabled && state.profile.automatic ? 0 : MF_GRAYED),
            kAutomaticMaximize, L"自动跨屏最大化");
        AppendMenuW(menu, MF_STRING | (state.profile.verticalFullscreen ? MF_CHECKED : 0) |
            (state.profile.enabled ? 0 : MF_GRAYED), kVerticalFullscreen, L"竖向跨屏视频全屏");
    }
    std::vector<fusion::MonitorId> nativeChoices;
    if (const auto nativeMenu = taskbarsOnly ? menu : CreatePopupMenu()) {
        AppendMenuW(nativeMenu, MF_STRING, kTaskbar, L"打开 Windows 任务栏设置");
        AppendMenuW(nativeMenu, MF_STRING | (state.profile.hiddenNativeTaskbars.empty() ? MF_GRAYED : 0),
                    kRestoreNativeTaskbars, L"取消所有隐藏选择");
        AppendMenuW(nativeMenu, MF_SEPARATOR, 0, nullptr);
        const auto& monitors = state.snapshot.model.monitors;
        for (std::size_t i = 0; i < monitors.size() && nativeChoices.size() < 128; ++i) {
            const auto& monitor = monitors[i];
            if (monitor.primary || !monitor.stableIdentity) continue;
            const auto command = kFirstNativeMonitor + nativeChoices.size();
            const bool hidden = std::find(state.profile.hiddenNativeTaskbars.begin(),
                state.profile.hiddenNativeTaskbars.end(), monitor.id) != state.profile.hiddenNativeTaskbars.end();
            const auto label = L"隐藏 " + std::to_wstring(i + 1) + L" · " + wide(monitor.label);
            if (AppendMenuW(nativeMenu, MF_STRING | (hidden ? MF_CHECKED : 0), command, label.c_str()))
                nativeChoices.push_back(monitor.id);
        }
        if (nativeChoices.empty()) AppendMenuW(nativeMenu, MF_STRING | MF_GRAYED, 0, L"没有可识别的副屏");
        if (!taskbarsOnly && !AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(nativeMenu), L"原生副屏任务栏"))
            DestroyMenu(nativeMenu);
    }
    if (!taskbarsOnly) {
        AppendMenuW(menu, MF_STRING, kGroupEnabled, L"切换所选组是否启用");
        AppendMenuW(menu, MF_STRING, kSplitAll, L"将所选组拆为全部单屏");
        AppendMenuW(menu, MF_STRING, kRestoreAll, L"恢复全部受管理窗口");
        AppendMenuW(menu, MF_STRING, kPreferences, L"热键和应用筛选…");
        AppendMenuW(menu, MF_STRING | (startupEnabled() ? MF_CHECKED : 0), kStartup, L"登录时启动");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kClose, L"退出");
    }
    SetForegroundWindow(state.window);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                         point.x, point.y, 0, state.window, nullptr);
    DestroyMenu(menu);
    if (command >= kFirstNativeMonitor && command - kFirstNativeMonitor < nativeChoices.size() && !state.exiting) {
        const auto& id = nativeChoices[command - kFirstNativeMonitor];
        const auto* monitor = state.snapshot.model.monitor(id);
        if (state.topologyReady && monitor && monitor->stableIdentity && !monitor->primary) {
            auto& hidden = state.profile.hiddenNativeTaskbars;
            const bool hiding = std::erase(hidden, id) == 0;
            if (hiding) hidden.push_back(id);
            const auto result = syncTaskbars(state);
            if (result.failed) {
                log(state, "native secondary taskbar visibility request failed");
                setStatus(state, L"部分任务栏可见性请求失败。");
            } else if (state.preview)
                setStatus(state, L"界面预览 · 任务栏选择仅在预览中生效。");
            else if (hiding && !result.selected)
                setStatus(state, L"已保存隐藏选择。请先在 Windows 设置中启用所有显示器的任务栏。");
            else setStatus(state, hiding ? L"已应用原生任务栏隐藏选择。" : L"已取消此屏的任务栏隐藏选择。");
            save(state);
        }
    } else if (command && command < kFirstNativeMonitor) PostMessageW(state.window, WM_COMMAND, command, 0);
    PostMessageW(state.window, WM_NULL, 0, 0);
}

void showDisplayChoices(AppState& state, POINT point) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    std::vector<std::string> choices;
    const auto& model = state.snapshot.model;
    const auto generation = model.generation;
    for (const auto& group : model.groups) {
        const bool selected = std::find(state.selected.begin(), state.selected.end(), group.id) != state.selected.end();
        std::wstring label;
        for (const auto& id : group.members) {
            if (const auto* monitor = model.monitor(id)) {
                if (!label.empty()) label += L" + ";
                label += std::to_wstring(monitor - model.monitors.data() + 1) + L"  " + wide(monitor->label);
            }
        }
        if (AppendMenuW(menu, MF_STRING | (selected ? MF_CHECKED : 0), choices.size() + 1, label.c_str()))
            choices.push_back(group.id);
    }
    const auto clear = choices.size() + 1;
    if (!choices.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (state.selected.empty() ? MF_GRAYED : 0), clear, L"清除选择");
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x, point.y, 0, state.window, nullptr);
    DestroyMenu(menu);
    if (!command || state.exiting || generation != state.snapshot.model.generation) return;
    if (command == clear) {
        state.selected.clear();
        updateSelection(state);
    } else if (command <= choices.size()) chooseGroup(state, choices[command - 1], true);
}

void updateModeButton(AppState& state) {
    auto label = !state.profile.enabled ? L"自动跨屏 · 全局已暂停"
                : state.profile.automatic ? L"自动跨屏 · 已开启" : L"自动跨屏 · 已关闭";
    const auto button = GetDlgItem(state.window, kAutomatic);
    SetWindowTextW(button, label);
    EnableWindow(button, state.profile.enabled);
    const auto maximize = GetDlgItem(state.window, kAutomaticMaximize);
    SetWindowTextW(maximize, !state.profile.enabled || !state.profile.automatic
        ? L"自动跨屏最大化 · 已暂停"
        : state.profile.automaticMaximize ? L"自动跨屏最大化 · 已开启" : L"自动跨屏最大化 · 已关闭");
    EnableWindow(maximize, state.profile.enabled && state.profile.automatic);
    const auto maximizeSlider = GetDlgItem(state.window, kMaximizeShare);
    SendMessageW(maximizeSlider, TBM_SETPOS, TRUE, state.profile.minimumMaximizeShare / fusion::monitorShareStep);
    EnableWindow(maximizeSlider, state.profile.allowsAutomaticMaximize());
    const auto fullscreen = GetDlgItem(state.window, kVerticalFullscreen);
    SetWindowTextW(fullscreen, !state.profile.enabled ? L"竖向跨屏视频全屏 · 已暂停" :
        state.profile.verticalFullscreen ? L"竖向跨屏视频全屏 · 已开启" : L"竖向跨屏视频全屏 · 已关闭");
    EnableWindow(fullscreen, state.profile.enabled);
    const auto slider = GetDlgItem(state.window, kFullscreenShare);
    SendMessageW(slider, TBM_SETPOS, TRUE, state.profile.minimumFullscreenShare / fusion::monitorShareStep);
    EnableWindow(slider, state.profile.enabled && state.profile.verticalFullscreen);
    EnableWindow(GetDlgItem(state.window, kFuseRecent), state.profile.enabled);
    InvalidateRect(state.window, nullptr, FALSE);
}

void rememberRecent(AppState& state, HWND hwnd) {
    if (state.preview || !hwnd) return;
    const auto id = reinterpret_cast<fusion::WindowId>(hwnd);
    const auto view = state.backend.inspect(id);
    if (!view || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return;
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & (WS_THICKFRAME | WS_MAXIMIZEBOX)) != (WS_THICKFRAME | WS_MAXIMIZEBOX)) return;
    state.recentWindow = id;
    state.recentIdentity = view->identity;
}

void recentAction(AppState& state, bool restore) {
    if (state.preview) {
        setStatus(state, L"界面预览中不移动其他应用窗口。");
        return;
    }
    const auto id = state.recentWindow;
    const auto view = id ? state.backend.inspect(id) : std::nullopt;
    if (!view || view->identity != state.recentIdentity) {
        setStatus(state, L"请先切换到目标应用，再回到这里操作。");
        return;
    }
    const bool managed = state.controller.manages(id);
    if (restore) {
        if (!managed) { setStatus(state, L"最近的应用窗口没有由 MonitorFusion 放大。"); return; }
        setStatus(state, L"正在恢复最近的应用窗口…");
        state.controller.restore(id, GetTickCount64());
    } else {
        if (state.controller.managesCrossScreen(id)) {
            setStatus(state, L"最近的应用窗口已在跨屏管理中。"); return;
        }
        if (view->minimized || !state.backend.target(id)) {
            setStatus(state, L"最近的窗口不在可用合并组内，或应用无法跨屏。");
            return;
        }
        setStatus(state, L"正在将最近的应用窗口跨屏最大化…");
        state.controller.fuse(id, GetTickCount64());
    }
    scheduleMotion(state);
}

void hotkeys(AppState& state) {
    UnregisterHotKey(state.window, kHotkeyFuse);
    UnregisterHotKey(state.window, kHotkeyRestore);
    constexpr UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    state.hotkeyFuseReady = RegisterHotKey(state.window, kHotkeyFuse, modifiers, state.profile.fuseKey) != FALSE;
    state.hotkeyRestoreReady = RegisterHotKey(state.window, kHotkeyRestore, modifiers, state.profile.restoreKey) != FALSE;
    InvalidateRect(state.window, nullptr, FALSE);
    if (!state.hotkeyFuseReady || !state.hotkeyRestoreReady) {
        log(state, "hotkey conflict");
        setStatus(state, L"一个或多个快捷键注册失败。请从选项修改。");
    } else log(state, "hotkeys registered");
}

std::vector<std::string> readList(HWND dialog, int id) {
    wchar_t value[4096]{};
    GetDlgItemTextW(dialog, id, value, 4096);
    std::wstring remaining(value);
    std::vector<std::string> result;
    while (!remaining.empty()) {
        const auto separator = remaining.find(L';');
        auto entry = remaining.substr(0, separator);
        const auto start = entry.find_first_not_of(L" \t");
        if (start != std::wstring::npos) {
            entry = entry.substr(start, entry.find_last_not_of(L" \t") - start + 1);
            const auto count = static_cast<int>(entry.size());
            const auto size = WideCharToMultiByte(CP_UTF8, 0, entry.data(), count, nullptr, 0, nullptr, nullptr);
            std::string converted(size, '\0');
            WideCharToMultiByte(CP_UTF8, 0, entry.data(), count, converted.data(), size, nullptr, nullptr);
            result.push_back(std::move(converted));
        }
        if (separator == std::wstring::npos) break;
        remaining.erase(0, separator + 1);
    }
    return result;
}

INT_PTR CALLBACK preferences(HWND dialog, UINT message, WPARAM wParam, LPARAM parameter) {
    auto* profile = reinterpret_cast<fusion::Profile*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        profile = reinterpret_cast<fusion::Profile*>(parameter);
        SetWindowLongPtrW(dialog, DWLP_USER, parameter);
        SetDlgItemTextW(dialog, 301, std::wstring(1, static_cast<wchar_t>(profile->fuseKey)).c_str());
        SetDlgItemTextW(dialog, 302, std::wstring(1, static_cast<wchar_t>(profile->restoreKey)).c_str());
        const auto join = [](const auto& list) {
            std::wstring result;
            for (const auto& name : list) { if (!result.empty()) result += L"; "; result += wide(name); }
            return result;
        };
        SetDlgItemTextW(dialog, 303, join(profile->deny).c_str());
        SetDlgItemTextW(dialog, 304, join(profile->allow).c_str());
        return TRUE;
    }
    if (message != WM_COMMAND || !profile) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wParam) != IDOK) return FALSE;
    const auto key = [&](int id) -> unsigned {
        wchar_t buffer[4]{};
        if (GetDlgItemTextW(dialog, id, buffer, 4) != 1) return 0;
        auto value = buffer[0];
        if (value >= L'a' && value <= L'z') value -= L'a' - L'A';
        return (value >= L'A' && value <= L'Z') || (value >= L'0' && value <= L'9') ? value : 0;
    };
    const auto fuse = key(301), restore = key(302);
    if (!fuse || !restore || fuse == restore) {
        MessageBoxW(dialog, L"请输入两个不同的英文字母或数字。", L"MonitorFusion", MB_OK | MB_ICONWARNING);
        return TRUE;
    }
    profile->fuseKey = fuse;
    profile->restoreKey = restore;
    profile->deny = readList(dialog, 303);
    profile->allow = readList(dialog, 304);
    EndDialog(dialog, IDOK);
    return TRUE;
}

void beginExit(AppState& state) {
    if (state.exiting) return;
    state.exiting = true;
    syncTaskbars(state);
    state.controller.automatic = false;
    state.exitDeadline = GetTickCount64() + 1600;
    state.controller.restoreAll(GetTickCount64());
    scheduleMotion(state);
}

void scheduleTopology(AppState& state) {
    if (state.exiting) return;
    state.topologyReady = false;
    rebuildTargets(state);
    SetTimer(state.window, kTopologyTimer, 300, nullptr);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) { state = reinterpret_cast<AppState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams); state->window = hwnd; SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state)); }
    if (!state) return DefWindowProcW(hwnd, message, wParam, lParam);
    if (!state->preview && state->taskbarCreated && message == state->taskbarCreated) {
        installTray(*state);
        state->taskbars.restore();
        scheduleTopology(*state);
        return 0;
    }
    switch (message) {
    case WM_CREATE: {
        state->status = CreateWindowW(L"STATIC", L"正在读取显示器…", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_ENDELLIPSIS,
            0, 0, 0, 0, hwnd, controlId(kStatus), nullptr, nullptr);
        const struct { int id; const wchar_t* label; } buttons[] = {
            {kRefresh, L"刷新"}, {kDisplay, L"显示设置"}, {kOptions, L"选项"},
            {kSelectDisplay, L"选择显示器"}, {kMerge, L"合并"}, {kSplit, L"拆分"},
            {kNativeMenu, L"原生副屏任务栏"}, {kAutomatic, L"自动跨屏"},
            {kAutomaticMaximize, L"自动跨屏最大化"},
            {kVerticalFullscreen, L"竖向跨屏视频全屏"},
            {kFuseRecent, L"跨屏最近窗口"}, {kRestoreRecent, L"恢复最近窗口"}
        };
        for (const auto& button : buttons) {
            CreateWindowW(L"BUTTON", button.label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                0, 0, 0, 0, hwnd, controlId(button.id), nullptr, nullptr);
            if (button.id == kVerticalFullscreen || button.id == kAutomaticMaximize) {
                const bool maximize = button.id == kAutomaticMaximize;
                const auto slider = CreateWindowW(TRACKBAR_CLASSW, maximize ? L"最大化最小单屏占比（每档 5%）"
                    : L"视频全屏最小单屏占比（每档 5%）",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS, 0, 0, 0, 0,
                    hwnd, controlId(maximize ? kMaximizeShare : kFullscreenShare), nullptr, nullptr);
                if (!slider) return -1;
                SendMessageW(slider, TBM_SETRANGEMAX, TRUE, fusion::monitorShareMaximum / fusion::monitorShareStep);
                SendMessageW(slider, TBM_SETPAGESIZE, 0, 1);
            }
        }
        layout(*state, GetDpiForWindow(hwnd));
        state->backend.profile = &state->profile;
        state->backend.resolve = [state](HMONITOR monitor) -> std::optional<fusion::WindowTarget> {
            const auto found = state->targets.find(monitor);
            if (found == state->targets.end()) return {};
            return found->second;
        };
        state->backend.resolveSingleScreen = [state](HMONITOR monitor) -> std::optional<fusion::WindowTarget> {
            const auto found = state->singleScreenTargets.find(monitor);
            if (found == state->singleScreenTargets.end()) return {};
            return found->second;
        };
        state->backend.report = [state](const char* action, DWORD error) {
            log(*state, std::string(action) + " error=" + std::to_string(error));
            if (!state->exiting) setStatus(*state, L"窗口操作未能验证完成。详情见本地日志。");
        };
        state->backend.measure = [state](const char* action, std::uint64_t elapsed) {
            log(*state, std::string(action) + " elapsed_ms=" + std::to_string(elapsed));
            if (!state->exiting && std::string_view(action) == "fused rectangle verified")
                setStatus(*state, L"已完成窗口跨屏最大化。");
            else if (!state->exiting && std::string_view(action) == "single screen rectangle verified")
                setStatus(*state, L"已填满单屏，包含隐藏任务栏原来占用的区域。");
            else if (!state->exiting && std::string_view(action) == "fullscreen rectangle verified")
                setStatus(*state, L"全屏窗口已扩展至竖向合并组。");
            else if (!state->exiting && std::string_view(action) == "restoration verified")
                setStatus(*state, L"窗口已恢复。");
        };
        const auto loaded = state->preview ? fusion::ProfileLoad{} : fusion::loadProfile(state->profileFile);
        state->profile = loaded.profile;
        updateModeButton(*state);
        state->writable = loaded.status != fusion::ProfileStatus::Unsupported && loaded.status != fusion::ProfileStatus::IoError;
        if (state->preview) { refresh(*state); break; }
        rememberRecent(*state, GetForegroundWindow());
        state->taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        installTray(*state);
        state->eventsReady = state->events.start(hwnd);
        EnumWindows([](HWND window, LPARAM arg) -> BOOL {
            reinterpret_cast<AppState*>(arg)->controller.seed(reinterpret_cast<fusion::WindowId>(window));
            return TRUE;
        }, reinterpret_cast<LPARAM>(state));
        refresh(*state);
        if (!state->eventsReady) {
            setStatus(*state, L"窗口事件订阅失败。自动跨屏不可用。");
            log(*state, "WinEvent hooks failed");
        }
        if (state->tray) log(*state, "tray registered");
        if (!state->writable || loaded.status == fusion::ProfileStatus::Corrupt) {
            setStatus(*state, state->writable ? L"损坏的配置已备份，当前使用默认配置。"
                                             : L"配置版本不支持或无法读取。当前配置不可写。");
            log(*state, "profile read status=" + std::to_string(static_cast<int>(loaded.status)));
        }
        hotkeys(*state);
        break;
    }
    case WM_COMMAND: {
        if (state->exiting) break;
        const auto command = LOWORD(wParam);
        if (command == kMerge || command == kSplit || command == kSplitAll || command == kGroupEnabled)
            changeGroups(*state, command);
        else if (command == kRefresh) refresh(*state);
        else if (command == kTaskbar && !state->preview) {
            setStatus(*state, L"在 Windows 打开所有显示器的任务栏后，可在选项中逐屏隐藏。");
            ShellExecuteW(hwnd, L"open", L"ms-settings:taskbar", nullptr, nullptr, SW_SHOWNORMAL);
        } else if (command == kDisplay && !state->preview) ShellExecuteW(hwnd, L"open", L"ms-settings:display", nullptr, nullptr, SW_SHOWNORMAL);
        else if (command == kOptions || command == kNativeMenu || command == kSelectDisplay) {
            RECT button{};
            GetWindowRect(GetDlgItem(hwnd, command), &button);
            if (command == kSelectDisplay) showDisplayChoices(*state, {button.left, button.bottom});
            else showOptions(*state, {button.left, button.bottom}, command == kNativeMenu);
        } else if (command == kShow) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        } else if (command == kAutomatic || command == kAutomaticMaximize || command == kEnabled) {
            if (command != kEnabled && !state->profile.enabled) break;
            if (command == kAutomaticMaximize && !state->profile.automatic) break;
            const bool wasAutomatic = state->profile.allowsAutomaticMaximize();
            auto& enabled = command == kAutomaticMaximize ? state->profile.automaticMaximize :
                command == kAutomatic ? state->profile.automatic : state->profile.enabled;
            enabled = !enabled;
            if ((!enabled && command == kEnabled) ||
                (wasAutomatic && !state->profile.allowsAutomaticMaximize()))
                state->controller.restoreCrossScreen(GetTickCount64());
            if (!state->profile.enabled) state->controller.restoreFullscreen(GetTickCount64());
            rebuildTargets(*state);
            scheduleMotion(*state);
            updateModeButton(*state);
            const std::wstring name = command == kAutomaticMaximize ? L"自动跨屏最大化" :
                command == kAutomatic ? L"自动跨屏" : L"跨屏";
            setStatus(*state, name + (enabled ? L"已开启。" : L"已关闭。"));
            save(*state);
        } else if (command == kVerticalFullscreen && state->profile.enabled) {
            auto& enabled = state->profile.verticalFullscreen;
            enabled = !enabled;
            if (!enabled) state->controller.restoreFullscreen(GetTickCount64());
            rebuildTargets(*state);
            scheduleMotion(*state);
            updateModeButton(*state);
            setStatus(*state, enabled ? L"竖向跨屏视频全屏已开启。将窗口移到上下两屏，再进入播放器全屏。" :
                L"竖向跨屏视频全屏已关闭。");
            save(*state);
        } else if (command == kFuseRecent || command == kRestoreRecent) {
            recentAction(*state, command == kRestoreRecent);
        } else if (command == kRestoreAll) {
            state->controller.restoreAll(GetTickCount64());
            scheduleMotion(*state);
        } else if (command == kRestoreNativeTaskbars) {
            state->profile.hiddenNativeTaskbars.clear();
            syncTaskbars(*state);
            setStatus(*state, L"已取消所有原生任务栏隐藏选择。");
            save(*state);
        } else if (command == kClose) beginExit(*state);
        else if (command == kStartup && !state->preview) {
            if (!changeStartup()) setStatus(*state, L"无法更新登录时启动选项。");
        } else if (command == kPreferences && DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(300),
                       hwnd, preferences, reinterpret_cast<LPARAM>(&state->profile)) == IDOK) {
            state->controller.restoreAll(GetTickCount64());
            scheduleMotion(*state);
            setStatus(*state, L"已应用快捷键和应用筛选设置。");
            save(*state);
            if (!state->preview) hotkeys(*state);
        }
        break;
    }
    case WM_HSCROLL: {
        const auto slider = reinterpret_cast<HWND>(lParam);
        const auto id = slider ? GetDlgCtrlID(slider) : 0;
        if (!isShareSlider(id) || state->exiting) break;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (LOWORD(wParam) == TB_THUMBTRACK) return 0;
        const auto percent = static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0)) * fusion::monitorShareStep;
        const bool maximize = id == kMaximizeShare;
        auto& saved = maximize ? state->profile.minimumMaximizeShare : state->profile.minimumFullscreenShare;
        auto& active = maximize ? state->controller.minimumMaximizeShare : state->controller.minimumFullscreenShare;
        if (percent != saved) {
            saved = active = percent;
            const std::wstring action = maximize ? L"下一次自动跨屏最大化" : L"下一次进入全屏";
            setStatus(*state, percent ? action + L"时，每块屏幕上的窗口占比都须超过 " +
                std::to_wstring(percent) + L"%。" : action + L"时跳过占比检查。");
            save(*state);
        }
        return 0;
    }
    case kTray:
        if (lParam == WM_LBUTTONDBLCLK) SendMessageW(hwnd, WM_COMMAND, kShow, 0);
        else if (lParam == WM_RBUTTONUP) {
            POINT cursor{}; GetCursorPos(&cursor); showOptions(*state, cursor);
        }
        break;
    case WM_HOTKEY: {
        if (state->exiting) break;
        const auto id = reinterpret_cast<fusion::WindowId>(GetForegroundWindow());
        if (wParam == kHotkeyFuse) state->controller.toggle(id, GetTickCount64());
        else if (wParam == kHotkeyRestore) state->controller.restore(id, GetTickCount64());
        scheduleMotion(*state);
        break;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) {
            state->foregroundPending = true;
            scheduleMotion(*state);
            rememberRecent(*state, reinterpret_cast<HWND>(lParam));
        }
        break;
    case fusion::win32::WinEvents::message: {
        ++state->receivedEvents;
        const auto id = static_cast<fusion::WindowId>(wParam);
        const auto event = static_cast<fusion::WindowEvent>(lParam);
        if (event == fusion::WindowEvent::Foreground) {
            state->foregroundPending = true;
            rememberRecent(*state, reinterpret_cast<HWND>(id));
        }
        if (event == fusion::WindowEvent::Destroyed && id == state->recentWindow) {
            state->recentWindow = 0;
            state->recentIdentity = 0;
        }
        const bool observeForeground = state->controller.verticalFullscreen ||
            (state->controller.automatic && state->controller.minimumMaximizeShare > 0);
        if (event != fusion::WindowEvent::Changed || state->controller.tracksFullscreen(id) ||
            (observeForeground && reinterpret_cast<HWND>(id) == GetForegroundWindow())) {
            state->pendingEvents.erase(id);
            state->controller.event(id, event, GetTickCount64());
        } else if (state->pendingEvents.size() < 1024) state->pendingEvents.insert(id);
        scheduleMotion(*state);
        break;
    }
    case WM_TIMER:
        if (wParam == kTopologyTimer) {
            KillTimer(hwnd, kTopologyTimer);
            if (!state->exiting && !state->suspended) refresh(*state);
        } else if (wParam == kTaskbarTimer) {
            syncTaskbars(*state);
        } else if (wParam == kMotionTimer) {
            const auto now = GetTickCount64();
            const auto events = std::exchange(state->pendingEvents, {});
            state->coalescedEvents += events.size();
            for (const auto id : events) state->controller.event(id, fusion::WindowEvent::Changed, now);
            const auto foreground = GetForegroundWindow();
            const auto foregroundId = reinterpret_cast<fusion::WindowId>(state->backend.fullscreenInteractionWindow(foreground));
            const bool checkFullscreenFocus = std::exchange(state->foregroundPending, false) ||
                state->controller.pending() || events.contains(foregroundId) ||
                events.contains(reinterpret_cast<fusion::WindowId>(foreground));
            state->controller.tick(now);
            if (checkFullscreenFocus && !state->exiting) {
                state->controller.fullscreenForegroundChanged(foregroundId, now, state->backend.foregroundBounds(foreground));
            }
            if ((!state->controller.pending() && state->pendingEvents.empty() && !state->foregroundPending) ||
                (state->exiting && now >= state->exitDeadline)) {
                KillTimer(hwnd, kMotionTimer);
                state->motionInterval = 0;
                if (state->exiting) DestroyWindow(hwnd);
            } else scheduleMotion(*state);
        }
        break;
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        applyTheme(*state);
        break;
    case WM_SETTINGCHANGE: {
        applyTheme(*state);
        const auto category = reinterpret_cast<const wchar_t*>(lParam);
        if (!category || lstrcmpiW(category, L"ImmersiveColorSet") != 0) scheduleTopology(*state);
        break;
    }
    case WM_DISPLAYCHANGE: case WM_DEVICECHANGE:
        scheduleTopology(*state);
        break;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) {
            state->suspended = true;
            syncTaskbars(*state);
            rebuildTargets(*state);
            state->controller.restoreAll(GetTickCount64());
            scheduleMotion(*state);
        } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            state->suspended = false;
            scheduleTopology(*state);
        }
        return TRUE;
    case WM_DPICHANGED: {
        const auto& r = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout(*state, HIWORD(wParam));
        break;
    }
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) positionControls(*state);
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_GETMINMAXINFO: {
        const auto currentDpi = GetDpiForWindow(hwnd);
        const auto dpi = currentDpi ? currentDpi : state->dpi;
        RECT minimum{0, 0, MulDiv(810, dpi, 96), MulDiv(724, dpi, 96)};
        AdjustWindowRectExForDpi(&minimum, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT, dpi);
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {minimum.right - minimum.left, minimum.bottom - minimum.top};
        break;
    }
    case WM_DRAWITEM:
        if (const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam); item && item->CtlType == ODT_BUTTON) {
            drawButton(*state, *item);
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        if (const auto* info = reinterpret_cast<const NMHDR*>(lParam);
            info && isShareSlider(static_cast<int>(info->idFrom)) && info->code == NM_CUSTOMDRAW)
            return drawShareSlider(*state, *reinterpret_cast<const NMCUSTOMDRAW*>(lParam));
        break;
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const auto background = isShareSlider(GetDlgCtrlID(reinterpret_cast<HWND>(lParam)))
            ? state->colors.panel : state->colors.canvas;
        SetTextColor(dc, state->colors.muted);
        SetBkColor(dc, background);
        SetDCBrushColor(dc, background);
        return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: {
        RECT client{};
        GetClientRect(hwnd, &client);
        auto id = hitGroup(*state, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), client);
        if (!id.empty()) chooseGroup(*state, std::move(id),
            message == WM_RBUTTONDOWN || (wParam & (MK_CONTROL | MK_SHIFT)) != 0);
        break;
    }
    case WM_PAINT: {
        const auto start = std::chrono::steady_clock::now();
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(hwnd, &ps);
        RECT client{};
        GetClientRect(hwnd, &client);
        if (dc) paint(*state, dc, client);
        EndPaint(hwnd, &ps);
        ++state->paints;
        state->paintTime += std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start);
        break;
    }
    case WM_CLOSE:
        if (state->tray && !state->exiting) ShowWindow(hwnd, SW_HIDE);
        else beginExit(*state);
        break;
    case WM_ENDSESSION:
        if (wParam) state->controller.restoreAll(GetTickCount64());
        break;
    case WM_DESTROY: {
        state->events.stop();
        state->taskbars.restore();
        UnregisterHotKey(hwnd, kHotkeyFuse);
        UnregisterHotKey(hwnd, kHotkeyRestore);
        auto item = trayData(hwnd);
        if (state->tray) Shell_NotifyIconW(NIM_DELETE, &item);
        for (const auto font : {state->font, state->heading, state->section, state->detail})
            if (font) DeleteObject(font);
        log(*state, "metrics events=" + std::to_string(state->receivedEvents) +
            " merged_changes=" + std::to_string(state->coalescedEvents) +
            " refreshes=" + std::to_string(state->refreshes) +
            " resize_requests=" + std::to_string(state->backend.resizeRequests) +
            " paints=" + std::to_string(state->paints) +
            " paint_us=" + std::to_string(state->paintTime.count()));
        log(*state, "application exited");
        PostQuitMessage(0);
        break;
    }
    default: return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show) {
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    AppState state;
    const std::wstring_view arguments(commandLine);
    state.previewDark = arguments == L"--ui-preview-dark";
    state.preview = state.previewDark || arguments == L"--ui-preview";
    state.profileFile = fusion::profilePath();
    std::unique_ptr<void, decltype(&CloseHandle)> instanceLock(nullptr, CloseHandle);
    if (!state.preview) {
        if (state.profileFile.empty()) return 1;
        std::error_code error;
        std::filesystem::create_directories(state.profileFile.parent_path(), error);
        const auto lockPath = state.profileFile.parent_path() / L"instance.lock";
        const auto lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_SHARING_VIOLATION) return 1;
            if (const auto window = FindWindowW(L"MonitorFusionMainWindow", nullptr))
                PostMessageW(window, WM_COMMAND, kShow, 0);
            return 0;
        }
        instanceLock.reset(lock);
    }
    WNDCLASSW wc{}; wc.hInstance = instance; wc.lpfnWndProc = wndProc; wc.lpszClassName = state.preview ? L"MonitorFusionPreviewWindow" : L"MonitorFusionMainWindow"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1); RegisterClassW(&wc);
    const UINT dpi = GetDpiForSystem();
    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, state.preview ? L"MonitorFusion · 界面预览" : L"MonitorFusion", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1040, dpi, 96), MulDiv(796, dpi, 96), nullptr, nullptr, instance, &state);
    if (!hwnd) return 1;
    if (std::wstring_view(commandLine) != L"--tray" || !state.tray) {
        ShowWindow(hwnd, show); UpdateWindow(hwnd);
    }
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && (message.hwnd == hwnd || IsChild(hwnd, message.hwnd))) {
            if (message.wParam == VK_TAB) {
                if (const auto next = GetNextDlgTabItem(hwnd, GetFocus() == hwnd ? nullptr : GetFocus(),
                                                      (GetKeyState(VK_SHIFT) & 0x8000) != 0))
                    SetFocus(next);
                continue;
            }
            if (message.wParam == VK_RETURN && message.hwnd != hwnd &&
                !isShareSlider(GetDlgCtrlID(message.hwnd)) && IsWindowEnabled(message.hwnd)) {
                SendMessageW(message.hwnd, BM_CLICK, 0, 0);
                continue;
            }
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
