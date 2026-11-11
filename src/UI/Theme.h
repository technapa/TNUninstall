#pragma once
#include "../Core/Types.h"

namespace TN {

struct ThemePalette {
    bool     isDark = false;
    COLORREF bg;            // --bg
    COLORREF panel;         // --panel
    COLORREF panelAlt;      // --panel-alt
    COLORREF panelHover;    // --panel-hover
    COLORREF text;          // --text
    COLORREF muted;         // --muted
    COLORREF border;        // --border
    COLORREF borderStrong;  // --border-strong
    COLORREF accent;        // --accent (#0f62fe)
    COLORREF accentSoft;    // --accent-soft (#e0edff)
    COLORREF success;       // --success (#198038)
    COLORREF danger;        // --danger (#da1e28)
    COLORREF dangerSoft;
    COLORREF warning;
    COLORREF tnOrange;      // TechNapa Gear Orange (#ea670c)

    static ThemePalette Light() {
        ThemePalette p;
        p.isDark       = false;
        p.bg           = RGB(238, 241, 245); // #eef1f5
        p.panel        = RGB(255, 255, 255); // #ffffff
        p.panelAlt     = RGB(245, 247, 250); // #f5f7fa
        p.panelHover   = RGB(234, 238, 244); // #eaeef4
        p.text         = RGB(28,  36,  48);  // #1c2430
        p.muted        = RGB(92,  104, 120); // #5c6878
        p.border       = RGB(212, 220, 230); // #d4dce6
        p.borderStrong = RGB(184, 196, 212); // #b8c4d4
        p.accent       = RGB(15,  98,  254); // #0f62fe
        p.accentSoft   = RGB(224, 237, 255); // #e0edff
        p.success      = RGB(25,  128, 56);  // #198038
        p.danger       = RGB(218, 30,  40);  // #da1e28
        p.dangerSoft   = RGB(255, 235, 236);
        p.warning      = RGB(184, 108, 0);
        p.tnOrange     = RGB(234, 103, 12);  // #ea670c
        return p;
    }

    static ThemePalette Dark() {
        ThemePalette p;
        p.isDark       = true;
        p.bg           = RGB(22,  25,  30);  // #16191e
        p.panel        = RGB(32,  37,  45);  // #20252d
        p.panelAlt     = RGB(27,  31,  38);  // #1b1f26
        p.panelHover   = RGB(42,  49,  60);  // #2a313c
        p.text         = RGB(230, 235, 242); // #e6ebf2
        p.muted        = RGB(144, 156, 174); // #909cae
        p.border       = RGB(52,  60,  74);  // #343c4a
        p.borderStrong = RGB(72,  82,  100); // #485264
        p.accent       = RGB(59,  130, 246); // #3b82f6
        p.accentSoft   = RGB(28,  52,  92);  // #1c345c
        p.success      = RGB(42,  168, 78);
        p.danger       = RGB(235, 64,  72);
        p.dangerSoft   = RGB(68,  26,  30);
        p.warning      = RGB(234, 158, 36);
        p.tnOrange     = RGB(234, 103, 12);  // #ea670c
        return p;
    }
};

inline Gdiplus::Color ToGdip(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

// Draw TechNapa Logo (Orange Gear #ea670c + 3D Cube) using GDI+
inline void DrawTechNapaLogo(Gdiplus::Graphics& g, float cx, float cy, float radius, const ThemePalette& theme) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::Color orange = ToGdip(theme.tnOrange);
    Gdiplus::SolidBrush orangeBrush(orange);
    Gdiplus::Pen orangePen(orange, radius * 0.22f);

    // 8 Gear Teeth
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

    // Inner 3D Cube
    float cr = radius * 0.54f;
    float dx = cr * 0.866f;
    float dy = cr * 0.5f;

    Gdiplus::PointF pTop[4] = {
        Gdiplus::PointF(cx, cy - cr),
        Gdiplus::PointF(cx + dx, cy - dy),
        Gdiplus::PointF(cx, cy),
        Gdiplus::PointF(cx - dx, cy - dy)
    };
    Gdiplus::PointF pLeft[4] = {
        Gdiplus::PointF(cx - dx, cy - dy),
        Gdiplus::PointF(cx, cy),
        Gdiplus::PointF(cx, cy + cr),
        Gdiplus::PointF(cx - dx, cy + dy)
    };
    Gdiplus::PointF pRight[4] = {
        Gdiplus::PointF(cx, cy),
        Gdiplus::PointF(cx + dx, cy - dy),
        Gdiplus::PointF(cx + dx, cy + dy),
        Gdiplus::PointF(cx, cy + cr)
    };

    Gdiplus::SolidBrush bTop(ToGdip(theme.accent));
    Gdiplus::SolidBrush bLeft(theme.isDark ? Gdiplus::Color(255, 180, 192, 210) : Gdiplus::Color(255, 28, 36, 48));
    Gdiplus::SolidBrush bRight(theme.isDark ? Gdiplus::Color(255, 120, 134, 156) : Gdiplus::Color(255, 76, 90, 112));

    g.FillPolygon(&bTop, pTop, 4);
    g.FillPolygon(&bLeft, pLeft, 4);
    g.FillPolygon(&bRight, pRight, 4);
}

} // namespace TN
