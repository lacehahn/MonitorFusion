#pragma once

#include <windows.h>

namespace fusion::ui {

struct Palette {
    COLORREF page, panel, canvas, border, text, muted, accent, accentFill, onAccent, selected, success, buttonPressed;
    bool dark{}, contrast{};
};

inline Palette palette(bool previewDark = false) {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        const auto window = GetSysColor(COLOR_WINDOW), text = GetSysColor(COLOR_WINDOWTEXT);
        const auto accent = GetSysColor(COLOR_HIGHLIGHT), onAccent = GetSysColor(COLOR_HIGHLIGHTTEXT);
        return {window, window, window, text, text, text, accent, accent, onAccent,
                window, text, window, false, true};
    }
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    if (previewDark || !light)
        return {RGB(31,31,34), RGB(39,40,44), RGB(33,35,40), RGB(67,69,76), RGB(245,246,249), RGB(181,185,195),
                RGB(113,182,255), RGB(113,182,255), RGB(14,29,49), RGB(40,62,89), RGB(106,214,157), RGB(50,66,87), true};
    return {RGB(243,244,248), RGB(255,255,255), RGB(247,249,253), RGB(216,222,231), RGB(28,37,51), RGB(81,93,113),
            RGB(0,90,158), RGB(0,95,184), RGB(255,255,255), RGB(228,240,255), RGB(21,112,68), RGB(227,235,247), false};
}

inline HFONT createFont(UINT dpi, int height, int weight) {
    LOGFONTW info{};
    info.lfHeight = -MulDiv(height, static_cast<int>(dpi), 96);
    info.lfWeight = weight;
    info.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(info.lfFaceName, L"Segoe UI Variable Text", LF_FACESIZE);
    return CreateFontIndirectW(&info);
}

inline void rounded(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF outline, int thickness = 1) {
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    const auto pen = CreatePen(PS_SOLID, thickness, outline);
    const auto brush = CreateSolidBrush(fill);
    if (pen && brush) {
        const auto oldPen = SelectObject(dc, pen);
        const auto oldBrush = SelectObject(dc, brush);
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
    }
    if (brush) DeleteObject(brush);
    if (pen) DeleteObject(pen);
}

inline void label(HDC dc, RECT rect, const wchar_t* text, HFONT font, COLORREF color, UINT flags) {
    if (rect.left >= rect.right || rect.top >= rect.bottom) return;
    const auto old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    const auto oldColor = SetTextColor(dc, color);
    const auto oldMode = SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &rect, flags | DT_NOPREFIX);
    SetBkMode(dc, oldMode);
    SetTextColor(dc, oldColor);
    SelectObject(dc, old);
}

inline void line(HDC dc, POINT start, POINT end, COLORREF color, int width = 1) {
    const auto pen = CreatePen(PS_SOLID, width, color);
    if (!pen) return;
    const auto old = SelectObject(dc, pen);
    MoveToEx(dc, start.x, start.y, nullptr);
    LineTo(dc, end.x, end.y);
    SelectObject(dc, old);
    DeleteObject(pen);
}

} // namespace fusion::ui
