#pragma once
#include "../Core/Types.h"
#include <cmath>

namespace TN {

// Charte TN v2 « TN Bibliothèque » palette (see C:\Dev\TN-STYLE.md).
struct ThemePalette {
    bool     isDark = false;
    COLORREF bg;            // BgBrush        canvas
    COLORREF panel;         // PanelBrush     panels / cards
    COLORREF panelAlt;      // PanelAltBrush  preview areas
    COLORREF panelHover;    // list / row hover
    COLORREF text;          // TextBrush
    COLORREF muted;         // MutedBrush
    COLORREF border;        // table / control lines
    COLORREF borderStrong;
    COLORREF cardBorder;    // CardBorderBrush
    COLORREF pill;          // PillBrush       secondary buttons, segments
    COLORREF pillHover;     // PillHoverBrush
    COLORREF accent;        // AccentBrush (customizable)
    COLORREF accentHover;   // accent darkened 18 % (12 % dark)
    COLORREF accentSoft;    // 13 % accent over panel (28 % dark)
    COLORREF accentText;    // white / black picked by WCAG contrast
    COLORREF banner;        // BannerBrush (customizable, default = PanelAlt)
    COLORREF bannerText;
    COLORREF bannerMuted;
    COLORREF bannerLine;
    COLORREF bannerHover;
    bool     bannerIsDefault = true;
    COLORREF success;
    COLORREF warning;
    COLORREF danger;
    COLORREF dangerSoft;
    COLORREF tnOrange;      // TechNapa orange #ea670c

    static ThemePalette Light() {
        ThemePalette p;
        p.isDark       = false;
        p.bg           = RGB(0xEE, 0xF1, 0xF5);
        p.panel        = RGB(0xFF, 0xFF, 0xFF);
        p.panelAlt     = RGB(0xF5, 0xF7, 0xFA);
        p.panelHover   = RGB(0xEA, 0xEE, 0xF4);
        p.text         = RGB(0x1C, 0x24, 0x30);
        p.muted        = RGB(0x5C, 0x68, 0x78);
        p.border       = RGB(0xD4, 0xDC, 0xE6);
        p.borderStrong = RGB(0xB8, 0xC4, 0xD4);
        p.cardBorder   = RGB(0xE3, 0xE8, 0xEF);
        p.pill         = RGB(0xF0, 0xF2, 0xF5);
        p.pillHover    = RGB(0xE3, 0xE7, 0xED);
        p.accent       = RGB(0x0F, 0x62, 0xFE);
        p.success      = RGB(0x19, 0x80, 0x38);
        p.warning      = RGB(0xEA, 0x67, 0x0C);
        p.danger       = RGB(0xDA, 0x1E, 0x28);
        p.dangerSoft   = RGB(0xFF, 0xEB, 0xEC);
        p.tnOrange     = RGB(0xEA, 0x67, 0x0C);
        return p;
    }

    static ThemePalette Dark() {
        ThemePalette p;
        p.isDark       = true;
        p.bg           = RGB(0x16, 0x19, 0x1E);
        p.panel        = RGB(0x20, 0x25, 0x2D);
        p.panelAlt     = RGB(0x1B, 0x1F, 0x26);
        p.panelHover   = RGB(0x2A, 0x31, 0x3C);
        p.text         = RGB(0xE6, 0xEC, 0xF5);
        p.muted        = RGB(0x94, 0xA3, 0xB8);
        p.border       = RGB(0x34, 0x3C, 0x4A);
        p.borderStrong = RGB(0x48, 0x52, 0x64);
        p.cardBorder   = RGB(0x2E, 0x37, 0x44);
        p.pill         = RGB(0x2A, 0x30, 0x3A);
        p.pillHover    = RGB(0x35, 0x3C, 0x48);
        p.accent       = RGB(0x3B, 0x82, 0xF6);
        p.success      = RGB(0x22, 0xC5, 0x5E);
        p.warning      = RGB(0xF9, 0x73, 0x16);
        p.danger       = RGB(0xEF, 0x44, 0x44);
        p.dangerSoft   = RGB(0x44, 0x1A, 0x1E);
        p.tnOrange     = RGB(0xEA, 0x67, 0x0C);
        return p;
    }

    // ---- color helpers -------------------------------------------------
    static COLORREF Mix(COLORREF base, COLORREF over, double t) {
        auto ch = [&](int a, int b) { return (BYTE)std::lround(a + (b - a) * t); };
        return RGB(ch(GetRValue(base), GetRValue(over)), ch(GetGValue(base), GetGValue(over)), ch(GetBValue(base), GetBValue(over)));
    }
    static COLORREF Darken(COLORREF c, double t)  { return Mix(c, RGB(0, 0, 0), t); }
    static COLORREF Lighten(COLORREF c, double t) { return Mix(c, RGB(255, 255, 255), t); }

    static double Luminance(COLORREF c) {
        auto lin = [](int v) {
            double s = v / 255.0;
            return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * lin(GetRValue(c)) + 0.7152 * lin(GetGValue(c)) + 0.0722 * lin(GetBValue(c));
    }
    static bool IsDarkColor(COLORREF c) { return Luminance(c) < 0.18; }

    // White or black text, whichever has the better WCAG contrast ratio on c
    static COLORREF ContrastText(COLORREF c) {
        double l = Luminance(c);
        double withWhite = 1.05 / (l + 0.05);
        double withBlack = (l + 0.05) / 0.05;
        return withWhite >= withBlack ? RGB(255, 255, 255) : RGB(0, 0, 0);
    }

    // Theme + user contrast colors (empty / invalid hex = theme default), with derived tints
    static ThemePalette Build(bool dark, const std::wstring& accentHex, const std::wstring& bannerHex) {
        ThemePalette p = dark ? Dark() : Light();
        COLORREF c = 0;
        if (ParseHexColor(accentHex, c)) p.accent = c;
        p.accentHover = Darken(p.accent, dark ? 0.12 : 0.18);
        p.accentSoft  = Mix(p.panel, p.accent, dark ? 0.28 : 0.13);
        p.accentText  = ContrastText(p.accent);

        if (ParseHexColor(bannerHex, c)) {
            p.bannerIsDefault = false;
            p.banner      = c;
            p.bannerText  = ContrastText(c);
            p.bannerMuted = Mix(c, p.bannerText, 0.72);
            bool darkBanner = IsDarkColor(c);
            p.bannerLine  = darkBanner ? Lighten(c, 0.10) : Darken(c, 0.10);
            p.bannerHover = darkBanner ? Lighten(c, 0.12) : Darken(c, 0.12);
        } else {
            p.bannerIsDefault = true;
            p.banner      = p.panelAlt;
            p.bannerText  = p.text;
            p.bannerMuted = p.muted;
            p.bannerLine  = p.cardBorder;
            p.bannerHover = dark ? Lighten(p.panelAlt, 0.12) : Darken(p.panelAlt, 0.12);
        }
        return p;
    }

    static ThemePalette FromSettings(const AppSettings& s) {
        return Build(s.darkTheme, s.accentColor, s.bannerColor);
    }
};

inline Gdiplus::Color ToGdip(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

// UI font family: Segoe UI Variable Text (Windows 11) with Segoe UI fallback.
// semibold = dedicated semibold family (charte: titles in semibold, never heavy bold).
inline const wchar_t* UiFontFamily(bool semibold = false) {
    static const wchar_t* regular = nullptr;
    static const wchar_t* semi = nullptr;
    if (!regular) {
        auto available = [](const wchar_t* name) {
            Gdiplus::FontFamily ff(name);
            return ff.GetLastStatus() == Gdiplus::Ok && ff.IsAvailable();
        };
        bool variable = available(L"Segoe UI Variable Text") && available(L"Segoe UI Variable Text Semibold");
        regular = variable ? L"Segoe UI Variable Text" : L"Segoe UI";
        semi    = variable ? L"Segoe UI Variable Text Semibold" : (available(L"Segoe UI Semibold") ? L"Segoe UI Semibold" : L"Segoe UI");
    }
    return semibold ? semi : regular;
}

// Draw TechNapa Logo (Orange Gear #ea670c + 3D Cube) using GDI+
inline void DrawTechNapaLogo(Gdiplus::Graphics& g, float cx, float cy, float radius, const ThemePalette& theme) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::Color orange = ToGdip(theme.tnOrange);
    Gdiplus::SolidBrush orangeBrush(orange);
    Gdiplus::Pen orangePen(orange, radius * 0.22f);

    for (int i = 0; i < 8; ++i) {
        Gdiplus::GraphicsState st = g.Save();
        g.TranslateTransform(cx, cy);
        g.RotateTransform(i * 45.0f);
        float tw = radius * 0.28f;
        float th = radius * 0.34f;
        float tr = radius * 0.84f;
        g.FillRectangle(&orangeBrush, -tw * 0.5f, -tr - th * 0.45f, tw, th);
        g.Restore(st);
    }

    float ringR = radius * 0.78f;
    g.DrawEllipse(&orangePen, cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f);

    float cr = radius * 0.54f;
    float dx = cr * 0.866f;
    float dy = cr * 0.5f;

    Gdiplus::PointF pTop[4]   = { {cx, cy - cr}, {cx + dx, cy - dy}, {cx, cy}, {cx - dx, cy - dy} };
    Gdiplus::PointF pLeft[4]  = { {cx - dx, cy - dy}, {cx, cy}, {cx, cy + cr}, {cx - dx, cy + dy} };
    Gdiplus::PointF pRight[4] = { {cx, cy}, {cx + dx, cy - dy}, {cx + dx, cy + dy}, {cx, cy + cr} };

    Gdiplus::SolidBrush bTop(ToGdip(theme.accent));
    Gdiplus::SolidBrush bLeft(theme.isDark ? Gdiplus::Color(255, 180, 192, 210) : Gdiplus::Color(255, 28, 36, 48));
    Gdiplus::SolidBrush bRight(theme.isDark ? Gdiplus::Color(255, 120, 134, 156) : Gdiplus::Color(255, 76, 90, 112));

    g.FillPolygon(&bTop, pTop, 4);
    g.FillPolygon(&bLeft, pLeft, 4);
    g.FillPolygon(&bRight, pRight, 4);
}

} // namespace TN
