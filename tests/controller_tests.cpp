#include "controller/window_controller.h"

#include <cstdlib>
#include <iostream>

using namespace fusion;
constexpr Rect normal{10, 10, 100, 100}, work{0, 0, 800, 600};
struct Fake : WindowPort {
    WindowView view{1, normal, true, false};
    WindowTarget area{work, 1};
    std::optional<WindowTarget> singleArea;
    std::optional<WindowTarget> fullscreenArea;
    int captures{}, unmaxes{}, sizes{}, restores{}, forgotten{}, failures{};
    bool permitted{true}, completed{}, minimized{}, rollback{};
    std::optional<WindowView> inspect(WindowId) override { return view; }
    std::optional<WindowTarget> target(WindowId) override { return area; }
    std::optional<WindowTarget> singleScreenTarget(WindowId) override { return singleArea; }
    std::optional<WindowTarget> fullscreenTarget(WindowId, const WindowView&) override { return fullscreenArea; }
    bool capture(WindowId) override { ++captures; return true; }
    bool unmaximize(WindowId) override { ++unmaxes; return true; }
    bool resize(WindowId, Rect) override { ++sizes; return permitted; }
    bool restore(WindowId, bool min, bool failed) override {
        ++restores; minimized = min; rollback = failed; return true;
    }
    bool restored(WindowId, bool, bool) override { return completed; }
    void forget(WindowId) override { ++forgotten; }
    void failure(const char*) override { ++failures; }
};

void expect(bool pass, const char* message) {
    if (!pass) { std::cerr << message << '\n'; std::exit(1); }
}

int main() {
    Fake fake;
    WindowController controller(fake);
    controller.generation = 1;
    controller.automatic = true;
    const auto change = [&](std::uint64_t now) { controller.event(1, WindowEvent::Changed, now); };
    controller.seed(1);
    change(0);
    expect(fake.captures == 0, "startup maximized is untouched");
    fake.view.zoomed = false; change(10);
    fake.view.zoomed = true; change(20); change(30);
    expect(fake.unmaxes == 1 && fake.sizes == 0, "restore request before resize");
    fake.view.zoomed = false;
    change(40); change(50);
    expect(fake.sizes == 1 && controller.pending(), "resize request needs acknowledgement");
    fake.view.visible = work; change(60); change(70);
    expect(!controller.pending() && fake.sizes == 1, "no recursive resize");
    fake.view.minimized = true; change(80);
    fake.view.minimized = false; fake.view.visible = normal; change(90);
    expect(fake.sizes == 2, "restore fusion after minimizing");
    fake.view.visible = work; change(100);
    fake.view.zoomed = true; change(110);
    expect(fake.restores == 1 && controller.pending(), "second native maximize requests original");
    fake.view.zoomed = false; fake.completed = true; change(120);
    expect(fake.forgotten == 1, "restore verified");
    fake.view.zoomed = true; change(121);
    expect(fake.unmaxes == 2, "fresh maximize immediately after verified normal restoration");
    controller.event(1, WindowEvent::Destroyed, 122);
    fake.view.zoomed = false;
    fake.completed = false;
    fake.view.visible = normal;
    controller.toggle(1, 200);
    controller.tick(600);
    controller.tick(1800);
    expect(fake.sizes == 4 && fake.rollback && fake.failures == 1, "bounded retry and timeout");
    controller.event(1, WindowEvent::Destroyed, 1801);
    fake.view.identity = 2; fake.permitted = false;
    controller.toggle(1, 2000);
    expect(fake.rollback && fake.restores == 3, "failed resize rolls back for new identity");
    fake.completed = true; controller.tick(2005);
    fake.permitted = true; fake.completed = false;
    controller.toggle(1, 2100);
    fake.view.minimized = true;
    controller.generation = 2; controller.restoreAll(2200);
    expect(fake.minimized && !fake.rollback, "topology restoration preserves minimization");
    fake.completed = true; controller.tick(2210);
    fake.view.minimized = false; fake.area.generation = 2;
    controller.toggle(1, 2300);
    controller.event(1, WindowEvent::MoveStart, 2310);
    expect(!controller.pending() && fake.restores == 4, "manual movement relinquishes ownership");
    controller.event(1, WindowEvent::MoveEnd, 2320);
    controller.automatic = false;
    controller.fuse(1, 2400);
    expect(controller.manages(1), "explicit fuse shortcut works with automatic off");
    const auto requests = fake.sizes;
    controller.fuse(1, 2410);
    expect(fake.sizes == requests && fake.restores == 4, "fuse shortcut does not toggle restore");
    controller.restore(1, 2420);
    expect(fake.restores == 5, "separate restore shortcut");

    Fake local;
    WindowController single(local);
    single.generation = 1;
    const Rect screen{0, 0, 400, 600};
    single.event(1, WindowEvent::Changed, 0);
    expect(!single.manages(1) && local.captures == 0, "no adjustment for an unverified screen");
    local.view.zoomed = false;
    single.event(1, WindowEvent::Changed, 10);
    local.view.zoomed = true;
    local.singleArea = WindowTarget{screen, 1, WindowScope::SingleScreen};
    single.event(1, WindowEvent::Changed, 20);
    expect(single.manages(1) && !single.managesCrossScreen(1) && local.unmaxes == 1,
           "single screen fills even with automatic cross-screen off");
    local.view.zoomed = false;
    single.event(1, WindowEvent::Changed, 30);
    local.view.visible = screen;
    single.event(1, WindowEvent::Changed, 40);
    single.restoreCrossScreen(50);
    expect(local.restores == 0 && single.manages(1), "pause cross-screen leaves single-screen window");
    single.fuse(1, 60);
    expect(single.managesCrossScreen(1) && local.captures == 1 && local.sizes == 2,
           "manual cross-screen keeps original placement of single-screen window");

    Fake priority;
    priority.singleArea = WindowTarget{screen, 1, WindowScope::SingleScreen};
    WindowController automatic(priority);
    automatic.automatic = true;
    automatic.generation = 1;
    automatic.event(1, WindowEvent::Changed, 0);
    expect(automatic.managesCrossScreen(1), "automatic cross-screen takes precedence");

    Fake media;
    const Rect nativeFullscreen{0, 0, 800, 600}, portraitGroup{0, -600, 800, 600};
    media.view = {1, nativeFullscreen, false, false, true};
    media.fullscreenArea = WindowTarget{portraitGroup, 1, WindowScope::Fullscreen, true};
    WindowController fullscreen(media);
    fullscreen.generation = 1;
    const auto mediaChanged = [&](std::uint64_t now) { fullscreen.event(1, WindowEvent::Changed, now); };
    mediaChanged(0);
    expect(media.sizes == 0, "fullscreen expansion is opt-in");
    fullscreen.verticalFullscreen = true;
    media.fullscreenArea->verticallyStacked = false;
    mediaChanged(10);
    media.fullscreenArea->verticallyStacked = true;
    media.fullscreenArea->work = {0, 0, 1600, 600};
    mediaChanged(20);
    expect(media.sizes == 0, "fullscreen requires a vertically stacked portrait work area");
    media.fullscreenArea->work = portraitGroup;
    mediaChanged(30);
    expect(media.sizes == 1 && media.unmaxes == 0 && fullscreen.pending(),
           "borderless fullscreen expands without native unmaximize");
    media.view.visible = portraitGroup;
    mediaChanged(40);
    fullscreen.restoreCrossScreen(50);
    expect(media.restores == 0 && fullscreen.manages(1) && !fullscreen.pending(),
           "automatic maximize pause leaves verified fullscreen alone");
    media.view.visible = nativeFullscreen;
    mediaChanged(60);
    mediaChanged(70);
    expect(!fullscreen.manages(1) && media.sizes == 1 && media.restores == 0,
           "returning to single-monitor fullscreen does not fight the app");
    media.view.visible = normal;
    media.view.borderless = false;
    mediaChanged(80);
    media.view = {1, nativeFullscreen, false, false, true};
    mediaChanged(90);
    media.view.visible = portraitGroup;
    mediaChanged(100);
    fullscreen.verticalFullscreen = false;
    fullscreen.restoreFullscreen(110);
    expect(media.restores == 1 && fullscreen.pending(), "disabling fullscreen restores original placement");
    media.completed = true;
    media.view.visible = nativeFullscreen;
    mediaChanged(120);
    expect(!fullscreen.manages(1), "fullscreen restoration is verified");

    fullscreen.verticalFullscreen = true;
    fullscreen.event(1, WindowEvent::Destroyed, 130);
    media.view.identity = 2;
    media.completed = false;
    mediaChanged(140);
    fullscreen.tick(500);
    fullscreen.tick(1700);
    expect(media.rollback && media.sizes == 4 && media.restores == 2,
           "fullscreen resize refusal rolls back after one retry");
    media.completed = true;
    mediaChanged(1710);
    mediaChanged(1720);
    expect(!fullscreen.manages(1) && media.sizes == 4, "failed fullscreen is not retried on duplicate events");
}
