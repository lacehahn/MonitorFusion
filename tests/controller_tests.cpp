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
    std::optional<Rect> nativeFullscreenBounds;
    WindowId foregroundWindow{1}, lastResizedWindow{};
    WindowScope lastResizeScope{WindowScope::CrossScreen};
    Rect lastResize{};
    bool presentingFullscreen{};
    bool interactingWithFullscreen{};
    int captures{}, unmaxes{}, sizes{}, restores{}, forgotten{}, failures{};
    bool permitted{true}, available{true}, completed{}, minimized{}, rollback{};
    std::optional<WindowView> inspect(WindowId) override { return available ? std::optional(view) : std::nullopt; }
    std::optional<WindowTarget> target(WindowId) override { return area; }
    std::optional<WindowTarget> singleScreenTarget(WindowId) override { return singleArea; }
    std::optional<WindowTarget> fullscreenTarget(WindowId id, const WindowView& window) override {
        if (id != foregroundWindow || (nativeFullscreenBounds && window.visible != *nativeFullscreenBounds)) return {};
        return fullscreenArea;
    }
    bool isForegroundWindow(WindowId id) override { return id == foregroundWindow; }
    bool fullscreenPointerInteraction(WindowId, Rect) override { return interactingWithFullscreen; }
    int preservedPlacements{}, resumedPlacements{};
    bool capture(WindowId, bool preservePrevious, WindowScope) override {
        ++captures;
        if (preservePrevious) ++preservedPlacements;
        return true;
    }
    void resumePreviousPlacement(WindowId) override { ++resumedPlacements; }
    bool unmaximize(WindowId) override { ++unmaxes; return true; }
    bool resize(WindowId id, Rect requested, WindowScope scope) override {
        ++sizes;
        lastResizedWindow = id;
        lastResizeScope = scope;
        lastResize = requested;
        return permitted;
    }
    void setFullscreenPresentation(WindowId, bool active) override { presentingFullscreen = active; }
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

void fullscreenShareTests() {
    constexpr Rect fused{0, -700, 800, 300}, native{0, 0, 800, 320};
    Fake browser;
    browser.view = {1, normal, false, false, false};
    browser.area = WindowTarget{fused, 1};
    browser.fullscreenArea = WindowTarget{fused, 1, WindowScope::Fullscreen, true, {},
        std::make_shared<const std::vector<Rect>>(std::initializer_list<Rect>{{0, -700, 800, 0}, native})};
    browser.nativeFullscreenBounds = native;
    WindowController controller(browser);
    controller.generation = 1;
    controller.verticalFullscreen = true;
    controller.minimumFullscreenShare = 30;
    const auto change = [&](std::uint64_t now) { controller.event(1, WindowEvent::Changed, now); };
    controller.fuse(1, 0);
    browser.view.visible = fused;
    change(10);
    browser.view = {1, native, false, false, true};
    change(20);
    expect(browser.sizes == 1, "a share exactly at the threshold stays on one screen");
    controller.minimumFullscreenShare = 25;
    change(30);
    expect(browser.sizes == 1, "a lower threshold does not take over an existing native fullscreen session");
    browser.view = {1, fused, false, false, false};
    change(40);
    browser.view = {1, native, false, false, true};
    change(50);
    expect(browser.sizes == 2 && browser.lastResize == fused,
           "a share strictly above the threshold spans after the next fullscreen entry");
    browser.view.visible = fused;
    change(60);
    controller.minimumFullscreenShare = 50;
    browser.view.visible = native;
    change(70);
    controller.tick(94);
    expect(browser.sizes == 3, "a threshold change does not cancel an already accepted fullscreen session");
    browser.view = {1, fused, false, false, false};
    change(100);
    controller.tick(250);
    browser.view = {1, native, false, false, true};
    change(260);
    expect(browser.sizes == 3, "the maximum threshold rejects a new fullscreen entry");
    browser.view = {1, fused, false, false, false};
    change(270);
    controller.minimumFullscreenShare = 0;
    browser.fullscreenArea->monitorBounds.reset();
    browser.view = {1, native, false, false, true};
    change(280);
    expect(browser.sizes == 4, "zero skips the share check for a window already fused");
}

void ordinaryFullscreenShareTests() {
    constexpr Rect normalAcross{200, -200, 600, 200}, native{0, 0, 800, 600};
    constexpr Rect upper{0, -600, 800, 0}, fused{0, -600, 800, 560}, full{0, -600, 800, 600};
    Fake browser;
    browser.fullscreenArea = WindowTarget{fused, 1, WindowScope::Fullscreen, true, full,
        std::make_shared<const std::vector<Rect>>(std::initializer_list<Rect>{upper, native})};
    browser.nativeFullscreenBounds = native;
    WindowController controller(browser);
    controller.generation = 1;
    controller.verticalFullscreen = true;
    controller.minimumFullscreenShare = 10;
    const auto change = [&](std::uint64_t now) { controller.event(1, WindowEvent::Changed, now); };
    browser.view = {1, native, false, false, true};
    change(0);
    expect(browser.sizes == 0, "an already fullscreen window has no observed normal position");
    browser.view = {1, {200, -40, 600, 360}, false, false, false};
    controller.event(1, WindowEvent::MoveEnd, 10);
    browser.view = {1, native, false, false, true};
    change(20);
    expect(browser.sizes == 0, "a normal window with exactly ten percent above the seam stays on one monitor");
    browser.view = {1, normalAcross, false, false, false};
    controller.event(1, WindowEvent::MoveEnd, 30);
    browser.view = {1, native, false, false, true};
    change(40);
    expect(browser.sizes == 1 && browser.captures == 1 && browser.preservedPlacements == 0 &&
           browser.unmaxes == 0 && browser.lastResize == full,
           "a 50/50 non-maximized window enters cross-screen fullscreen at ten percent");
    browser.view.visible = full;
    change(50);
    browser.view = {1, normalAcross, false, false, false};
    change(60);
    controller.tick(210);
    expect(!controller.manages(1) && !browser.presentingFullscreen && browser.restores == 0 &&
           browser.view.visible == normalAcross, "native exit leaves the original unmaximized window in place");

    controller.minimumFullscreenShare = 0;
    browser.view = {1, normal, false, false, false};
    change(220);
    browser.view = {1, native, false, false, true};
    change(230);
    expect(browser.sizes == 2 && browser.lastResize == full,
           "zero accepts a fresh fullscreen transition inside a vertical group without checking overlap");
}

void automaticMaximizeShareTests() {
    constexpr Rect upper{0, -600, 800, 0}, lower{0, 0, 800, 600}, group{0, -600, 800, 600};
    Fake app;
    app.area = WindowTarget{group, 1, WindowScope::CrossScreen, true, {},
        std::make_shared<const std::vector<Rect>>(std::initializer_list<Rect>{upper, lower})};
    WindowController controller(app);
    controller.generation = 1;
    controller.automatic = true;
    controller.minimumMaximizeShare = 10;
    app.view = {1, {200, -40, 600, 360}, false, false, false};
    controller.event(1, WindowEvent::MoveEnd, 10);
    app.view = {1, lower, true, false, false};
    controller.event(1, WindowEvent::Changed, 20);
    expect(!controller.manages(1) && app.unmaxes == 0,
           "an ordinary window with exactly ten percent on one display stays maximized on one display");
    app.view = {1, {200, -200, 600, 200}, false, false, false};
    controller.event(1, WindowEvent::MoveEnd, 30);
    app.view = {1, lower, true, false, false};
    controller.event(1, WindowEvent::Changed, 40);
    expect(controller.managesCrossScreen(1) && app.unmaxes == 1,
           "automatic maximize uses the old 50/50 window rectangle instead of the new native maximized rectangle");
    controller.event(1, WindowEvent::Destroyed, 50);
    app.view = {2, normal, false, false, false};
    controller.fuse(1, 60);
    expect(app.sizes == 1 && app.lastResize == group, "manual fusion ignores the automatic threshold");

    controller.event(1, WindowEvent::Destroyed, 70);
    controller.minimumMaximizeShare = 0;
    app.view = {3, lower, true, false, false};
    controller.event(1, WindowEvent::Changed, 80);
    expect(controller.managesCrossScreen(1) && app.unmaxes == 2, "zero continues to allow automatic maximize from a single monitor");
}

void fullscreenInteractionTests() {
    constexpr Rect native{0, 0, 800, 600}, fused{0, -600, 800, 600}, fullscreen{0, -600, 800, 624};
    Fake browser;
    browser.view = {1, normal, false, false, false};
    browser.area = WindowTarget{fused, 1};
    browser.fullscreenArea = WindowTarget{fused, 1, WindowScope::Fullscreen, true, fullscreen};
    browser.nativeFullscreenBounds = native;
    WindowController controller(browser);
    controller.generation = 1;
    controller.verticalFullscreen = true;
    const auto change = [&](std::uint64_t now) { controller.event(1, WindowEvent::Changed, now); };
    controller.fuse(1, 0);
    browser.view.visible = fused;
    change(10);
    browser.view = {1, native, false, false, true};
    change(20);
    browser.view.visible = fullscreen;
    change(30);

    controller.fullscreenForegroundChanged(1, 31, Rect{20, 100, 600, 180});
    expect(browser.sizes == 2 && browser.presentingFullscreen, "the fullscreen player's own controls do not yield its area");
    for (unsigned reset = 0; reset < 3; ++reset) {
        const auto start = 60 + reset * 250;
        browser.view.visible = native;
        browser.interactingWithFullscreen = (reset == 0);
        change(start);
        expect(controller.tracksFullscreen(1), "one-monitor fallback is tracked for this window");
        if (browser.interactingWithFullscreen) {
            expect(browser.sizes == 3 && !controller.fastFullscreenCheck(),
                   "restore Chrome's bounds before the pending mouse release");
        } else {
            expect(controller.fastFullscreenCheck(), "exact native fallback requests fast observation");
            controller.tick(start + 23);
            expect(browser.sizes == 2 + reset, "observe the browser briefly before changing geometry");
            controller.tick(start + 24);
        }
        expect(!controller.fastFullscreenCheck() && browser.sizes == 3 + reset &&
               browser.lastResizeScope == WindowScope::Fullscreen &&
               browser.lastResize == fullscreen && browser.preservedPlacements == 1,
               "reapply fullscreen after the player falls back to one monitor");
        browser.view.visible = fullscreen;
        change(start + 180);
    }
    browser.view.visible = native;
    change(810);
    controller.tick(834);
    expect(browser.sizes == 5 && !browser.presentingFullscreen, "repeated native resets cannot cause an endless resize loop");

    browser.view = {1, fused, false, false, false};
    change(1000);
    browser.view = {1, native, false, false, true};
    change(1010);
    browser.view.visible = fullscreen;
    change(1020);
    browser.view = {1, native, false, false, true};
    change(1030);
    browser.view = {1, fused, false, false, false};
    change(1040);
    controller.tick(1054);
    expect(!controller.fastFullscreenCheck() && controller.pending() && browser.sizes == 6,
           "observing the native exit cancels fast recovery and preserves the normal exit settle time");
    browser.view = {1, native, false, false, true};
    change(1060);
    controller.tick(1200);
    change(1210);
    expect(browser.sizes == 6 && !browser.presentingFullscreen,
           "after the native style exits, a trailing one-monitor state cannot re-enter fullscreen");
}

int main() {
    fullscreenShareTests();
    ordinaryFullscreenShareTests();
    automaticMaximizeShareTests();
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
    single.verticalFullscreen = true;
    local.fullscreenArea = WindowTarget{work, 1, WindowScope::Fullscreen, true};
    local.view.borderless = true;
    local.view.visible = {0, 0, 400, 640};
    single.event(1, WindowEvent::Changed, 55);
    expect(local.sizes == 1 && local.preservedPlacements == 0, "fullscreen capture needs an observed foreground window");
    local.view.borderless = false;
    local.view.visible = screen;
    single.fuse(1, 60);
    expect(single.managesCrossScreen(1) && local.captures == 1 && local.sizes == 2,
           "manual cross-screen keeps original placement of single-screen window");
    expect(local.lastResizeScope == WindowScope::CrossScreen, "ordinary fusion uses ordinary positioning");

    Fake priority;
    priority.singleArea = WindowTarget{screen, 1, WindowScope::SingleScreen};
    WindowController automatic(priority);
    automatic.automatic = true;
    automatic.generation = 1;
    automatic.event(1, WindowEvent::Changed, 0);
    expect(automatic.managesCrossScreen(1), "automatic cross-screen takes precedence");

    const Rect nativeFullscreen{0, 0, 800, 600}, portraitGroup{0, -600, 800, 600};
    Fake direct;
    direct.area = WindowTarget{portraitGroup, 1};
    direct.fullscreenArea = WindowTarget{portraitGroup, 1, WindowScope::Fullscreen, true};
    direct.nativeFullscreenBounds = nativeFullscreen;
    direct.view = {1, normal, false, false, false};
    WindowController fullscreen(direct);
    fullscreen.generation = 1;
    fullscreen.automatic = true;
    fullscreen.verticalFullscreen = true;
    fullscreen.minimumFullscreenShare = 10;
    fullscreen.event(1, WindowEvent::Changed, 0);
    direct.view = {1, nativeFullscreen, false, false, true};
    fullscreen.event(1, WindowEvent::Changed, 10);
    expect(direct.sizes == 0 && !fullscreen.manages(1), "direct fullscreen stays on the native monitor");
    direct.view = {1, normal, false, false, false};
    fullscreen.fuse(1, 20);
    expect(direct.sizes == 1 && fullscreen.pending(), "waiting for cross-screen maximize verification");
    direct.view = {1, nativeFullscreen, false, false, true};
    fullscreen.event(1, WindowEvent::Changed, 30);
    fullscreen.tick(500);
    expect(direct.sizes == 1 && direct.restores == 0 && !fullscreen.manages(1),
           "fullscreen before cross-screen maximize finishes stays on the native monitor");

    Fake playing;
    const Rect groupWithTaskbarStrip{0, -600, 800, 624};
    playing.area = WindowTarget{portraitGroup, 1};
    playing.fullscreenArea = WindowTarget{portraitGroup, 1, WindowScope::Fullscreen, true, groupWithTaskbarStrip};
    playing.nativeFullscreenBounds = nativeFullscreen;
    WindowController player(playing);
    player.generation = 1;
    player.automatic = true;
    const auto playerChanged = [&](std::uint64_t now) { player.event(1, WindowEvent::Changed, now); };
    playerChanged(10);
    playing.view.zoomed = false;
    playerChanged(20);
    playing.view.visible = portraitGroup;
    playerChanged(30);
    expect(player.managesCrossScreen(1) && playing.sizes == 1 && playing.lastResize == portraitGroup &&
           !playing.presentingFullscreen, "ordinary cross-screen maximize reserves the visible taskbar");
    playing.view.visible = nativeFullscreen;
    playing.view.borderless = true;
    playerChanged(32);
    expect(playing.sizes == 1, "a verified cross-screen window stays native fullscreen when the switch is off");
    player.verticalFullscreen = true;
    playing.fullscreenArea->verticallyStacked = false;
    playerChanged(34);
    expect(playing.sizes == 1, "a verified horizontal or mixed group stays native fullscreen");
    playing.fullscreenArea->verticallyStacked = true;
    playing.fullscreenArea->work = {800, -600, 1600, 600};
    playerChanged(36);
    expect(playing.sizes == 1, "fullscreen may not move the window to a different merged group");
    playing.fullscreenArea->work = portraitGroup;
    playing.foregroundWindow = 2;
    player.event(2, WindowEvent::Changed, 37);
    playerChanged(38);
    expect(playing.sizes == 1 && !player.manages(2), "another window cannot inherit verified cross-screen maximize");
    playing.foregroundWindow = 1;
    playerChanged(40);
    expect(playing.sizes == 2 && playing.lastResizeScope == WindowScope::Fullscreen &&
           playing.preservedPlacements == 1 && player.pending() && playing.lastResizedWindow == 1 &&
           playing.lastResize == groupWithTaskbarStrip && !playing.presentingFullscreen,
           "video fullscreen expands the same already verified window");
    playing.view.visible = groupWithTaskbarStrip;
    playerChanged(50);
    expect(playing.presentingFullscreen, "verified fullscreen is presented above the taskbar");
    player.fullscreenForegroundChanged(2, 51, Rect{-800, -600, 0, 0});
    expect(playing.sizes == 2 && playing.presentingFullscreen,
           "a foreground window on another monitor does not expose the fullscreen taskbar");
    player.fullscreenForegroundChanged(2, 51, Rect{-800, -600, 1, 0});
    expect(playing.lastResize == portraitGroup && !playing.presentingFullscreen,
           "fullscreen yields the taskbar area to a foreground window overlapping the group");
    playing.view.visible = portraitGroup;
    playerChanged(52);
    player.fullscreenForegroundChanged(2, 53, Rect{-800, -600, 0, 0});
    expect(playing.lastResize == groupWithTaskbarStrip, "moving foreground focus outside the group fills it again");
    playing.view.visible = groupWithTaskbarStrip;
    playerChanged(54);
    expect(playing.presentingFullscreen, "returning foreground fullscreen is presented after verification");
    playing.available = false;
    playerChanged(56);
    player.fullscreenForegroundChanged(2, 57);
    player.tick(100);
    expect(player.manages(1) && player.pending() && playing.sizes == 4 && playing.forgotten == 0,
           "a temporarily hidden window during Esc retains its placement without another resize");
    playing.available = true;
    playing.view.visible = portraitGroup;
    playing.view.borderless = false;
    playerChanged(110);
    player.fullscreenForegroundChanged(1, 120);
    player.tick(200);
    expect(playing.sizes == 4 && playing.restores == 0 && playing.resumedPlacements == 0,
           "focus changes and retries leave the browser in charge while it is exiting fullscreen");
    player.tick(261);
    expect(player.managesCrossScreen(1) && playing.resumedPlacements == 1 && playing.restores == 0 &&
           !playing.presentingFullscreen,
           "leaving video fullscreen keeps the original maximize placement");
    playing.view = {1, nativeFullscreen, false, false, true};
    playerChanged(270);
    expect(playing.sizes == 5 && playing.preservedPlacements == 2, "the next video fullscreen is also detected");
    playing.view.visible = groupWithTaskbarStrip;
    playerChanged(280);
    player.verticalFullscreen = false;
    player.restoreFullscreen(290);
    expect(!playing.presentingFullscreen, "disabling fullscreen releases the taskbar immediately");
    playing.completed = true;
    playing.view.visible = nativeFullscreen;
    playerChanged(300);
    expect(player.managesCrossScreen(1) && playing.resumedPlacements == 2 && playing.restores == 1,
           "turning fullscreen off preserves the earlier maximize placement");
    playing.view = {1, portraitGroup, false, false, false};
    playerChanged(310);
    player.verticalFullscreen = true;
    playing.view = {1, nativeFullscreen, false, false, true};
    playerChanged(320);
    player.tick(700);
    player.tick(1900);
    expect(playing.rollback && playing.sizes == 7 && playing.restores == 2 &&
           playing.lastResizeScope == WindowScope::Fullscreen, "fullscreen refusal rolls back after one retry");
    playerChanged(1910);
    playerChanged(1920);
    expect(player.managesCrossScreen(1) && playing.sizes == 7, "duplicate events after rollback do not retry fullscreen");
    playing.view = {1, portraitGroup, false, false, false};
    playerChanged(1930);
    player.restore(1, 1940);
    expect(playing.restores == 3, "restore still works after returning to the ordinary window");
    fullscreenInteractionTests();
}
