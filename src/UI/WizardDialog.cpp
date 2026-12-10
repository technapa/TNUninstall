#include "WizardDialog.h"
#include "../Engine/UninstallProcess.h"
#include "../Resource.h"
#include <windowsx.h>
#include <cmath>

namespace TN {

namespace {

void FillRoundRectGdip(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Gdiplus::Brush& brush) {
    Gdiplus::GraphicsPath path;
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.FillPath(&brush, &path);
}

void DrawRoundRectGdip(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Gdiplus::Pen& pen) {
    Gdiplus::GraphicsPath path;
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.DrawPath(&pen, &path);
}

void DrawModalButton(
    Gdiplus::Graphics& g,
    const RECT& rc,
    const std::wstring& label,
    bool isPrimary,
    bool isDanger,
    bool isHovered,
    bool isDisabled,
    float scale,
    const ThemePalette& theme
) {
    Gdiplus::RectF rf((float)rc.left, (float)rc.top, (float)(rc.right - rc.left), (float)(rc.bottom - rc.top));
    // Charte TN v2: primary = accent (radius 8), secondary = borderless grey pill (radius 10)
    Gdiplus::Color fillCol = ToGdip(isHovered ? theme.pillHover : theme.pill);
    Gdiplus::Color textCol = ToGdip(theme.text);
    float radius = 10.0f * scale;

    if (isDisabled) {
        fillCol = ToGdip(theme.pill);
        textCol = ToGdip(theme.muted);
    } else if (isDanger) {
        fillCol = ToGdip(isHovered ? ThemePalette::Darken(theme.danger, 0.15) : theme.danger);
        textCol = ToGdip(ThemePalette::ContrastText(theme.danger));
        radius  = 8.0f * scale;
    } else if (isPrimary) {
        fillCol = ToGdip(isHovered ? theme.accentHover : theme.accent);
        textCol = ToGdip(theme.accentText);
        radius  = 8.0f * scale;
    }

    Gdiplus::SolidBrush br(fillCol);
    FillRoundRectGdip(g, rf, radius, br);

    Gdiplus::Font font((isPrimary || isDanger) ? UiFontFamily(true) : UiFontFamily(), 13.0f * scale, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush textBr(textCol);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(label.c_str(), -1, &font, rf, &sf, &textBr);
}

// ============================================================================
// 1. Custom TNBuilder Confirmation / Message Modal Dialog
// ============================================================================
struct ConfirmModalState {
    HWND          hWnd = nullptr;
    std::wstring  title;
    std::wstring  subtitle;
    std::wstring  message;
    std::wstring  confirmLabel;
    std::wstring  cancelLabel;
    bool          hasCancel = true;
    bool          isDanger = false;
    ThemePalette  theme;
    float         scale = 1.5f;
    RECT          rcConfirm = {0, 0, 0, 0};
    RECT          rcCancel  = {0, 0, 0, 0};
    int           hoverBtn  = 0; // 1 = confirm, 2 = cancel
    bool          confirmed = false;
    bool          done      = false;

    int S(int v) const { return static_cast<int>(std::round(v * scale)); }
    float SF(float v) const { return v * scale; }
};

LRESULT CALLBACK ConfirmModalWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ConfirmModalState* st = reinterpret_cast<ConfirmModalState*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<ConfirmModalState*>(cs->lpCreateParams);
        st->hWnd = hWnd;
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        int pad  = st->S(20);
        int btnH = st->S(38);
        int btnY = h - st->S(52);

        if (st->hasCancel) {
            int cancelW  = st->S(130);
            int confirmW = st->S(215);
            st->rcCancel  = { w - pad - cancelW, btnY, w - pad, btnY + btnH };
            st->rcConfirm = { st->rcCancel.left - st->S(10) - confirmW, btnY, st->rcCancel.left - st->S(10), btnY + btnH };
        } else {
            int confirmW = st->S(145);
            st->rcConfirm = { w - pad - confirmW, btnY, w - pad, btnY + btnH };
            st->rcCancel  = { 0, 0, 0, 0 };
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdcWin = ::BeginPaint(hWnd, &ps);
        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        HDC hdcMem = ::CreateCompatibleDC(hdcWin);
        HBITMAP hbm = ::CreateCompatibleBitmap(hdcWin, w, h);
        HBITMAP hOld = (HBITMAP)::SelectObject(hdcMem, hbm);

        {
            Gdiplus::Graphics g(hdcMem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            Gdiplus::SolidBrush bgBr(ToGdip(st->theme.bg));
            g.FillRectangle(&bgBr, 0, 0, w, h);

            int headerH = st->S(66);
            Gdiplus::SolidBrush headerBr(ToGdip(st->theme.panel));
            g.FillRectangle(&headerBr, 0, 0, w, headerH);

            Gdiplus::Pen borderPen(ToGdip(st->theme.border), 1.0f);
            g.DrawLine(&borderPen, 0, headerH, w, headerH);

            DrawTechNapaLogo(g, st->SF(32.0f), st->SF(33.0f), st->SF(16.0f), st->theme);

            Gdiplus::Font fontTitle(UiFontFamily(true), st->SF(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fontSub(UiFontFamily(), st->SF(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fontBody(UiFontFamily(), st->SF(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            Gdiplus::SolidBrush textBr(ToGdip(st->theme.text));
            Gdiplus::SolidBrush mutedBr(ToGdip(st->theme.muted));

            Gdiplus::StringFormat sfSingle;
            sfSingle.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sfSingle.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

            if (st->subtitle.empty()) {
                sfSingle.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                Gdiplus::RectF rfTitle(st->SF(62.0f), 0.0f, (float)w - st->SF(80.0f), (float)headerH);
                g.DrawString(st->title.c_str(), -1, &fontTitle, rfTitle, &sfSingle, &textBr);
            } else {
                Gdiplus::RectF rfTitle(st->SF(62.0f), st->SF(12.0f), (float)w - st->SF(80.0f), st->SF(24.0f));
                g.DrawString(st->title.c_str(), -1, &fontTitle, rfTitle, &sfSingle, &textBr);

                Gdiplus::RectF rfSub(st->SF(62.0f), st->SF(37.0f), (float)w - st->SF(80.0f), st->SF(20.0f));
                g.DrawString(st->subtitle.c_str(), -1, &fontSub, rfSub, &sfSingle, &mutedBr);
            }

            // Content card
            float pad = st->SF(18.0f);
            float cardY = (float)headerH + st->SF(14.0f);
            float cardH = (float)h - cardY - st->SF(64.0f);
            Gdiplus::RectF rfCard(pad, cardY, (float)w - pad * 2.0f, cardH);
            FillRoundRectGdip(g, rfCard, st->SF(6.0f), headerBr);
            DrawRoundRectGdip(g, rfCard, st->SF(6.0f), borderPen);

            Gdiplus::RectF rfText(rfCard.X + st->SF(16.0f), rfCard.Y + st->SF(14.0f),
                                  rfCard.Width - st->SF(32.0f), rfCard.Height - st->SF(28.0f));
            Gdiplus::StringFormat sfWrap;
            sfWrap.SetLineAlignment(Gdiplus::StringAlignmentNear);
            g.DrawString(st->message.c_str(), -1, &fontBody, rfText, &sfWrap, &textBr);

            // Footer buttons
            DrawModalButton(g, st->rcConfirm, st->confirmLabel, !st->isDanger, st->isDanger, st->hoverBtn == 1, false, st->scale, st->theme);
            if (st->hasCancel) {
                DrawModalButton(g, st->rcCancel, st->cancelLabel, false, false, st->hoverBtn == 2, false, st->scale, st->theme);
            }
        }

        ::BitBlt(hdcWin, 0, 0, w, h, hdcMem, 0, 0, SRCCOPY);
        ::SelectObject(hdcMem, hOld);
        ::DeleteObject(hbm);
        ::DeleteDC(hdcMem);
        ::EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int nh = 0;
        if (::PtInRect(&st->rcConfirm, pt)) nh = 1;
        else if (st->hasCancel && ::PtInRect(&st->rcCancel, pt)) nh = 2;
        if (nh != st->hoverBtn) {
            st->hoverBtn = nh;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (::PtInRect(&st->rcConfirm, pt)) {
            st->confirmed = true;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        if (st->hasCancel && ::PtInRect(&st->rcCancel, pt)) {
            st->confirmed = false;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            st->confirmed = true;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            st->confirmed = false;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        break;

    case WM_CLOSE:
        st->confirmed = false;
        st->done = true;
        ::DestroyWindow(hWnd);
        return 0;

    case WM_DESTROY:
        if (st) st->done = true;
        return 0;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ============================================================================
// 2. Custom TNBuilder Context Popup Menu Window
// ============================================================================
struct ContextMenuState {
    HWND                           hWnd = nullptr;
    std::vector<CustomMenuEntry>   entries;
    std::vector<RECT>              itemRects;
    ThemePalette                   theme;
    float                          scale = 1.5f;
    int                            hoverIdx = -1;
    int                            selectedCmdId = 0;
    bool                           done = false;

    int S(int v) const { return static_cast<int>(std::round(v * scale)); }
    float SF(float v) const { return v * scale; }
};

void DrawMenuEntryIcon(Gdiplus::Graphics& g, int cmdId, float cx, float cy, float scale, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, 1.5f * scale));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    float u = scale;

    switch (cmdId) {
    case IDM_ACT_UNINSTALL:
    case IDM_CLEAN_EXECUTE:
        g.DrawLine(&pen, cx - 5*u, cy - 4*u, cx + 5*u, cy - 4*u);
        g.DrawRectangle(&pen, cx - 4*u, cy - 4*u, 8*u, 9*u);
        break;
    case IDM_ACT_FORCE_REMOVE:
        g.DrawEllipse(&pen, cx - 5*u, cy - 5*u, 10*u, 10*u);
        g.DrawLine(&pen, cx - 2*u, cy - 2*u, cx + 2*u, cy + 2*u);
        g.DrawLine(&pen, cx + 2*u, cy - 2*u, cx - 2*u, cy + 2*u);
        break;
    case IDM_ACT_MODIFY:
        g.DrawEllipse(&pen, cx - 4*u, cy - 4*u, 8*u, 8*u);
        break;
    case IDM_ACT_REMOVE_ENTRY:
        g.DrawLine(&pen, cx - 4*u, cy - 4*u, cx + 4*u, cy + 4*u);
        g.DrawLine(&pen, cx + 4*u, cy - 4*u, cx - 4*u, cy + 4*u);
        break;
    case IDM_EXP_INSTALL_DIR:
        g.DrawRectangle(&pen, cx - 5*u, cy - 3*u, 10*u, 7*u);
        g.DrawLine(&pen, cx - 5*u, cy - 5*u, cx - 1*u, cy - 5*u);
        break;
    case IDM_EXP_REG_KEY:
        g.DrawRectangle(&pen, cx - 5*u, cy - 5*u, 4*u, 4*u);
        g.DrawRectangle(&pen, cx + 1*u, cy - 5*u, 4*u, 4*u);
        g.DrawRectangle(&pen, cx - 5*u, cy + 1*u, 4*u, 4*u);
        break;
    case IDM_EXP_GOOGLE:
        // Loupe
        g.DrawEllipse(&pen, cx - 5*u, cy - 5*u, 7*u, 7*u);
        g.DrawLine(&pen, cx + 1*u, cy + 1*u, cx + 5*u, cy + 5*u);
        break;
    case IDM_EXP_COPY_INFO:
    case IDM_EXP_EXPORT_HTML:
        g.DrawRectangle(&pen, cx - 4*u, cy - 5*u, 8*u, 10*u);
        g.DrawLine(&pen, cx - 2*u, cy - 1*u, cx + 2*u, cy - 1*u);
        g.DrawLine(&pen, cx - 2*u, cy + 2*u, cx + 2*u, cy + 2*u);
        break;
    default:
        g.DrawEllipse(&pen, cx - 3*u, cy - 3*u, 6*u, 6*u);
        break;
    }
}

LRESULT CALLBACK ContextMenuWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ContextMenuState* st = reinterpret_cast<ContextMenuState*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<ContextMenuState*>(cs->lpCreateParams);
        st->hWnd = hWnd;
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdcWin = ::BeginPaint(hWnd, &ps);
        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        HDC hdcMem = ::CreateCompatibleDC(hdcWin);
        HBITMAP hbm = ::CreateCompatibleBitmap(hdcWin, w, h);
        HBITMAP hOld = (HBITMAP)::SelectObject(hdcMem, hbm);

        {
            Gdiplus::Graphics g(hdcMem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            Gdiplus::SolidBrush panelBr(ToGdip(st->theme.panel));
            g.FillRectangle(&panelBr, 0, 0, w, h);

            Gdiplus::Pen borderPen(ToGdip(st->theme.borderStrong), 1.5f);
            g.DrawRectangle(&borderPen, 0, 0, w - 1, h - 1);

            Gdiplus::Font fontReg(UiFontFamily(), st->SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fontBold(UiFontFamily(true), st->SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fontKey(UiFontFamily(), st->SF(11.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            for (size_t i = 0; i < st->entries.size(); ++i) {
                const auto& e = st->entries[i];
                const RECT& r = st->itemRects[i];

                if (e.isSeparator) {
                    int midY = (r.top + r.bottom) / 2;
                    Gdiplus::Pen sepPen(ToGdip(st->theme.border), 1.0f);
                    g.DrawLine(&sepPen, st->S(10), midY, w - st->S(10), midY);
                    continue;
                }

                bool hovered = ((int)i == st->hoverIdx && !e.isDisabled);
                if (hovered) {
                    Gdiplus::RectF rf((float)(r.left + st->S(4)), (float)r.top,
                                      (float)(r.right - r.left - st->S(8)), (float)(r.bottom - r.top));
                    Gdiplus::Color hovCol = e.isDanger
                        ? Gdiplus::Color(255, 254, 226, 226)
                        : ToGdip(st->theme.accentSoft);
                    Gdiplus::SolidBrush hovBr(hovCol);
                    FillRoundRectGdip(g, rf, st->SF(4.0f), hovBr);
                }

                Gdiplus::Color fgCol = e.isDisabled
                    ? ToGdip(st->theme.muted)
                    : (e.isDanger ? ToGdip(st->theme.danger)
                                  : (e.isPrimary || hovered ? ToGdip(st->theme.accent) : ToGdip(st->theme.text)));

                float midY = (r.top + r.bottom) * 0.5f;
                DrawMenuEntryIcon(g, e.cmdId, (float)r.left + st->SF(18.0f), midY, st->scale, fgCol);

                Gdiplus::SolidBrush fgBr(fgCol);
                Gdiplus::StringFormat sfL;
                sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

                Gdiplus::RectF rfLbl((float)r.left + st->SF(34.0f), (float)r.top,
                                     (float)(w - st->S(44)), (float)(r.bottom - r.top));
                g.DrawString(e.label.c_str(), -1, e.isPrimary ? &fontBold : &fontReg, rfLbl, &sfL, &fgBr);

                if (!e.shortcut.empty()) {
                    Gdiplus::SolidBrush mutedBr(ToGdip(st->theme.muted));
                    Gdiplus::StringFormat sfR;
                    sfR.SetAlignment(Gdiplus::StringAlignmentFar);
                    sfR.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                    Gdiplus::RectF rfKey((float)r.left, (float)r.top,
                                         (float)(w - st->S(14)), (float)(r.bottom - r.top));
                    g.DrawString(e.shortcut.c_str(), -1, &fontKey, rfKey, &sfR, &mutedBr);
                }
            }
        }

        ::BitBlt(hdcWin, 0, 0, w, h, hdcMem, 0, 0, SRCCOPY);
        ::SelectObject(hdcMem, hOld);
        ::DeleteObject(hbm);
        ::DeleteDC(hdcMem);
        ::EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int nh = -1;
        for (size_t i = 0; i < st->itemRects.size(); ++i) {
            if (!st->entries[i].isSeparator && !st->entries[i].isDisabled && ::PtInRect(&st->itemRects[i], pt)) {
                nh = (int)i;
                break;
            }
        }
        if (nh != st->hoverIdx) {
            st->hoverIdx = nh;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        for (size_t i = 0; i < st->itemRects.size(); ++i) {
            if (!st->entries[i].isSeparator && !st->entries[i].isDisabled && ::PtInRect(&st->itemRects[i], pt)) {
                st->selectedCmdId = st->entries[i].cmdId;
                st->done = true;
                ::DestroyWindow(hWnd);
                return 0;
            }
        }
        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        if (!::PtInRect(&rc, pt)) {
            st->done = true;
            ::DestroyWindow(hWnd);
        }
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && !st->done) {
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        break;

    case WM_DESTROY:
        if (st) st->done = true;
        return 0;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ============================================================================
// 3. Leftover Traces Scanner & Cleanup Wizard Window
// ============================================================================
enum WizardCtrlId : int {
    IDC_WIZ_LIST      = 3001,
    IDC_WIZ_SEL_ALL   = 3002,
    IDC_WIZ_SEL_NONE  = 3003,
    IDC_WIZ_DELETE    = 3004,
    IDC_WIZ_CANCEL    = 3005
};

struct WizardState {
    HWND                          hDlg = nullptr;
    HWND                          hList = nullptr;
    HFONT                         hFontRegular = nullptr;
    HFONT                         hFontBold = nullptr;
    const UninstallItem*          pItem = nullptr;
    bool                          isForceRemoval = false;
    ThemePalette                  theme;
    float                         scale = 1.5f;
    std::vector<LeftoverTraceItem> traces;
    RECT                          rcBtnAll    = {0, 0, 0, 0};
    RECT                          rcBtnNone   = {0, 0, 0, 0};
    RECT                          rcBtnDelete = {0, 0, 0, 0};
    RECT                          rcBtnCancel = {0, 0, 0, 0};
    int                           hoverBtn    = 0;
    bool                          cleanedAnything = false;
    bool                          done = false;

    int S(int v) const { return static_cast<int>(std::round(v * scale)); }
    float SF(float v) const { return v * scale; }
};

void PopulateWizardListView(WizardState* st) {
    ::SendMessageW(st->hList, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(st->hList);

    for (size_t i = 0; i < st->traces.size(); ++i) {
        const auto& tr = st->traces[i];
        std::wstring typeLabel;
        switch (tr.kind) {
            case TraceKind::Directory:     typeLabel = TR(L"Dossier", L"Folder"); break;
            case TraceKind::File:          typeLabel = TR(L"Fichier", L"File"); break;
            case TraceKind::Shortcut:      typeLabel = TR(L"Raccourci", L"Shortcut"); break;
            case TraceKind::RegistryKey:   typeLabel = TR(L"Clé Registre", L"Registry Key"); break;
            case TraceKind::RegistryValue: typeLabel = TR(L"Valeur Registre", L"Registry Value"); break;
            case TraceKind::MsiTrace:      typeLabel = L"Windows Installer"; break;
            case TraceKind::MetroTrace:    typeLabel = TR(L"Données Store", L"Store Data"); break;
        }

        LVITEMW lvi = {};
        lvi.mask     = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem    = static_cast<int>(i);
        lvi.iSubItem = 0;
        lvi.pszText  = const_cast<LPWSTR>(typeLabel.c_str());
        lvi.lParam   = static_cast<LPARAM>(i);
        int row = ListView_InsertItem(st->hList, &lvi);

        ListView_SetItemText(st->hList, row, 1, const_cast<LPWSTR>(tr.scannerLabel.c_str()));
        ListView_SetItemText(st->hList, row, 2, const_cast<LPWSTR>(tr.displayPath.c_str()));
        ListView_SetItemText(st->hList, row, 3, const_cast<LPWSTR>(tr.subDetail.c_str()));
        std::wstring szText = tr.sizeBytes > 0 ? FormatBytes(tr.sizeBytes) : L"\u2014";
        ListView_SetItemText(st->hList, row, 4, const_cast<LPWSTR>(szText.c_str()));
        ListView_SetCheckState(st->hList, row, tr.checked ? TRUE : FALSE);
    }

    ::SendMessageW(st->hList, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(st->hList, nullptr, TRUE);
}

void ExecuteWizardAction(HWND hWnd, WizardState* st, int id) {
    if (id == IDC_WIZ_SEL_ALL || id == IDC_WIZ_SEL_NONE) {
        if (st->traces.empty()) return;
        BOOL check = (id == IDC_WIZ_SEL_ALL) ? TRUE : FALSE;
        int cnt = ListView_GetItemCount(st->hList);
        for (int i = 0; i < cnt; ++i) {
            ListView_SetCheckState(st->hList, i, check);
        }
        return;
    }
    if (id == IDC_WIZ_DELETE) {
        if (st->traces.empty()) return;
        int cnt = ListView_GetItemCount(st->hList);
        size_t checkedCount = 0;
        for (int i = 0; i < cnt && (size_t)i < st->traces.size(); ++i) {
            bool isChecked = (ListView_GetCheckState(st->hList, i) != FALSE);
            st->traces[i].checked = isChecked;
            if (isChecked) ++checkedCount;
        }
        if (checkedCount == 0) {
            WizardDialog::ShowMessageModal(
                hWnd,
                TR(L"Aucune sélection", L"No Items Selected"),
                st->pItem->displayName,
                TR(L"Veuillez cocher au moins un élément résiduel dans la liste avant de lancer la suppression.",
                   L"Please check at least one residual item in the list before deleting."),
                st->theme,
                st->scale
            );
            return;
        }

        if (!st->pItem->installLocation.empty()) {
            auto running = UninstallProcess::GetRunningProcessesInFolder(st->pItem->installLocation);
            if (!running.empty()) {
                // Security (S-09): ask before closing programs, like the main window does.
                std::wstringstream ss;
                ss << running.size()
                   << TR(L" programme(s) de ce dossier est/sont encore ouvert(s) :\n",
                         L" program(s) from this folder are still running:\n");
                for (const auto& rp : running) {
                    ss << L"• " << rp.exeName << L" (PID " << rp.pid << L")\n";
                }
                ss << TR(L"\nFermer ces programmes avant de supprimer les résidus ? Le travail non enregistré sera perdu.",
                         L"\nClose these programs before deleting the leftovers? Unsaved work will be lost.");
                if (!WizardDialog::ShowConfirmModal(
                        hWnd,
                        TR(L"Programmes en cours d'exécution", L"Running Programs"),
                        st->pItem->displayName,
                        ss.str(),
                        TR(L"Fermer & Continuer", L"Close & Continue"),
                        TR(L"Annuler", L"Cancel"),
                        true,
                        st->theme,
                        st->scale)) {
                    return;
                }
                for (const auto& rp : running) {
                    UninstallProcess::TerminateProcessIfSame(rp);
                }
            }
        }

        RemovalSummary sum = WizardScanner::DeleteSelectedTraces(st->traces);
        if (!sum.recycleRefused.empty()) {
            // Security (S-08): the Recycle Bin refused some items; never destroy them without asking.
            std::wstringstream ask;
            ask << sum.recycleRefused.size()
                << TR(L" élément(s) n'ont pas pu être envoyés à la Corbeille (trop volumineux, lecteur sans Corbeille ou refus).\n\nLes supprimer définitivement ? Cette action est irréversible.",
                      L" item(s) could not be sent to the Recycle Bin (too large, drive without Recycle Bin, or declined).\n\nDelete them permanently? This cannot be undone.");
            if (WizardDialog::ShowConfirmModal(
                    hWnd,
                    TR(L"Suppression définitive", L"Permanent Delete"),
                    st->pItem->displayName,
                    ask.str(),
                    TR(L"Supprimer définitivement", L"Delete Permanently"),
                    TR(L"Conserver", L"Keep"),
                    true,
                    st->theme,
                    st->scale)) {
                std::vector<LeftoverTraceItem> second = st->traces;
                for (auto& t : second) t.checked = false;
                for (size_t i : sum.recycleRefused) second[i].checked = true;
                RemovalSummary s2 = WizardScanner::DeleteSelectedTraces(second, true);
                sum.filesDeleted       += s2.filesDeleted;
                sum.dirsDeleted        += s2.dirsDeleted;
                sum.scheduledForReboot += s2.scheduledForReboot;
                sum.errorsCount        += s2.errorsCount;
            }
        }
        st->cleanedAnything = true;

        std::wstringstream msg;
        if (AppSettings::Instance().lang == AppLanguage::English) {
            msg << L"Deep cleanup for \"" << st->pItem->displayName << L"\" is complete:\n\n"
                << L"\u2022 Residual files removed: " << sum.filesDeleted << L"\n"
                << L"\u2022 Residual folders removed: " << sum.dirsDeleted << L"\n"
                << L"\u2022 Registry entries cleaned: " << sum.regItemsDeleted;
            if (sum.scheduledForReboot > 0) {
                msg << L"\n\u2022 Locked items scheduled for next reboot: " << sum.scheduledForReboot;
            }
        } else {
            msg << L"Le nettoyage approfondi de « " << st->pItem->displayName << L" » est terminé :\n\n"
                << L"\u2022 Fichiers résiduels supprimés : " << sum.filesDeleted << L"\n"
                << L"\u2022 Dossiers résiduels supprimés : " << sum.dirsDeleted << L"\n"
                << L"\u2022 Entrées de registre nettoyées : " << sum.regItemsDeleted;
            if (sum.scheduledForReboot > 0) {
                msg << L"\n\u2022 Éléments verrouillés planifiés au prochain redémarrage : " << sum.scheduledForReboot;
            }
        }
        WizardDialog::ShowMessageModal(
            hWnd,
            TR(L"Nettoyage des résidus terminé", L"Leftover Cleanup Complete"),
            st->pItem->displayName,
            msg.str(),
            st->theme,
            st->scale
        );

        st->done = true;
        ::DestroyWindow(hWnd);
        return;
    }
    if (id == IDC_WIZ_CANCEL) {
        st->done = true;
        ::DestroyWindow(hWnd);
        return;
    }
}

LRESULT CALLBACK WizardWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardState* st = reinterpret_cast<WizardState*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<WizardState*>(cs->lpCreateParams);
        st->hDlg = hWnd;
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        st->hFontRegular = ::CreateFontW(-st->S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, UiFontFamily());
        st->hFontBold = ::CreateFontW(-st->S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, UiFontFamily());

        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        int headerH = st->S(72);
        int pad     = st->S(16);
        int footerH = st->S(62);

        st->hList = ::CreateWindowExW(
            WS_EX_CLIENTEDGE,
            WC_LISTVIEWW,
            L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            pad, headerH + st->S(12), w - pad * 2, h - headerH - footerH - st->S(14),
            hWnd, reinterpret_cast<HMENU>((INT_PTR)IDC_WIZ_LIST),
            ::GetModuleHandleW(nullptr), nullptr
        );
        ::SendMessageW(st->hList, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFontRegular), TRUE);
        ListView_SetExtendedListViewStyle(st->hList, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
        ListView_SetBkColor(st->hList, st->theme.panel);
        ListView_SetTextBkColor(st->hList, st->theme.panel);
        ListView_SetTextColor(st->hList, st->theme.text);

        auto addCol = [&](int idx, const wchar_t* title, int width) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt  = LVCFMT_LEFT;
            col.cx   = width;
            col.pszText = const_cast<LPWSTR>(title);
            ListView_InsertColumn(st->hList, idx, &col);
        };
        addCol(0, TR(L"Type", L"Type"), st->S(130));
        addCol(1, TR(L"Catégorie", L"Category"), st->S(155));
        addCol(2, TR(L"Chemin (Fichier / Clé de Registre)", L"Path (File / Registry Key)"), st->S(440));
        addCol(3, TR(L"Détail / Emplacement", L"Detail / Location"), st->S(265));
        addCol(4, TR(L"Taille", L"Size"), st->S(100));

        int btnY = h - st->S(50);
        int btnH = st->S(38);
        st->rcBtnAll    = { pad, btnY, pad + st->S(140), btnY + btnH };
        st->rcBtnNone   = { pad + st->S(148), btnY, pad + st->S(293), btnY + btnH };
        st->rcBtnCancel = { w - pad - st->S(130), btnY, w - pad, btnY + btnH };
        st->rcBtnDelete = { st->rcBtnCancel.left - st->S(10) - st->S(240), btnY, st->rcBtnCancel.left - st->S(10), btnY + btnH };

        PopulateWizardListView(st);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdcWin = ::BeginPaint(hWnd, &ps);
        RECT rc = {};
        ::GetClientRect(hWnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        HDC hdcMem = ::CreateCompatibleDC(hdcWin);
        HBITMAP hbm = ::CreateCompatibleBitmap(hdcWin, w, h);
        HBITMAP hOld = (HBITMAP)::SelectObject(hdcMem, hbm);

        {
            Gdiplus::Graphics g(hdcMem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            Gdiplus::SolidBrush bgBr(ToGdip(st->theme.bg));
            g.FillRectangle(&bgBr, 0, 0, w, h);

            int headerH = st->S(72);
            Gdiplus::SolidBrush headerBr(ToGdip(st->theme.panel));
            g.FillRectangle(&headerBr, 0, 0, w, headerH);

            Gdiplus::Pen borderPen(ToGdip(st->theme.border), 1.0f);
            g.DrawLine(&borderPen, 0, headerH, w, headerH);

            DrawTechNapaLogo(g, st->SF(34.0f), st->SF(36.0f), st->SF(17.0f), st->theme);

            Gdiplus::Font fontTitle(UiFontFamily(true), st->SF(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fontSub(UiFontFamily(), st->SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush textBr(ToGdip(st->theme.text));
            Gdiplus::SolidBrush mutedBr(ToGdip(st->theme.muted));

            std::wstring title = (st->isForceRemoval
                ? TRS(L"Suppression forcée \u2014 ", L"Forced Removal \u2014 ")
                : TRS(L"Nettoyage des résidus \u2014 ", L"Leftover Cleanup \u2014 ")) + st->pItem->displayName;
            Gdiplus::RectF rfTitle(st->SF(66.0f), st->SF(13.0f), (float)w - st->SF(84.0f), st->SF(26.0f));
            g.DrawString(title.c_str(), -1, &fontTitle, rfTitle, nullptr, &textBr);

            uint64_t totalTraceBytes = 0;
            for (const auto& t : st->traces) totalTraceBytes += t.sizeBytes;

            std::wstring subTitle;
            if (st->traces.empty()) {
                subTitle = TR(L"Aucune trace résiduelle (fichier, dossier ou clé de registre) n'a été détectée sur le système.",
                              L"No residual traces (files, folders, or registry keys) were found on the system.");
            } else {
                subTitle = std::to_wstring(st->traces.size()) +
                           TR(L" élément(s) résiduel(s) détecté(s) (", L" residual item(s) detected (") +
                           FormatBytes(totalTraceBytes) +
                           TR(L"). Vérifiez la sélection avant suppression.", L"). Review selection before removal.");
            }
            Gdiplus::RectF rfSub(st->SF(66.0f), st->SF(40.0f), (float)w - st->SF(84.0f), st->SF(24.0f));
            g.DrawString(subTitle.c_str(), -1, &fontSub, rfSub, nullptr, &mutedBr);

            bool empty = st->traces.empty();
            DrawModalButton(g, st->rcBtnAll,    TR(L"Tout cocher", L"Check All"),             false, false, st->hoverBtn == 1, empty, st->scale, st->theme);
            DrawModalButton(g, st->rcBtnNone,   TR(L"Tout décocher", L"Uncheck All"),         false, false, st->hoverBtn == 2, empty, st->scale, st->theme);
            DrawModalButton(g, st->rcBtnDelete, TR(L"Supprimer la sélection", L"Delete Selected"), false, true,  st->hoverBtn == 3, empty, st->scale, st->theme);
            DrawModalButton(g, st->rcBtnCancel, TR(L"Fermer", L"Close"),                      false, false, st->hoverBtn == 4, false, st->scale, st->theme);
        }

        ::BitBlt(hdcWin, 0, 0, w, h, hdcMem, 0, 0, SRCCOPY);
        ::SelectObject(hdcMem, hOld);
        ::DeleteObject(hbm);
        ::DeleteDC(hdcMem);
        ::EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int nh = 0;
        if (::PtInRect(&st->rcBtnAll, pt))         nh = 1;
        else if (::PtInRect(&st->rcBtnNone, pt))   nh = 2;
        else if (::PtInRect(&st->rcBtnDelete, pt)) nh = 3;
        else if (::PtInRect(&st->rcBtnCancel, pt)) nh = 4;
        if (nh != st->hoverBtn) {
            st->hoverBtn = nh;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (::PtInRect(&st->rcBtnAll, pt))    { ExecuteWizardAction(hWnd, st, IDC_WIZ_SEL_ALL);  return 0; }
        if (::PtInRect(&st->rcBtnNone, pt))   { ExecuteWizardAction(hWnd, st, IDC_WIZ_SEL_NONE); return 0; }
        if (::PtInRect(&st->rcBtnDelete, pt)) { ExecuteWizardAction(hWnd, st, IDC_WIZ_DELETE);   return 0; }
        if (::PtInRect(&st->rcBtnCancel, pt)) { ExecuteWizardAction(hWnd, st, IDC_WIZ_CANCEL);   return 0; }
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            ExecuteWizardAction(hWnd, st, IDC_WIZ_CANCEL);
            return 0;
        }
        break;

    case WM_CLOSE:
        st->done = true;
        ::DestroyWindow(hWnd);
        return 0;

    case WM_DESTROY:
        if (st) {
            if (st->hFontRegular) ::DeleteObject(st->hFontRegular);
            if (st->hFontBold)    ::DeleteObject(st->hFontBold);
            st->done = true;
        }
        return 0;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // anonymous namespace

bool WizardDialog::ShowConfirmModal(
    HWND hParent,
    const std::wstring& title,
    const std::wstring& subtitle,
    const std::wstring& message,
    const std::wstring& confirmBtnLabel,
    const std::wstring& cancelBtnLabel,
    bool isDanger,
    const ThemePalette& theme,
    float scale
) {
    static bool clsRegistered = false;
    const wchar_t* clsName = L"TNUninstallerConfirmModal";
    if (!clsRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = ConfirmModalWndProc;
        wc.hInstance     = ::GetModuleHandleW(nullptr);
        wc.hIcon         = ::LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = clsName;
        ::RegisterClassExW(&wc);
        clsRegistered = true;
    }

    ConfirmModalState st;
    st.title        = title;
    st.subtitle     = subtitle;
    st.message      = message;
    st.confirmLabel = confirmBtnLabel;
    st.cancelLabel  = cancelBtnLabel;
    st.hasCancel    = !cancelBtnLabel.empty();
    st.isDanger     = isDanger;
    st.theme        = theme;
    st.scale        = scale;

    int clientW = st.S(580);
    int textInnerW = clientW - st.S(68);
    int measuredTextH = st.S(90);
    {
        HDC hdcScr = ::GetDC(nullptr);
        if (hdcScr) {
            Gdiplus::Graphics g(hdcScr);
            Gdiplus::Font fontBody(UiFontFamily(), st.SF(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::RectF layoutRect(0.0f, 0.0f, (float)textInnerW, 2000.0f);
            Gdiplus::RectF boundRect;
            g.MeasureString(st.message.c_str(), -1, &fontBody, layoutRect, &boundRect);
            measuredTextH = std::max(st.S(80), (int)std::ceil(boundRect.Height) + st.S(16));
            ::ReleaseDC(nullptr, hdcScr);
        }
    }

    int cardH   = measuredTextH + st.S(32);
    int clientH = st.S(66) + st.S(14) + cardH + st.S(66);

    DWORD wndStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    DWORD wndExStyle = WS_EX_DLGMODALFRAME;
    RECT rcAdjust = { 0, 0, clientW, clientH };
    ::AdjustWindowRectEx(&rcAdjust, wndStyle, FALSE, wndExStyle);
    int dlgW = rcAdjust.right - rcAdjust.left;
    int dlgH = rcAdjust.bottom - rcAdjust.top;

    RECT rcParent = {};
    if (hParent && ::IsWindow(hParent)) {
        ::GetWindowRect(hParent, &rcParent);
    } else {
        rcParent = { 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
    }
    int x = rcParent.left + ((rcParent.right - rcParent.left) - dlgW) / 2;
    int y = rcParent.top  + ((rcParent.bottom - rcParent.top) - dlgH) / 2;

    if (hParent) ::EnableWindow(hParent, FALSE);

    HWND hDlg = ::CreateWindowExW(
        wndExStyle,
        clsName,
        title.c_str(),
        wndStyle,
        x, y, dlgW, dlgH,
        hParent, nullptr, ::GetModuleHandleW(nullptr), &st
    );

    MSG msg = {};
    while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
            ::SendMessageW(hDlg, WM_KEYDOWN, msg.wParam, msg.lParam);
            continue;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    if (hParent) {
        ::EnableWindow(hParent, TRUE);
        ::SetForegroundWindow(hParent);
    }
    return st.confirmed;
}

void WizardDialog::ShowMessageModal(
    HWND hParent,
    const std::wstring& title,
    const std::wstring& subtitle,
    const std::wstring& message,
    const ThemePalette& theme,
    float scale
) {
    ShowConfirmModal(hParent, title, subtitle, message, TR(L"Fermer", L"Close"), L"", false, theme, scale);
}

int WizardDialog::ShowContextMenuModal(
    HWND hParent,
    POINT ptScreen,
    const std::vector<CustomMenuEntry>& entries,
    const ThemePalette& theme,
    float scale
) {
    if (entries.empty()) return 0;

    static bool clsRegistered = false;
    const wchar_t* clsName = L"TNUninstallerContextMenu";
    if (!clsRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_DROPSHADOW;
        wc.lpfnWndProc   = ContextMenuWndProc;
        wc.hInstance     = ::GetModuleHandleW(nullptr);
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = clsName;
        ::RegisterClassExW(&wc);
        clsRegistered = true;
    }

    ContextMenuState st;
    st.entries = entries;
    st.theme   = theme;
    st.scale   = scale;

    int menuW = st.S(310);
    int curY  = st.S(6);
    for (const auto& e : st.entries) {
        int rowH = e.isSeparator ? st.S(10) : st.S(32);
        st.itemRects.push_back({ 0, curY, menuW, curY + rowH });
        curY += rowH;
    }
    int menuH = curY + st.S(6);

    int scrW = ::GetSystemMetrics(SM_CXSCREEN);
    int scrH = ::GetSystemMetrics(SM_CYSCREEN);
    int x = ptScreen.x;
    int y = ptScreen.y;
    if (x + menuW > scrW - 10) x = scrW - menuW - 10;
    if (y + menuH > scrH - 40) y = scrH - menuH - 40;

    HWND hMenuWnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        clsName,
        L"",
        WS_POPUP | WS_VISIBLE,
        x, y, menuW, menuH,
        hParent, nullptr, ::GetModuleHandleW(nullptr), &st
    );
    ::SetForegroundWindow(hMenuWnd);

    MSG msg = {};
    while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            st.done = true;
            ::DestroyWindow(hMenuWnd);
            break;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    return st.selectedCmdId;
}

bool WizardDialog::ShowModal(
    HWND hParent,
    const UninstallItem& item,
    bool isForceRemovalMode,
    const ThemePalette& theme,
    float scale
) {
    static bool classRegistered = false;
    const wchar_t* clsName = L"TNUninstallerWizardDlg";
    if (!classRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = WizardWndProc;
        wc.hInstance     = ::GetModuleHandleW(nullptr);
        wc.hIcon         = ::LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = clsName;
        ::RegisterClassExW(&wc);
        classRegistered = true;
    }

    HCURSOR hWaitCur = ::LoadCursorW(nullptr, IDC_WAIT);
    HCURSOR hOldCur  = ::SetCursor(hWaitCur);

    std::atomic<bool> cancelScan{false};
    WizardState st;
    st.pItem          = &item;
    st.isForceRemoval = isForceRemovalMode;
    st.theme          = theme;
    st.scale          = scale;
    st.traces         = WizardScanner::ScanAllLeftovers(item, cancelScan);

    ::SetCursor(hOldCur);

    DWORD wndStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    DWORD wndExStyle = WS_EX_DLGMODALFRAME;
    RECT rcAdjust = { 0, 0, st.S(1140), st.S(620) };
    ::AdjustWindowRectEx(&rcAdjust, wndStyle, FALSE, wndExStyle);
    int dlgW = rcAdjust.right - rcAdjust.left;
    int dlgH = rcAdjust.bottom - rcAdjust.top;

    RECT rcParent = {};
    ::GetWindowRect(hParent, &rcParent);
    int x = rcParent.left + ((rcParent.right - rcParent.left) - dlgW) / 2;
    int y = rcParent.top  + ((rcParent.bottom - rcParent.top) - dlgH) / 2;

    ::EnableWindow(hParent, FALSE);

    std::wstring wndTitle = isForceRemovalMode
        ? (TRS(L"Suppression forcée \u2014 ", L"Force Removal \u2014 ") + item.displayName)
        : (TRS(L"Recherche de traces résiduelles \u2014 ", L"Leftover Traces Scan \u2014 ") + item.displayName);

    HWND hDlg = ::CreateWindowExW(
        wndExStyle,
        clsName,
        wndTitle.c_str(),
        wndStyle,
        x, y, dlgW, dlgH,
        hParent, nullptr, ::GetModuleHandleW(nullptr), &st
    );

    MSG msg = {};
    while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0)) {
        if (!::IsDialogMessageW(hDlg, &msg)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }

    ::EnableWindow(hParent, TRUE);
    ::SetForegroundWindow(hParent);
    return st.cleanedAnything;
}

namespace {

enum OptionsHitId {
    OPT_HIT_NONE = 0,
    OPT_HIT_LANG_FR,
    OPT_HIT_LANG_EN,
    OPT_HIT_THEME_LIGHT,
    OPT_HIT_THEME_DARK,
    OPT_HIT_ZOOM_OUT,
    OPT_HIT_ZOOM_100,
    OPT_HIT_ZOOM_IN,
    OPT_HIT_SHOW_DOCK,
    OPT_HIT_SHOW_GRID,
    OPT_HIT_LARGE_25,
    OPT_HIT_LARGE_50,
    OPT_HIT_LARGE_100,
    OPT_HIT_LARGE_250,
    OPT_HIT_DUP_1K,
    OPT_HIT_DUP_64K,
    OPT_HIT_DUP_1M,
    OPT_HIT_DUP_10M,
    OPT_HIT_SILENT_UNINST,
    OPT_HIT_AUTO_LEFTOVERS,
    OPT_HIT_CONFIRM_UNINST,
    OPT_HIT_RECYCLE_BIN,
    OPT_HIT_SYS_COMPS,
    OPT_HIT_CLEAR_CACHE,
    OPT_HIT_ADMIN_RELAUNCH,
    OPT_HIT_RESET_DEFAULTS,
    OPT_HIT_CANCEL,
    OPT_HIT_SAVE,
    OPT_HIT_ACCENT_BASE    = 100,   // 100..105 accent swatches
    OPT_HIT_BANNER_BASE    = 120,   // 120..125 banner swatches
    OPT_HIT_COLORS_DEFAULT = 140,
    OPT_HIT_ACCENT_EDIT    = 141,
    OPT_HIT_BANNER_EDIT    = 142
};

struct ColorSwatch { const wchar_t* hex; const wchar_t* nameFr; const wchar_t* nameEn; };
const ColorSwatch kAccentSwatches[6] = {
    { L"#0F62FE", L"Bleu TN",         L"TN Blue" },
    { L"#2E8B7A", L"Sarcelle",        L"Teal" },
    { L"#EA670C", L"Orange TechNapa", L"TechNapa Orange" },
    { L"#6929C4", L"Violet",          L"Purple" },
    { L"#DA1E28", L"Rouge",           L"Red" },
    { L"#262626", L"Graphite",        L"Graphite" }
};
const ColorSwatch kBannerSwatches[6] = {
    { L"#16181D", L"Noir",           L"Black" },
    { L"#0B1F3A", L"Bleu nuit",      L"Midnight Blue" },
    { L"#0E3B36", L"Sarcelle foncé", L"Dark Teal" },
    { L"#3A1F0B", L"Brun",           L"Brown" },
    { L"#0F62FE", L"Bleu TN",        L"TN Blue" },
    { L"#E3E7ED", L"Gris clair",     L"Light Grey" }
};
constexpr int IDC_OPT_ACCENT_EDIT = 3001;
constexpr int IDC_OPT_BANNER_EDIT = 3002;

struct OptionsHitZone {
    int  id = OPT_HIT_NONE;
    RECT rc = {0, 0, 0, 0};
};

struct OptionsModalState {
    HWND           hWnd = nullptr;
    float          scale = 1.5f;
    bool           isAdmin = false;
    AppSettings    working;
    AppSettings    backup;
    ThemePalette   theme;
    OptionsResult  result;
    bool           done = false;
    bool           cacheClearedBadge = false;
    int            hoveredHitId = OPT_HIT_NONE;
    std::vector<OptionsHitZone> zones;

    // "Apparence - couleurs de contraste" hex fields
    HWND           hEditAccent = nullptr;
    HWND           hEditBanner = nullptr;
    HFONT          hEditFont = nullptr;
    HBRUSH         hEditBrush = nullptr;
    bool           syncingEdits = false;
    RECT           rcAccentEdit = {0, 0, 0, 0};
    RECT           rcBannerEdit = {0, 0, 0, 0};

    void RebuildTheme() {
        theme = ThemePalette::FromSettings(working);
        if (hEditBrush) ::DeleteObject(hEditBrush);
        hEditBrush = ::CreateSolidBrush(theme.panelAlt);
    }
    void SyncEdits() {
        syncingEdits = true;
        if (hEditAccent) ::SetWindowTextW(hEditAccent, working.accentColor.c_str());
        if (hEditBanner) ::SetWindowTextW(hEditBanner, working.bannerColor.c_str());
        syncingEdits = false;
    }

    int   S(int v) const    { return static_cast<int>(std::round(v * scale)); }
    float SF(float v) const { return v * scale; }

    void AddZone(int id, float x, float y, float w, float h) {
        zones.push_back({ id, { (LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h) } });
    }
};

void DrawToggleSwitch(
    Gdiplus::Graphics& g,
    float x, float y, float w, float h,
    bool checked, bool hovered,
    const ThemePalette& theme
) {
    Gdiplus::RectF r(x, y, w, h);
    Gdiplus::Color bgCol = checked
        ? ToGdip(theme.accent)
        : (hovered ? ToGdip(theme.borderStrong) : ToGdip(theme.border));
    Gdiplus::SolidBrush bgBrush(bgCol);
    FillRoundRectGdip(g, r, h * 0.5f, bgBrush);

    float pad = h * 0.14f;
    float knobD = h - pad * 2.0f;
    float knobX = checked ? (x + w - pad - knobD) : (x + pad);
    Gdiplus::SolidBrush knobBrush(Gdiplus::Color(255, 255, 255, 255));
    g.FillEllipse(&knobBrush, knobX, y + pad, knobD, knobD);
}

void DrawSegmentPill(
    Gdiplus::Graphics& g,
    float x, float y, float w, float h,
    const wchar_t* text,
    bool active, bool hovered,
    const Gdiplus::Font& font,
    const ThemePalette& theme,
    float radius
) {
    Gdiplus::RectF r(x, y, w, h);
    Gdiplus::Color bgCol = active
        ? ToGdip(hovered ? theme.accentHover : theme.accent)
        : (hovered ? ToGdip(theme.pillHover) : ToGdip(theme.pill));
    Gdiplus::Color txtCol = active ? ToGdip(theme.accentText) : ToGdip(theme.text);

    Gdiplus::SolidBrush bg(bgCol);
    FillRoundRectGdip(g, r, std::max(radius, h * 0.30f), bg);

    Gdiplus::SolidBrush txtB(txtCol);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(text, -1, &font, r, &sf, &txtB);
}

LRESULT CALLBACK OptionsModalWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OptionsModalState* st = reinterpret_cast<OptionsModalState*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));

    switch (msg) {
    case WM_NCCREATE: {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<OptionsModalState*>(cs->lpCreateParams);
        st->hWnd = hWnd;
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }

    case WM_MOUSEMOVE: {
        if (!st) break;
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int newHover = OPT_HIT_NONE;
        for (const auto& z : st->zones) {
            if (::PtInRect(&z.rc, pt)) {
                newHover = z.id;
                break;
            }
        }
        if (newHover != st->hoveredHitId) {
            st->hoveredHitId = newHover;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        ::SetCursor(::LoadCursorW(nullptr, newHover != OPT_HIT_NONE ? IDC_HAND : IDC_ARROW));
        return 0;
    }

    case WM_LBUTTONDOWN: {
        if (!st) break;
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int hit = OPT_HIT_NONE;
        for (const auto& z : st->zones) {
            if (::PtInRect(&z.rc, pt)) {
                hit = z.id;
                break;
            }
        }
        if (hit == OPT_HIT_NONE) return 0;

        if (hit >= OPT_HIT_ACCENT_BASE && hit < OPT_HIT_ACCENT_BASE + 6) {
            st->working.accentColor = kAccentSwatches[hit - OPT_HIT_ACCENT_BASE].hex;
            st->RebuildTheme();
            st->SyncEdits();
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        if (hit >= OPT_HIT_BANNER_BASE && hit < OPT_HIT_BANNER_BASE + 6) {
            st->working.bannerColor = kBannerSwatches[hit - OPT_HIT_BANNER_BASE].hex;
            st->RebuildTheme();
            st->SyncEdits();
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }
        if (hit == OPT_HIT_COLORS_DEFAULT) {
            st->working.accentColor.clear();
            st->working.bannerColor.clear();
            st->RebuildTheme();
            st->SyncEdits();
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }

        switch (hit) {
        case OPT_HIT_LANG_FR:
            st->working.lang = AppLanguage::French;
            AppSettings::Instance().lang = AppLanguage::French;
            ::SetWindowTextW(hWnd, L"Options & Préférences \u2014 TNUninstaller");
            break;
        case OPT_HIT_LANG_EN:
            st->working.lang = AppLanguage::English;
            AppSettings::Instance().lang = AppLanguage::English;
            ::SetWindowTextW(hWnd, L"Options & Preferences \u2014 TNUninstaller");
            break;
        case OPT_HIT_THEME_LIGHT:
            st->working.darkTheme = false;
            st->RebuildTheme();
            break;
        case OPT_HIT_THEME_DARK:
            st->working.darkTheme = true;
            st->RebuildTheme();
            break;
        case OPT_HIT_ZOOM_OUT:
            st->working.zoomPercent = std::max(80, st->working.zoomPercent - 10);
            break;
        case OPT_HIT_ZOOM_100:
            st->working.zoomPercent = 100;
            break;
        case OPT_HIT_ZOOM_IN:
            st->working.zoomPercent = std::min(200, st->working.zoomPercent + 10);
            break;
        case OPT_HIT_SHOW_DOCK:
            st->working.showRightDock = !st->working.showRightDock;
            break;
        case OPT_HIT_SHOW_GRID:
            st->working.showGridLines = !st->working.showGridLines;
            break;
        case OPT_HIT_LARGE_25:  st->working.largeFileMinMB = 25;  break;
        case OPT_HIT_LARGE_50:  st->working.largeFileMinMB = 50;  break;
        case OPT_HIT_LARGE_100: st->working.largeFileMinMB = 100; break;
        case OPT_HIT_LARGE_250: st->working.largeFileMinMB = 250; break;
        case OPT_HIT_DUP_1K:    st->working.duplicateMinKB = 1;     break;
        case OPT_HIT_DUP_64K:   st->working.duplicateMinKB = 64;    break;
        case OPT_HIT_DUP_1M:    st->working.duplicateMinKB = 1024;  break;
        case OPT_HIT_DUP_10M:   st->working.duplicateMinKB = 10240; break;
        case OPT_HIT_SILENT_UNINST:
            st->working.silentUninstall = !st->working.silentUninstall;
            break;
        case OPT_HIT_AUTO_LEFTOVERS:
            st->working.autoScanLeftovers = !st->working.autoScanLeftovers;
            break;
        case OPT_HIT_CONFIRM_UNINST:
            st->working.confirmUninstall = !st->working.confirmUninstall;
            break;
        case OPT_HIT_RECYCLE_BIN:
            st->working.useRecycleBin = !st->working.useRecycleBin;
            break;
        case OPT_HIT_SYS_COMPS:
            st->working.showSystemComps = !st->working.showSystemComps;
            break;
        case OPT_HIT_CLEAR_CACHE:
            st->result.clearCacheRequested = true;
            st->cacheClearedBadge = true;
            break;
        case OPT_HIT_ADMIN_RELAUNCH:
            if (!st->isAdmin) {
                AppSettings::Instance() = st->working;
                AppSettings::Instance().Save();
                st->result.changed = true;
                st->result.relaunchAdminRequested = true;
                st->done = true;
                ::DestroyWindow(hWnd);
                return 0;
            }
            break;
        case OPT_HIT_RESET_DEFAULTS:
            st->working = AppSettings{};
            AppSettings::Instance().lang = st->working.lang;
            st->RebuildTheme();
            st->SyncEdits();
            ::SetWindowTextW(hWnd, L"Options & Préférences \u2014 TNUninstaller");
            break;
        case OPT_HIT_CANCEL:
            AppSettings::Instance() = st->backup;
            st->result.changed = false;
            st->result.clearCacheRequested = false;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        case OPT_HIT_SAVE:
            AppSettings::Instance() = st->working;
            AppSettings::Instance().Save();
            st->result.changed = true;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }

        ::InvalidateRect(hWnd, nullptr, FALSE);
        return 0;
    }

    case WM_COMMAND:
        if (st && HIWORD(wParam) == EN_CHANGE && !st->syncingEdits) {
            int id = LOWORD(wParam);
            if (id == IDC_OPT_ACCENT_EDIT || id == IDC_OPT_BANNER_EDIT) {
                wchar_t buf[32] = {};
                ::GetWindowTextW(reinterpret_cast<HWND>(lParam), buf, 32);
                std::wstring txt = Trim(buf);
                COLORREF c = 0;
                if (txt.empty() || ParseHexColor(txt, c)) {   // empty = theme color; partial input is ignored
                    std::wstring norm = txt.empty() ? std::wstring() : NormalizeHexColor(txt);
                    if (id == IDC_OPT_ACCENT_EDIT) st->working.accentColor = norm;
                    else                           st->working.bannerColor = norm;
                    st->RebuildTheme();
                    ::InvalidateRect(hWnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        break;

    case WM_CTLCOLOREDIT:
        if (st && st->hEditBrush) {
            HDC hdcEdit = reinterpret_cast<HDC>(wParam);
            ::SetTextColor(hdcEdit, st->theme.text);
            ::SetBkColor(hdcEdit, st->theme.panelAlt);
            return reinterpret_cast<LRESULT>(st->hEditBrush);
        }
        break;

    case WM_KEYDOWN:
        if (!st) break;
        if (wParam == VK_ESCAPE) {
            AppSettings::Instance() = st->backup;
            st->result.changed = false;
            st->result.clearCacheRequested = false;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        if (wParam == VK_RETURN) {
            AppSettings::Instance() = st->working;
            AppSettings::Instance().Save();
            st->result.changed = true;
            st->done = true;
            ::DestroyWindow(hWnd);
            return 0;
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = ::BeginPaint(hWnd, &ps);
        if (st) {
            RECT rc;
            ::GetClientRect(hWnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            HDC memDC = ::CreateCompatibleDC(hdc);
            HBITMAP memBmp = ::CreateCompatibleBitmap(hdc, w, h);
            HBITMAP oldBmp = static_cast<HBITMAP>(::SelectObject(memDC, memBmp));

            Gdiplus::Graphics g(memDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            st->zones.clear();

            // Background
            Gdiplus::SolidBrush bgBrush(ToGdip(st->theme.bg));
            g.FillRectangle(&bgBrush, 0, 0, w, h);

            int headerH = st->S(68);
            int footerH = st->S(64);
            Gdiplus::SolidBrush panelBrush(ToGdip(st->theme.panel));
            g.FillRectangle(&panelBrush, 0, 0, w, headerH);
            g.FillRectangle(&panelBrush, 0, h - footerH, w, footerH);

            Gdiplus::Pen borderPen(ToGdip(st->theme.cardBorder), 1.0f);
            g.DrawLine(&borderPen, 0, headerH, w, headerH);
            g.DrawLine(&borderPen, 0, h - footerH, w, h - footerH);

            // Logo tile (accent, radius 11) with the settings gear pictogram
            {
                Gdiplus::RectF tile(st->SF(16.0f), st->SF(14.0f), st->SF(40.0f), st->SF(40.0f));
                Gdiplus::SolidBrush tileBr(ToGdip(st->theme.accent));
                FillRoundRectGdip(g, tile, st->SF(11.0f), tileBr);
                float cx = tile.X + tile.Width * 0.5f;
                float cy = tile.Y + tile.Height * 0.5f;
                Gdiplus::Pen gearPen(ToGdip(st->theme.accentText), st->SF(2.0f));
                gearPen.SetStartCap(Gdiplus::LineCapRound);
                gearPen.SetEndCap(Gdiplus::LineCapRound);
                g.DrawEllipse(&gearPen, cx - st->SF(3.5f), cy - st->SF(3.5f), st->SF(7.0f), st->SF(7.0f));
                for (int i = 0; i < 8; ++i) {
                    float a = i * 3.14159265f / 4.0f;
                    g.DrawLine(&gearPen,
                        cx + std::cos(a) * st->SF(7.0f), cy + std::sin(a) * st->SF(7.0f),
                        cx + std::cos(a) * st->SF(10.0f), cy + std::sin(a) * st->SF(10.0f));
                }
            }

            Gdiplus::FontFamily ff(UiFontFamily());
            Gdiplus::FontFamily ffSemi(UiFontFamily(true));
            Gdiplus::Font fHeader(&ffSemi, st->SF(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fSecTitle(&ffSemi, st->SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fLabel(&ff, st->SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fLabelBold(&ffSemi, st->SF(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font fSub(&ff, st->SF(11.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            Gdiplus::SolidBrush textBrush(ToGdip(st->theme.text));
            Gdiplus::SolidBrush mutedBrush(ToGdip(st->theme.muted));
            Gdiplus::SolidBrush accentBrush(ToGdip(st->theme.accent));

            g.DrawString(
                TR(L"Options & Préférences", L"Options & Preferences"),
                -1, &fHeader, Gdiplus::PointF(st->SF(64.0f), st->SF(13.0f)), &textBrush);
            g.DrawString(
                TR(L"Personnalisation de l'interface, langue, sécurité et seuils d'analyse",
                   L"Customize interface appearance, language, safety and scan thresholds"),
                -1, &fSub, Gdiplus::PointF(st->SF(64.0f), st->SF(38.0f)), &mutedBrush);

            // Layout 2 columns
            float pad = st->SF(16.0f);
            float colGap = st->SF(16.0f);
            float colW = (w - pad * 2.0f - colGap) * 0.5f;
            float leftX = pad;
            float rightX = pad + colW + colGap;
            float topY = headerH + pad;

            // =========================================================
            // LEFT CARD 1: INTERFACE & AFFICHAGE
            // =========================================================
            float card1H = st->SF(286.0f);
            Gdiplus::RectF rcLeft1(leftX, topY, colW, card1H);
            FillRoundRectGdip(g, rcLeft1, st->SF(12.0f), panelBrush);
            DrawRoundRectGdip(g, rcLeft1, st->SF(12.0f), borderPen);

            g.DrawString(
                TR(L"INTERFACE & AFFICHAGE", L"INTERFACE & DISPLAY"),
                -1, &fSecTitle, Gdiplus::PointF(leftX + st->SF(14.0f), topY + st->SF(12.0f)), &accentBrush);

            float rowY = topY + st->SF(42.0f);
            float rowStep = st->SF(47.0f);
            float ctrlRight = leftX + colW - st->SF(14.0f);

            // Row 1: Language
            g.DrawString(TR(L"Langue de l'interface", L"Interface Language"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
            g.DrawString(TR(L"Traduction instantanée FR / EN", L"Instant FR / EN translation"), -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
            {
                float bw = st->SF(102.0f), bh = st->SF(28.0f), gap = st->SF(6.0f);
                float bx1 = ctrlRight - bw * 2.0f - gap;
                float bx2 = ctrlRight - bw;
                float by = rowY + st->SF(3.0f);
                DrawSegmentPill(g, bx1, by, bw, bh, L"Fran\u00e7ais (FR)",
                    st->working.lang == AppLanguage::French, st->hoveredHitId == OPT_HIT_LANG_FR,
                    fLabelBold, st->theme, st->SF(5.0f));
                DrawSegmentPill(g, bx2, by, bw, bh, L"English (EN)",
                    st->working.lang == AppLanguage::English, st->hoveredHitId == OPT_HIT_LANG_EN,
                    fLabelBold, st->theme, st->SF(5.0f));
                st->AddZone(OPT_HIT_LANG_FR, bx1, by, bw, bh);
                st->AddZone(OPT_HIT_LANG_EN, bx2, by, bw, bh);
            }

            // Row 2: Visual Theme
            rowY += rowStep;
            g.DrawString(TR(L"Thème visuel", L"Visual Theme"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
            g.DrawString(TR(L"Charte TechNapa claire ou sombre", L"TechNapa Light or Dark palette"), -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
            {
                float bw = st->SF(102.0f), bh = st->SF(28.0f), gap = st->SF(6.0f);
                float bx1 = ctrlRight - bw * 2.0f - gap;
                float bx2 = ctrlRight - bw;
                float by = rowY + st->SF(3.0f);
                DrawSegmentPill(g, bx1, by, bw, bh, TR(L"Clair Pro", L"Light Pro"),
                    !st->working.darkTheme, st->hoveredHitId == OPT_HIT_THEME_LIGHT,
                    fLabelBold, st->theme, st->SF(5.0f));
                DrawSegmentPill(g, bx2, by, bw, bh, TR(L"Sombre Sobre", L"Dark Sober"),
                    st->working.darkTheme, st->hoveredHitId == OPT_HIT_THEME_DARK,
                    fLabelBold, st->theme, st->SF(5.0f));
                st->AddZone(OPT_HIT_THEME_LIGHT, bx1, by, bw, bh);
                st->AddZone(OPT_HIT_THEME_DARK, bx2, by, bw, bh);
            }

            // Row 3: UI Zoom
            rowY += rowStep;
            g.DrawString(TR(L"Échelle de l'interface (4K)", L"UI Scaling / Zoom (4K)"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
            g.DrawString(TR(L"Ajuste la taille des textes et icônes", L"Adjusts text, row height and icon size"), -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
            {
                float bh = st->SF(28.0f), bSmall = st->SF(32.0f), bMid = st->SF(66.0f), gap = st->SF(5.0f);
                float bx3 = ctrlRight - bSmall;
                float bx2 = bx3 - gap - bMid;
                float bx1 = bx2 - gap - bSmall;
                float by  = rowY + st->SF(3.0f);
                std::wstring zTxt = std::to_wstring(st->working.zoomPercent) + L"%";
                DrawSegmentPill(g, bx1, by, bSmall, bh, L"\u2212", false, st->hoveredHitId == OPT_HIT_ZOOM_OUT, fLabelBold, st->theme, st->SF(5.0f));
                DrawSegmentPill(g, bx2, by, bMid, bh, zTxt.c_str(), st->working.zoomPercent == 100, st->hoveredHitId == OPT_HIT_ZOOM_100, fLabelBold, st->theme, st->SF(5.0f));
                DrawSegmentPill(g, bx3, by, bSmall, bh, L"+", false, st->hoveredHitId == OPT_HIT_ZOOM_IN, fLabelBold, st->theme, st->SF(5.0f));
                st->AddZone(OPT_HIT_ZOOM_OUT, bx1, by, bSmall, bh);
                st->AddZone(OPT_HIT_ZOOM_100, bx2, by, bMid, bh);
                st->AddZone(OPT_HIT_ZOOM_IN,  bx3, by, bSmall, bh);
            }

            // Row 4: Show Right Dock
            rowY += rowStep;
            g.DrawString(TR(L"Panneau latéral droit (Inspecteur)", L"Right Inspector Panel"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
            g.DrawString(TR(L"Affiche les détails et actions rapides", L"Displays item details and quick actions"), -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
            {
                float swW = st->SF(44.0f), swH = st->SF(24.0f);
                float sx = ctrlRight - swW, sy = rowY + st->SF(5.0f);
                DrawToggleSwitch(g, sx, sy, swW, swH, st->working.showRightDock, st->hoveredHitId == OPT_HIT_SHOW_DOCK, st->theme);
                st->AddZone(OPT_HIT_SHOW_DOCK, sx, sy, swW, swH);
            }

            // Row 5: Show Gridlines
            rowY += rowStep;
            g.DrawString(TR(L"Quadrillage du tableau", L"Table Gridlines"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
            g.DrawString(TR(L"Sépare visuellement les lignes et colonnes", L"Draws subtle horizontal & vertical gridlines"), -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
            {
                float swW = st->SF(44.0f), swH = st->SF(24.0f);
                float sx = ctrlRight - swW, sy = rowY + st->SF(5.0f);
                DrawToggleSwitch(g, sx, sy, swW, swH, st->working.showGridLines, st->hoveredHitId == OPT_HIT_SHOW_GRID, st->theme);
                st->AddZone(OPT_HIT_SHOW_GRID, sx, sy, swW, swH);
            }

            // =========================================================
            // LEFT CARD 2: SEUILS DU NETTOYAGE SYSTÈME
            // =========================================================
            float card2Y = topY + card1H + st->SF(14.0f);
            float card2H = st->SF(148.0f);
            Gdiplus::RectF rcLeft2(leftX, card2Y, colW, card2H);
            FillRoundRectGdip(g, rcLeft2, st->SF(12.0f), panelBrush);
            DrawRoundRectGdip(g, rcLeft2, st->SF(12.0f), borderPen);

            g.DrawString(
                TR(L"SEUILS DU NETTOYAGE SYSTÈME", L"SYSTEM CLEANER THRESHOLDS"),
                -1, &fSecTitle, Gdiplus::PointF(leftX + st->SF(14.0f), card2Y + st->SF(12.0f)), &accentBrush);

            float c2RowY = card2Y + st->SF(42.0f);
            g.DrawString(TR(L"Fichiers volumineux (Min.)", L"Large Files (Min. size)"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), c2RowY + st->SF(4.0f)), &textBrush);
            {
                float bw = st->SF(52.0f), bh = st->SF(26.0f), gap = st->SF(4.0f);
                float startX = ctrlRight - (bw * 4.0f + gap * 3.0f);
                uint32_t vals[4] = { 25, 50, 100, 250 };
                int hits[4] = { OPT_HIT_LARGE_25, OPT_HIT_LARGE_50, OPT_HIT_LARGE_100, OPT_HIT_LARGE_250 };
                for (int i = 0; i < 4; ++i) {
                    float bx = startX + i * (bw + gap);
                    std::wstring lbl = std::to_wstring(vals[i]) + (st->working.lang == AppLanguage::English ? L" MB" : L" Mo");
                    DrawSegmentPill(g, bx, c2RowY + st->SF(2.0f), bw, bh, lbl.c_str(),
                        st->working.largeFileMinMB == vals[i], st->hoveredHitId == hits[i],
                        fSub, st->theme, st->SF(4.0f));
                    st->AddZone(hits[i], bx, c2RowY + st->SF(2.0f), bw, bh);
                }
            }

            c2RowY += st->SF(48.0f);
            g.DrawString(TR(L"Doublons (Taille min.)", L"Duplicates (Min. size)"), -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), c2RowY + st->SF(4.0f)), &textBrush);
            {
                float bw = st->SF(52.0f), bh = st->SF(26.0f), gap = st->SF(4.0f);
                float startX = ctrlRight - (bw * 4.0f + gap * 3.0f);
                uint32_t vals[4] = { 1, 64, 1024, 10240 };
                const wchar_t* lblFR[4] = { L"1 Ko", L"64 Ko", L"1 Mo", L"10 Mo" };
                const wchar_t* lblEN[4] = { L"1 KB", L"64 KB", L"1 MB", L"10 MB" };
                int hits[4] = { OPT_HIT_DUP_1K, OPT_HIT_DUP_64K, OPT_HIT_DUP_1M, OPT_HIT_DUP_10M };
                for (int i = 0; i < 4; ++i) {
                    float bx = startX + i * (bw + gap);
                    const wchar_t* lbl = (st->working.lang == AppLanguage::English) ? lblEN[i] : lblFR[i];
                    DrawSegmentPill(g, bx, c2RowY + st->SF(2.0f), bw, bh, lbl,
                        st->working.duplicateMinKB == vals[i], st->hoveredHitId == hits[i],
                        fSub, st->theme, st->SF(4.0f));
                    st->AddZone(hits[i], bx, c2RowY + st->SF(2.0f), bw, bh);
                }
            }

            // =========================================================
            // RIGHT CARD 1: DÉSINSTALLATION & SÉCURITÉ
            // =========================================================
            float rCard1H = st->SF(286.0f);
            Gdiplus::RectF rcRight1(rightX, topY, colW, rCard1H);
            FillRoundRectGdip(g, rcRight1, st->SF(12.0f), panelBrush);
            DrawRoundRectGdip(g, rcRight1, st->SF(12.0f), borderPen);

            g.DrawString(
                TR(L"DÉSINSTALLATION & SÉCURITÉ", L"UNINSTALLER & SAFETY"),
                -1, &fSecTitle, Gdiplus::PointF(rightX + st->SF(14.0f), topY + st->SF(12.0f)), &accentBrush);

            float rRowY = topY + st->SF(42.0f);
            float rCtrlRight = rightX + colW - st->SF(14.0f);

            auto drawToggleRow = [&](const wchar_t* title, const wchar_t* desc, bool val, int hitId) {
                g.DrawString(title, -1, &fLabelBold, Gdiplus::PointF(rightX + st->SF(14.0f), rRowY), &textBrush);
                g.DrawString(desc, -1, &fSub, Gdiplus::PointF(rightX + st->SF(14.0f), rRowY + st->SF(17.0f)), &mutedBrush);
                float swW = st->SF(44.0f), swH = st->SF(24.0f);
                float sx = rCtrlRight - swW, sy = rRowY + st->SF(5.0f);
                DrawToggleSwitch(g, sx, sy, swW, swH, val, st->hoveredHitId == hitId, st->theme);
                st->AddZone(hitId, sx, sy, swW, swH);
                rRowY += rowStep;
            };

            drawToggleRow(
                TR(L"Désinstallation silencieuse automatique", L"Automatic Silent Uninstall"),
                TR(L"Évite les popups en anglais des désinstalleurs tiers", L"Suppresses third-party uninstaller dialogs when possible"),
                st->working.silentUninstall, OPT_HIT_SILENT_UNINST);

            drawToggleRow(
                TR(L"Scan automatique des résidus après désinstall.", L"Auto-Scan Leftovers After Uninstall"),
                TR(L"Lance immédiatement la recherche de fichiers/clés orphelins", L"Immediately scans for leftover files and registry keys"),
                st->working.autoScanLeftovers, OPT_HIT_AUTO_LEFTOVERS);

            drawToggleRow(
                TR(L"Demander confirmation avant désinstallation", L"Confirm Before Uninstalling"),
                TR(L"Affiche la boîte de confirmation TechNapa avant lancement", L"Shows TechNapa confirmation dialog before running uninstaller"),
                st->working.confirmUninstall, OPT_HIT_CONFIRM_UNINST);

            drawToggleRow(
                TR(L"Envoyer les fichiers supprimés à la Corbeille", L"Send Deleted Files to Recycle Bin"),
                TR(L"Permet de restaurer les fichiers en cas de suppression par erreur", L"Allows restoring deleted files from Windows Recycle Bin"),
                st->working.useRecycleBin, OPT_HIT_RECYCLE_BIN);

            drawToggleRow(
                TR(L"Afficher les composants système Windows", L"Show Hidden Windows System Components"),
                TR(L"Inclut les entrées techniques masquées (SystemComponent=1)", L"Includes technical registry entries marked SystemComponent"),
                st->working.showSystemComps, OPT_HIT_SYS_COMPS);

            // =========================================================
            // RIGHT CARD 2: MAINTENANCE & PRIVILÈGES
            // =========================================================
            float rCard2Y = topY + rCard1H + st->SF(14.0f);
            float rCard2H = st->SF(148.0f);
            Gdiplus::RectF rcRight2(rightX, rCard2Y, colW, rCard2H);
            FillRoundRectGdip(g, rcRight2, st->SF(12.0f), panelBrush);
            DrawRoundRectGdip(g, rcRight2, st->SF(12.0f), borderPen);

            g.DrawString(
                TR(L"MAINTENANCE & PRIVILÈGES", L"MAINTENANCE & PRIVILEGES"),
                -1, &fSecTitle, Gdiplus::PointF(rightX + st->SF(14.0f), rCard2Y + st->SF(12.0f)), &accentBrush);

            float mRowY = rCard2Y + st->SF(42.0f);
            g.DrawString(TR(L"Cache des tailles d'installation", L"Installation Size Cache"), -1, &fLabelBold, Gdiplus::PointF(rightX + st->SF(14.0f), mRowY), &textBrush);
            g.DrawString(TR(L"Force le recalcul complet de l'espace occupé", L"Forces a full recalculation of installed program sizes"), -1, &fSub, Gdiplus::PointF(rightX + st->SF(14.0f), mRowY + st->SF(17.0f)), &mutedBrush);
            {
                float bw = st->SF(152.0f), bh = st->SF(28.0f);
                float bx = rCtrlRight - bw, by = mRowY + st->SF(3.0f);
                const wchar_t* btnTxt = st->cacheClearedBadge
                    ? TR(L"Recalcul programmé", L"Scheduled on Save")
                    : TR(L"Vider & Recalculer", L"Clear & Recalculate");
                DrawSegmentPill(g, bx, by, bw, bh, btnTxt,
                    st->cacheClearedBadge, st->hoveredHitId == OPT_HIT_CLEAR_CACHE,
                    fLabelBold, st->theme, st->SF(5.0f));
                st->AddZone(OPT_HIT_CLEAR_CACHE, bx, by, bw, bh);
            }

            mRowY += st->SF(48.0f);
            g.DrawString(TR(L"Privilèges Administrateur", L"Administrator Privileges"), -1, &fLabelBold, Gdiplus::PointF(rightX + st->SF(14.0f), mRowY), &textBrush);
            g.DrawString(
                st->isAdmin
                    ? TR(L"Exécution actuelle avec droits Administrateur complets", L"Currently running with full Administrator privileges")
                    : TR(L"Requis pour supprimer certains logiciels HKLM", L"Required to remove system-wide HKLM programs"),
                -1, &fSub, Gdiplus::PointF(rightX + st->SF(14.0f), mRowY + st->SF(17.0f)), &mutedBrush);
            {
                float bw = st->SF(152.0f), bh = st->SF(28.0f);
                float bx = rCtrlRight - bw, by = mRowY + st->SF(3.0f);
                if (st->isAdmin) {
                    Gdiplus::RectF rBadge(bx, by, bw, bh);
                    Gdiplus::SolidBrush okBg(Gdiplus::Color(35, 25, 128, 56));
                    Gdiplus::Pen okPen(ToGdip(st->theme.success), 1.0f);
                    FillRoundRectGdip(g, rBadge, st->SF(5.0f), okBg);
                    DrawRoundRectGdip(g, rBadge, st->SF(5.0f), okPen);
                    Gdiplus::SolidBrush okTxt(ToGdip(st->theme.success));
                    Gdiplus::StringFormat sf;
                    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                    g.DrawString(TR(L"Administrateur Actif", L"Administrator Active"), -1, &fLabelBold, rBadge, &sf, &okTxt);
                } else {
                    DrawSegmentPill(g, bx, by, bw, bh, TR(L"Relancer en Admin", L"Relaunch as Admin"),
                        false, st->hoveredHitId == OPT_HIT_ADMIN_RELAUNCH,
                        fLabelBold, st->theme, st->SF(5.0f));
                    st->AddZone(OPT_HIT_ADMIN_RELAUNCH, bx, by, bw, bh);
                }
            }

            // =========================================================
            // FULL-WIDTH CARD: APPARENCE - COULEURS DE CONTRASTE
            // =========================================================
            {
                float cardY = topY + card1H + st->SF(14.0f) + card2H + st->SF(14.0f);
                float cardW = (float)w - pad * 2.0f;
                float cardH = st->SF(168.0f);
                Gdiplus::RectF rcCard(leftX, cardY, cardW, cardH);
                FillRoundRectGdip(g, rcCard, st->SF(12.0f), panelBrush);
                DrawRoundRectGdip(g, rcCard, st->SF(12.0f), borderPen);

                g.DrawString(TR(L"APPARENCE \u2014 COULEURS DE CONTRASTE", L"APPEARANCE \u2014 CONTRAST COLORS"),
                    -1, &fSecTitle, Gdiplus::PointF(leftX + st->SF(14.0f), cardY + st->SF(12.0f)), &accentBrush);

                float cRight = leftX + cardW - st->SF(14.0f);
                {
                    float bw = st->SF(170.0f), bh = st->SF(28.0f);
                    float bx = cRight - bw, by = cardY + st->SF(8.0f);
                    DrawSegmentPill(g, bx, by, bw, bh, TR(L"Couleurs par défaut", L"Default Colors"),
                        false, st->hoveredHitId == OPT_HIT_COLORS_DEFAULT, fLabelBold, st->theme, st->SF(10.0f));
                    st->AddZone(OPT_HIT_COLORS_DEFAULT, bx, by, bw, bh);
                }

                float editW = st->SF(112.0f), editH = st->SF(30.0f);
                float swD = st->SF(26.0f), swGap = st->SF(10.0f);
                float editX = cRight - editW;
                float swStartX = editX - st->SF(18.0f) - (swD * 6.0f + swGap * 5.0f);

                auto drawColorRow = [&](float rowY, const wchar_t* title, const wchar_t* desc,
                                        const ColorSwatch (&sw)[6], const std::wstring& current, bool accentRow,
                                        int hitBase, HWND hEdit, RECT& rcEditStore) {
                    g.DrawString(title, -1, &fLabelBold, Gdiplus::PointF(leftX + st->SF(14.0f), rowY), &textBrush);
                    g.DrawString(desc, -1, &fSub, Gdiplus::PointF(leftX + st->SF(14.0f), rowY + st->SF(17.0f)), &mutedBrush);
                    float cy = rowY + st->SF(17.0f);
                    for (int i = 0; i < 6; ++i) {
                        COLORREF c = 0;
                        ParseHexColor(sw[i].hex, c);
                        float sx = swStartX + i * (swD + swGap);
                        bool selected = (_wcsicmp(current.c_str(), sw[i].hex) == 0) || (current.empty() && accentRow && i == 0 && !st->theme.isDark);
                        bool hov = (st->hoveredHitId == hitBase + i);
                        if (selected || hov) {
                            Gdiplus::Pen ring(ToGdip(selected ? st->theme.text : st->theme.borderStrong), st->SF(2.0f));
                            g.DrawEllipse(&ring, sx - st->SF(3.0f), cy - swD * 0.5f - st->SF(3.0f), swD + st->SF(6.0f), swD + st->SF(6.0f));
                        }
                        Gdiplus::SolidBrush swBr(ToGdip(c));
                        g.FillEllipse(&swBr, sx, cy - swD * 0.5f, swD, swD);
                        Gdiplus::Pen edge(ToGdip(st->theme.cardBorder), 1.0f);
                        g.DrawEllipse(&edge, sx, cy - swD * 0.5f, swD, swD);
                        st->AddZone(hitBase + i, sx - st->SF(3.0f), cy - swD * 0.5f - st->SF(3.0f), swD + st->SF(6.0f), swD + st->SF(6.0f));
                    }
                    // #RRGGBB field (borderless EDIT inside a rounded frame)
                    Gdiplus::RectF fr(editX, cy - editH * 0.5f, editW, editH);
                    Gdiplus::SolidBrush frBr(ToGdip(st->theme.panelAlt));
                    FillRoundRectGdip(g, fr, st->SF(8.0f), frBr);
                    DrawRoundRectGdip(g, fr, st->SF(8.0f), borderPen);
                    if (hEdit) {
                        int ih = st->S(20);
                        RECT want = { (LONG)(fr.X + st->SF(10.0f)), (LONG)(fr.Y + (editH - ih) * 0.5f),
                                      (LONG)(fr.GetRight() - st->SF(8.0f)), (LONG)(fr.Y + (editH - ih) * 0.5f) + ih };
                        if (!::EqualRect(&want, &rcEditStore)) {
                            rcEditStore = want;
                            ::MoveWindow(hEdit, want.left, want.top, want.right - want.left, want.bottom - want.top, TRUE);
                        }
                    }
                };

                drawColorRow(cardY + st->SF(46.0f),
                    TR(L"Boutons principaux & sélection", L"Primary buttons & selection"),
                    TR(L"Couleur d'accent (vide = couleur du thème)", L"Accent color (empty = theme color)"),
                    kAccentSwatches, st->working.accentColor, true, OPT_HIT_ACCENT_BASE, st->hEditAccent, st->rcAccentEdit);
                drawColorRow(cardY + st->SF(92.0f),
                    TR(L"Bandeau de contraste", L"Contrast banner"),
                    TR(L"Bandeau d'état sous la barre supérieure", L"Status banner below the top bar"),
                    kBannerSwatches, st->working.bannerColor, false, OPT_HIT_BANNER_BASE, st->hEditBanner, st->rcBannerEdit);

                // Live preview: banner strip + primary button
                float pvY = cardY + st->SF(132.0f);
                Gdiplus::RectF pv(leftX + st->SF(14.0f), pvY, cardW - st->SF(28.0f), st->SF(26.0f));
                Gdiplus::SolidBrush pvBr(ToGdip(st->theme.banner));
                FillRoundRectGdip(g, pv, st->SF(8.0f), pvBr);
                Gdiplus::Pen pvLine(ToGdip(st->theme.bannerLine), 1.0f);
                DrawRoundRectGdip(g, pv, st->SF(8.0f), pvLine);
                Gdiplus::SolidBrush dotBr(ToGdip(st->theme.success));
                g.FillEllipse(&dotBr, pv.X + st->SF(12.0f), pv.Y + pv.Height * 0.5f - st->SF(3.0f), st->SF(6.0f), st->SF(6.0f));
                Gdiplus::SolidBrush pvText(ToGdip(st->theme.bannerText));
                Gdiplus::SolidBrush pvMuted(ToGdip(st->theme.bannerMuted));
                Gdiplus::StringFormat sfV;
                sfV.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                g.DrawString(TR(L"Aperçu \u2014 Prêt", L"Preview \u2014 Ready"), -1, &fSub,
                    Gdiplus::RectF(pv.X + st->SF(26.0f), pv.Y, st->SF(200.0f), pv.Height), &sfV, &pvText);
                g.DrawString(TR(L"144 programmes \u00B7 85 Store", L"144 programs \u00B7 85 Store"), -1, &fSub,
                    Gdiplus::RectF(pv.X + st->SF(230.0f), pv.Y, st->SF(260.0f), pv.Height), &sfV, &pvMuted);
                float pbW = st->SF(130.0f);
                Gdiplus::RectF pb(pv.GetRight() - pbW - st->SF(3.0f), pv.Y + st->SF(3.0f), pbW, pv.Height - st->SF(6.0f));
                Gdiplus::SolidBrush pbBr(ToGdip(st->theme.accent));
                FillRoundRectGdip(g, pb, st->SF(6.0f), pbBr);
                Gdiplus::SolidBrush pbTx(ToGdip(st->theme.accentText));
                Gdiplus::StringFormat sfC;
                sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
                sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                g.DrawString(TR(L"Bouton principal", L"Primary button"), -1, &fSub, pb, &sfC, &pbTx);
            }

            // =========================================================
            // FOOTER BUTTONS
            // =========================================================
            float btnY = (float)(h - footerH) + st->SF(14.0f);
            float btnH = st->SF(36.0f);

            // Reset Defaults button on left
            float resetW = st->SF(180.0f);
            DrawSegmentPill(g, pad, btnY, resetW, btnH,
                TR(L"Réinitialiser par défaut", L"Reset to Defaults"),
                false, st->hoveredHitId == OPT_HIT_RESET_DEFAULTS,
                fLabelBold, st->theme, st->SF(6.0f));
            st->AddZone(OPT_HIT_RESET_DEFAULTS, pad, btnY, resetW, btnH);

            // Cancel & Save buttons on right
            float saveW = st->SF(150.0f);
            float cancelW = st->SF(120.0f);
            float saveX = (float)w - pad - saveW;
            float cancelX = saveX - st->SF(10.0f) - cancelW;

            DrawSegmentPill(g, cancelX, btnY, cancelW, btnH,
                TR(L"Annuler", L"Cancel"),
                false, st->hoveredHitId == OPT_HIT_CANCEL,
                fLabelBold, st->theme, st->SF(6.0f));
            st->AddZone(OPT_HIT_CANCEL, cancelX, btnY, cancelW, btnH);

            DrawSegmentPill(g, saveX, btnY, saveW, btnH,
                TR(L"Enregistrer", L"Save Changes"),
                true, st->hoveredHitId == OPT_HIT_SAVE,
                fLabelBold, st->theme, st->SF(6.0f));
            st->AddZone(OPT_HIT_SAVE, saveX, btnY, saveW, btnH);

            ::BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
            ::SelectObject(memDC, oldBmp);
            ::DeleteObject(memBmp);
            ::DeleteDC(memDC);
        }
        ::EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_CLOSE:
        if (st) {
            AppSettings::Instance() = st->backup;
            st->result.changed = false;
            st->result.clearCacheRequested = false;
            st->done = true;
        }
        ::DestroyWindow(hWnd);
        return 0;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // anonymous namespace

OptionsResult WizardDialog::ShowOptionsModal(
    HWND hParent,
    bool isAdmin,
    float scale
) {
    static bool clsRegistered = false;
    const wchar_t* clsName = L"TNUninstallerOptionsModal";
    if (!clsRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = OptionsModalWndProc;
        wc.hInstance     = ::GetModuleHandleW(nullptr);
        wc.hIcon         = ::LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = clsName;
        ::RegisterClassExW(&wc);
        clsRegistered = true;
    }

    OptionsModalState st;
    st.scale   = scale;
    st.isAdmin = isAdmin;
    st.working = AppSettings::Instance();
    st.backup  = AppSettings::Instance();
    st.theme   = ThemePalette::FromSettings(st.working);

    st.hEditBrush = ::CreateSolidBrush(st.theme.panelAlt);

    int clientW = st.S(920);
    int clientH = st.S(616 + 14 + 168);

    DWORD wndStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE | WS_CLIPCHILDREN;
    DWORD wndExStyle = WS_EX_DLGMODALFRAME;
    RECT rcAdjust = { 0, 0, clientW, clientH };
    ::AdjustWindowRectEx(&rcAdjust, wndStyle, FALSE, wndExStyle);
    int dlgW = rcAdjust.right - rcAdjust.left;
    int dlgH = rcAdjust.bottom - rcAdjust.top;

    RECT rcParent = {};
    if (hParent && ::IsWindow(hParent)) {
        ::GetWindowRect(hParent, &rcParent);
    } else {
        rcParent = { 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
    }
    int x = rcParent.left + ((rcParent.right - rcParent.left) - dlgW) / 2;
    int y = rcParent.top  + ((rcParent.bottom - rcParent.top) - dlgH) / 2;

    if (hParent) ::EnableWindow(hParent, FALSE);

    const wchar_t* title = TR(L"Options & Préférences \u2014 TNUninstaller", L"Options & Preferences \u2014 TNUninstaller");
    HWND hDlg = ::CreateWindowExW(
        wndExStyle,
        clsName,
        title,
        wndStyle,
        x, y, dlgW, dlgH,
        hParent, nullptr, ::GetModuleHandleW(nullptr), &st
    );

    if (hDlg) {
        st.hEditFont = ::CreateFontW(-st.S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, UiFontFamily());
        auto makeEdit = [&](int id) {
            HWND hE = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_UPPERCASE,
                0, 0, 10, 10, hDlg, reinterpret_cast<HMENU>((INT_PTR)id), ::GetModuleHandleW(nullptr), nullptr);
            ::SendMessageW(hE, WM_SETFONT, reinterpret_cast<WPARAM>(st.hEditFont), FALSE);
            ::SendMessageW(hE, EM_LIMITTEXT, 7, 0);
            ::SendMessageW(hE, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"#RRGGBB"));
            return hE;
        };
        st.hEditAccent = makeEdit(IDC_OPT_ACCENT_EDIT);
        st.hEditBanner = makeEdit(IDC_OPT_BANNER_EDIT);
        st.SyncEdits();
        ::InvalidateRect(hDlg, nullptr, FALSE);
    }

    MSG msg = {};
    while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
            ::SendMessageW(hDlg, WM_KEYDOWN, msg.wParam, msg.lParam);
            continue;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    if (hParent) {
        ::EnableWindow(hParent, TRUE);
        ::SetForegroundWindow(hParent);
    }
    if (st.hEditFont)  ::DeleteObject(st.hEditFont);
    if (st.hEditBrush) ::DeleteObject(st.hEditBrush);
    return st.result;
}

} // namespace TN
