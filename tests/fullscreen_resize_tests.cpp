#include "platform/win32/window_backend.h"

#include <cstdio>

namespace {
constexpr int singleHeight = 100;
constexpr int doubleHeight = singleHeight * 2;
constexpr wchar_t className[] = L"MonitorFusionFullscreenResizeTest";
int notifiedHeight{};

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_WINDOWPOSCHANGING) {
        // 模拟播放器在调整位置之前把全屏高度限制到原显示器。
        auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
        if (!(position.flags & SWP_NOSIZE) && position.cy > singleHeight) position.cy = singleHeight;
    } else if (message == WM_WINDOWPOSCHANGED) {
        const auto& position = *reinterpret_cast<const WINDOWPOS*>(lParam);
        if (!(position.flags & SWP_NOSIZE)) notifiedHeight = position.cy;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool hasHeight(HWND window, int height) {
    RECT bounds{};
    return GetWindowRect(window, &bounds) && bounds.bottom - bounds.top == height;
}
}

int main() {
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return 1;
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = windowProcedure;
    type.hInstance = instance;
    type.lpszClassName = className;
    if (!RegisterClassW(&type)) return 1;
    const auto window = CreateWindowW(className, L"", WS_POPUP, 0, 0, 100, singleHeight,
                                     nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    fusion::win32::WindowBackend backend;
    const auto id = reinterpret_cast<fusion::WindowId>(window);
    const fusion::Rect target{0, 0, 100, doubleHeight};
    const bool ordinary = backend.resize(id, target, fusion::WindowScope::CrossScreen) &&
                          hasHeight(window, singleHeight);
    const bool requested = backend.resize(id, target, fusion::WindowScope::Fullscreen);
    const bool expanded = hasHeight(window, doubleHeight);
    const auto restoredStyle = SetWindowLongPtrW(window, GWL_STYLE, WS_CAPTION | WS_THICKFRAME);
    const bool stopped = restoredStyle && !backend.resize(id, target, fusion::WindowScope::Fullscreen);
    DestroyWindow(window);
    if (!ordinary || !requested || !expanded || !stopped || notifiedHeight != doubleHeight) {
        std::fprintf(stderr, "Resize results: ordinary=%d, fullscreen request=%d, expanded=%d, stopped=%d, notified height=%d\n",
                     ordinary, requested, expanded, stopped, notifiedHeight);
        return 1;
    }
}
