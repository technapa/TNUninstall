#include "MainWindow.h"
#include "WizardDialog.h"
#include "../Engine/UninstallProcess.h"
#include "../Resource.h"
#include <windowsx.h>
#include <commdlg.h>
#include <uxtheme.h>
#pragma comment(lib, "uxtheme.lib")

namespace TN {

namespace {

enum TopHit {
    TOP_NONE = 0,
    TOP_ZOOM_OUT,
    TOP_ZOOM_RESET,
    TOP_ZOOM_IN,
    TOP_THEME,
    TOP_OPTIONS,
    TOP_PRIMARY,
    TOP_TAB_UNINST,
    TOP_TAB_CLEANER
};

constexpr UINT_PTR kBannerTimerId = 1;

// List view subclass: the column header lives inside the list view, so its custom-draw
// notifications land here. Used to draw header text in the theme text color (dark mode).
LRESULT CALLBACK ListViewSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR refData) {
    if (msg == WM_NOTIFY) {
        auto* hdr = reinterpret_cast<LPNMHDR>(lParam);
        if (hdr && hdr->hwndFrom == ListView_GetHeader(hWnd) && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<LPNMCUSTOMDRAW>(lParam);
            const auto* theme = reinterpret_cast<const ThemePalette*>(refData);
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT && theme) {
                ::SetTextColor(cd->hdc, theme->muted);
                return CDRF_DODEFAULT;
            }
        }
    }
    return ::DefSubclassProc(hWnd, msg, wParam, lParam);
}

bool CheckIsCurrentProcessAdmin() {
    BOOL isMember = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (::AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                   DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        ::CheckTokenMembership(nullptr, adminGroup, &isMember);
        ::FreeSid(adminGroup);
    }
    return isMember != FALSE;
}

void FillRoundedRect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Gdiplus::Brush& brush) {
    Gdiplus::GraphicsPath path;
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.FillPath(&brush, &path);
}

void DrawRoundedRect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Gdiplus::Pen& pen) {
    Gdiplus::GraphicsPath path;
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.DrawPath(&pen, &path);
}

HICON CreateFallbackVectorIcon(int px, COLORREF accentColor, int styleKind) {
    Gdiplus::Bitmap bmp(px, px, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    float pad = px * 0.08f;
    Gdiplus::RectF r(pad, pad, (float)px - pad * 2.0f, (float)px - pad * 2.0f);
    Gdiplus::Color fillCol = (styleKind == 1)
        ? Gdiplus::Color(255, 255, 237, 213)
        : (styleKind == 2 ? Gdiplus::Color(255, 220, 252, 231) : Gdiplus::Color(255, 224, 237, 255));
    Gdiplus::SolidBrush fill(fillCol);
    Gdiplus::Pen border(ToGdip(accentColor), std::max(1.5f, px * 0.07f));
    FillRoundedRect(g, r, px * 0.20f, fill);
    DrawRoundedRect(g, r, px * 0.20f, border);

    Gdiplus::Pen innerPen(ToGdip(accentColor), std::max(1.5f, px * 0.07f));
    g.DrawLine(&innerPen, px * 0.24f, px * 0.35f, px * 0.76f, px * 0.35f);
    g.DrawLine(&innerPen, px * 0.24f, px * 0.58f, px * 0.60f, px * 0.58f);

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

} // anonymous namespace

MainWindow::MainWindow()
    : m_theme(ThemePalette::Build(false, L"", L""))
    , m_isAdmin(CheckIsCurrentProcessAdmin()) {
    AppSettings::Instance().Load();
    m_theme      = ThemePalette::FromSettings(AppSettings::Instance());
    m_zoomFactor = std::clamp(AppSettings::Instance().zoomPercent / 100.0f, 0.80f, 2.00f);
    m_statusEngineText = TR(L"Prêt", L"Ready");
    m_diskSpace  = SystemCleaner::QuerySystemDiskSpace();
}

MainWindow::~MainWindow() {
    m_cancelCleanerScan.store(true);
    if (m_cleanerThread.joinable()) m_cleanerThread.join();

    m_engine.StopBackgroundJobs();
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (auto& it : m_allItems) {
            if (it.hLargeIcon) {
                ::DestroyIcon(it.hLargeIcon);
                it.hLargeIcon = nullptr;
            }
        }
    }
    if (m_hImageList)   ::ImageList_Destroy(m_hImageList);
    if (m_hFontRegular) ::DeleteObject(m_hFontRegular);
    if (m_hFontBold)    ::DeleteObject(m_hFontBold);
    if (m_hFontTitle)   ::DeleteObject(m_hFontTitle);
    if (m_hFontSmall)   ::DeleteObject(m_hFontSmall);
    if (m_hFontMono)    ::DeleteObject(m_hFontMono);
    if (m_hSearchBrush) ::DeleteObject(m_hSearchBrush);
}

void MainWindow::UpdateScaleFromDpi() {
    UINT dpi = 96;
    if (m_hWnd) {
        dpi = ::GetDpiForWindow(m_hWnd);
    } else {
        dpi = ::GetDpiForSystem();
    }
    if (dpi < 96) dpi = 96;
    m_dpiScale = static_cast<float>(dpi) / 96.0f;
    int scrH = ::GetSystemMetrics(SM_CYSCREEN);
    if (scrH >= 1800 && m_dpiScale < 1.5f) {
        m_dpiScale = 1.5f;
    }
    m_scale = m_dpiScale * m_zoomFactor;
}

void MainWindow::RebuildScaledResources(bool reloadIcons) {
    UpdateScaleFromDpi();

    if (m_hFontRegular) ::DeleteObject(m_hFontRegular);
    if (m_hFontBold)    ::DeleteObject(m_hFontBold);
    if (m_hFontTitle)   ::DeleteObject(m_hFontTitle);
    if (m_hFontSmall)   ::DeleteObject(m_hFontSmall);
    if (m_hFontMono)    ::DeleteObject(m_hFontMono);

    const wchar_t* uiFace = UiFontFamily();
    m_hFontRegular = ::CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, uiFace);
    m_hFontBold = ::CreateFontW(-S(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, uiFace);
    m_hFontTitle = ::CreateFontW(-S(16), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, uiFace);
    m_hFontSmall = ::CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, uiFace);
    m_hFontMono = ::CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, L"Consolas");

    if (m_hSearchBrush) ::DeleteObject(m_hSearchBrush);
    m_hSearchBrush = ::CreateSolidBrush(m_theme.panel);

    int iconPx = std::max(20, S(24));
    if (reloadIcons || !m_hImageList) {
        HIMAGELIST hNewList = ::ImageList_Create(iconPx, iconPx, ILC_COLOR32 | ILC_MASK, 256, 64);
        HICON hDeskIco  = CreateFallbackVectorIcon(iconPx, m_theme.accent, 0);
        HICON hStoreIco = CreateFallbackVectorIcon(iconPx, m_theme.tnOrange, 1);
        HICON hCleanIco = CreateFallbackVectorIcon(iconPx, m_theme.success, 2);
        m_defaultDesktopIconIdx = ::ImageList_AddIcon(hNewList, hDeskIco);
        m_defaultStoreIconIdx   = ::ImageList_AddIcon(hNewList, hStoreIco);
        m_defaultCleanerIconIdx = ::ImageList_AddIcon(hNewList, hCleanIco);
        if (hDeskIco)  ::DestroyIcon(hDeskIco);
        if (hStoreIco) ::DestroyIcon(hStoreIco);
        if (hCleanIco) ::DestroyIcon(hCleanIco);

        if (m_hListView) {
            ListView_SetImageList(m_hListView, hNewList, LVSIL_SMALL);
        }
        if (m_hImageList) {
            ::ImageList_Destroy(m_hImageList);
        }
        m_hImageList = hNewList;
    }

    if (m_hSearchEdit) {
        ::SendMessageW(m_hSearchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontRegular), TRUE);
    }
    if (m_hListView) {
        ::SendMessageW(m_hListView, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontRegular), TRUE);
        UpdateColumnHeaders();
    }

    RebuildRibbonForMode();
    UpdateLayout();
}

void MainWindow::RebuildRibbonForMode() {
    m_ribbonButtons.clear();
    m_bannerButtons.clear();

    if (m_appMode == AppMode::Uninstaller) {
        std::wstring grpView = TRS(L"Affichage", L"View");
        std::wstring grpAct  = TRS(L"Actions",   L"Actions");
        std::wstring grpExp  = TRS(L"Explorer",  L"Explore");

        m_ribbonButtons = {
            { IDM_VIEW_DESKTOP,     TRS(L"Programmes Bureau",      L"Desktop Apps"),    grpView, {}, true,  false, false, false },
            { IDM_VIEW_STORE,       TRS(L"Windows Store",          L"Windows Store"),   grpView, {}, true,  false, false, false },
            { IDM_VIEW_ORPHANS,     TRS(L"Orphelins",              L"Orphaned"),        grpView, {}, true,  false, false, false },

            { IDM_ACT_UNINSTALL,    TRS(L"Désinstaller",           L"Uninstall"),       grpAct,  {}, false, false, false, false },
            { IDM_ACT_FORCE_REMOVE, TRS(L"Suppression forcée",     L"Force Remove"),    grpAct,  {}, false, false, true,  false },
            { IDM_ACT_MODIFY,       TRS(L"Modifier / Réparer",     L"Modify / Repair"), grpAct,  {}, false, false, false, false },
            { IDM_ACT_REMOVE_ENTRY, TRS(L"Retirer l'entrée",       L"Remove Entry"),    grpAct,  {}, false, false, false, false },

            { IDM_EXP_INSTALL_DIR,  TRS(L"Dossier d'installation", L"Install Folder"),  grpExp,  {}, false, false, false, false },
            { IDM_EXP_REG_KEY,      TRS(L"Clé de registre",        L"Registry Key"),    grpExp,  {}, false, false, false, false }
        };
        m_bannerButtons = {
            { IDM_VIEW_REFRESH,    TRS(L"Actualiser",    L"Refresh"),     L"", {}, false, false, false, false },
            { IDM_EXP_EXPORT_HTML, TRS(L"Exporter HTML", L"Export HTML"), L"", {}, false, false, false, false }
        };
    } else {
        std::wstring grpTools = TRS(L"Outils",    L"Tools");
        std::wstring grpSel   = TRS(L"Sélection", L"Selection");

        m_ribbonButtons = {
            { IDM_CLEAN_DISK,        TRS(L"Nettoyage de disque",   L"Disk Cleanup"),     grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_DUPLICATES,  TRS(L"Fichiers en doublon",   L"Duplicate Files"),  grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_LARGE_FILES, TRS(L"Fichiers volumineux",   L"Large Files"),      grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_BROKEN,      TRS(L"Raccourcis & vides",    L"Broken & Empty"),   grpTools, {}, true,  false, false, false },

            { IDM_CLEAN_SEL_ALL,     TRS(L"Tout cocher",           L"Select All"),       grpSel,   {}, false, false, false, false },
            { IDM_CLEAN_SEL_NONE,    TRS(L"Tout décocher",         L"Unselect All"),     grpSel,   {}, false, false, false, false }
        };
        m_bannerButtons = {
            { IDM_CLEAN_SCAN,     TRS(L"Relancer l'analyse",     L"Rescan"),          L"", {}, false, false, false, false },
            { IDM_CLEAN_PICK_DIR, TRS(L"Choisir un dossier…", L"Pick a folder…"), L"", {}, false, false, false, false },
            { IDM_CLEAN_OPEN_DIR, TRS(L"Ouvrir l'emplacement",   L"Open Location"),   L"", {}, false, false, false, false }
        };
    }

    // Sidebar geometry: header block, then sub-section labels + navigation rows
    int x0 = S(12);
    int x1 = SidebarW() - S(12);
    int y  = HeaderH() + S(58) + S(10);
    std::wstring prevGroup;
    for (auto& b : m_ribbonButtons) {
        if (b.groupName != prevGroup) {
            if (!prevGroup.empty()) y += S(8);
            b.groupLabelY = y;
            y += S(26);
            prevGroup = b.groupName;
        }
        b.bounds = { x0, y, x1, y + S(34) };
        y += S(36);
    }
}

bool MainWindow::Create(HINSTANCE hInstance, int nCmdShow) {
    m_hInst = hInstance;
    UpdateScaleFromDpi();

    const wchar_t* clsName = L"TNUninstallerMainWindowClass";
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = StaticWndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = ::LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
    wc.hIconSm       = ::LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_MAIN_ICON));
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = clsName;

    if (!::RegisterClassExW(&wc)) return false;

    int scrW = ::GetSystemMetrics(SM_CXSCREEN);
    int scrH = ::GetSystemMetrics(SM_CYSCREEN);
    int wndW = std::min(scrW - 80, S(1420));
    int wndH = std::min(scrH - 80, S(840));
    int x = (scrW - wndW) / 2;
    int y = (scrH - wndH) / 2;

    m_hWnd = ::CreateWindowExW(
        0,
        clsName,
        L"TNUninstaller",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, wndW, wndH,
        nullptr, nullptr, hInstance, this
    );
    if (!m_hWnd) return false;

    ::ShowWindow(m_hWnd, (nCmdShow == SW_SHOWMAXIMIZED) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    ::UpdateWindow(m_hWnd);
    ::SetForegroundWindow(m_hWnd);

    ::PostMessageW(m_hWnd, WM_COMMAND, IDM_VIEW_REFRESH, 0);
    return true;
}

int MainWindow::MessageLoop() {
    MSG msg = {};
    while (::GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN) {
            bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (msg.wParam == VK_F5) {
                OnCommand(m_appMode == AppMode::Uninstaller ? IDM_VIEW_REFRESH : IDM_CLEAN_SCAN);
                continue;
            } else if (ctrl && msg.wParam == 'F') {
                ::SetFocus(m_hSearchEdit);
                ::SendMessageW(m_hSearchEdit, EM_SETSEL, 0, -1);
                continue;
            } else if (ctrl && (msg.wParam == VK_OEM_PLUS || msg.wParam == VK_ADD)) {
                OnCommand(IDM_ZOOM_IN);
                continue;
            } else if (ctrl && (msg.wParam == VK_OEM_MINUS || msg.wParam == VK_SUBTRACT)) {
                OnCommand(IDM_ZOOM_OUT);
                continue;
            } else if (ctrl && msg.wParam == '0') {
                OnCommand(IDM_ZOOM_RESET);
                continue;
            } else if (ctrl && msg.wParam == VK_OEM_COMMA) {
                OnCommand(IDM_OPEN_OPTIONS);
                continue;
            } else if (m_appMode == AppMode::Uninstaller) {
                if (ctrl && msg.wParam == 'E') { OnCommand(IDM_EXP_EXPORT_HTML); continue; }
                if (ctrl && msg.wParam == 'D') { OnCommand(IDM_EXP_INSTALL_DIR); continue; }
                if (ctrl && msg.wParam == 'R') { OnCommand(IDM_EXP_REG_KEY); continue; }
                if (msg.wParam == VK_DELETE && ::GetFocus() == m_hListView) {
                    OnCommand(ctrl ? IDM_ACT_FORCE_REMOVE : IDM_ACT_UNINSTALL);
                    continue;
                }
                if (msg.wParam == VK_RETURN && ::GetFocus() == m_hListView) {
                    OnCommand(IDM_ACT_UNINSTALL);
                    continue;
                }
            }
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<MainWindow*>(cs->lpCreateParams);
        self->m_hWnd = hWnd;
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<MainWindow*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

void MainWindow::CreateChildControls() {
    RebuildScaledResources(true);

    m_hSearchEdit = ::CreateWindowExW(
        0,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        S(500), S(12), S(260), S(24),
        m_hWnd,
        reinterpret_cast<HMENU>((INT_PTR)IDC_SEARCH_EDIT),
        m_hInst,
        nullptr
    );
    ::SendMessageW(m_hSearchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontRegular), TRUE);
    ::SendMessageW(m_hSearchEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(TR(L"Rechercher", L"Search")));

    m_hListView = ::CreateWindowExW(
        0,
        WC_LISTVIEWW,
        L"",
        WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
        0, HeaderH(), S(800), S(600),
        m_hWnd,
        reinterpret_cast<HMENU>((INT_PTR)IDC_APP_LISTVIEW),
        m_hInst,
        nullptr
    );
    ::SendMessageW(m_hListView, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontRegular), TRUE);
    DWORD lvExStyle = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_SUBITEMIMAGES | LVS_EX_HEADERDRAGDROP;
    if (AppSettings::Instance().showGridLines) {
        lvExStyle |= LVS_EX_GRIDLINES;
    }
    ListView_SetExtendedListViewStyle(m_hListView, lvExStyle);
    ListView_SetImageList(m_hListView, m_hImageList, LVSIL_SMALL);
    ::SetWindowSubclass(m_hListView, ListViewSubclassProc, 1, reinterpret_cast<DWORD_PTR>(&m_theme));

    auto insertCol = [&](int idx, const wchar_t* text, int width, int fmt = LVCFMT_LEFT) {
        LVCOLUMNW col = {};
        col.mask     = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
        col.fmt      = fmt;
        col.cx       = width;
        col.pszText  = const_cast<LPWSTR>(text);
        col.iSubItem = idx;
        ListView_InsertColumn(m_hListView, idx, &col);
    };

    insertCol(0, TR(L"Nom du programme \u25B2", L"Program Name \u25B2"), S(320), LVCFMT_LEFT);
    insertCol(1, TR(L"Éditeur",                 L"Publisher"),           S(210), LVCFMT_LEFT);
    insertCol(2, TR(L"Version",                 L"Version"),             S(120), LVCFMT_LEFT);
    insertCol(3, TR(L"Taille",                  L"Size"),                S(105), LVCFMT_RIGHT);
    insertCol(4, TR(L"Installé le",             L"Installed On"),        S(115), LVCFMT_LEFT);
    insertCol(5, TR(L"Type / Arch.",            L"Type / Arch."),        S(120), LVCFMT_LEFT);

    ApplyTheme();
    UpdateLayout();
}

void MainWindow::ApplyTheme() {
    if (m_hSearchBrush) ::DeleteObject(m_hSearchBrush);
    m_hSearchBrush = ::CreateSolidBrush(m_theme.panel);

    if (m_hListView) {
        ListView_SetBkColor(m_hListView, m_theme.panel);
        ListView_SetTextBkColor(m_hListView, m_theme.panel);
        ListView_SetTextColor(m_hListView, m_theme.text);
        // Native header + scrollbars follow the light/dark theme
        ::SetWindowTheme(m_hListView, m_theme.isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        if (HWND hHeader = ListView_GetHeader(m_hListView)) {
            ::SetWindowTheme(hHeader, m_theme.isDark ? L"DarkMode_ItemsView" : L"ItemsView", nullptr);
            ::InvalidateRect(hHeader, nullptr, TRUE);
        }
        ::InvalidateRect(m_hListView, nullptr, TRUE);
    }
    if (m_hSearchEdit) {
        ::InvalidateRect(m_hSearchEdit, nullptr, TRUE);
    }
    if (m_hWnd) {
        ::InvalidateRect(m_hWnd, nullptr, TRUE);
    }
}

void MainWindow::UpdateLayout() {
    if (!m_hWnd) return;
    RECT rc = {};
    ::GetClientRect(m_hWnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    int topH = TopbarH();

    // Left: logo tile (40) -> separator -> segmented control
    int segX   = S(18) + S(40) + S(16) + 1 + S(16);
    int segH   = S(40);
    int segY   = (topH - segH) / 2;
    int segPad = S(4);
    m_rcTabUninstaller = { segX + segPad, segY + segPad, segX + segPad + S(132), segY + segH - segPad };
    m_rcTabCleaner     = { m_rcTabUninstaller.right, segY + segPad, m_rcTabUninstaller.right + S(150), segY + segH - segPad };

    // Right: pill buttons then the single primary button
    int btnH = S(36);
    int by   = (topH - btnH) / 2;
    int r    = w - S(18);
    int primW = (m_appMode == AppMode::Uninstaller) ? S(150) : S(196);
    m_rcPrimaryBtn   = { r - primW, by, r, by + btnH };  r -= primW + S(12);
    m_rcOptionsBtn   = { r - S(40), by, r, by + btnH };  r -= S(40) + S(8);
    m_rcThemeBtn     = { r - S(140), by, r, by + btnH }; r -= S(140) + S(8);
    m_rcZoomInBtn    = { r - S(36), by, r, by + btnH };  r -= S(36) + S(4);
    m_rcZoomResetBtn = { r - S(64), by, r, by + btnH };  r -= S(64) + S(4);
    m_rcZoomOutBtn   = { r - S(36), by, r, by + btnH };

    // Central grey canvas: search field + white card holding the list
    int cx0 = SidebarW() + S(16);
    int cx1 = w - RightDockW() - S(16);
    if (cx1 < cx0 + S(240)) cx1 = cx0 + S(240);
    int cy0 = HeaderH() + S(16);
    m_rcSearchBox = { cx0, cy0, cx1, cy0 + S(40) };

    int cardTop    = m_rcSearchBox.bottom + S(12);
    int cardBottom = h - StatusBarH() - S(16);
    if (cardBottom < cardTop + S(120)) cardBottom = cardTop + S(120);
    m_rcListCard = { cx0, cardTop, cx1, cardBottom };

    if (m_hSearchEdit) {
        int editH = S(22);
        ::MoveWindow(m_hSearchEdit, cx0 + S(38), cy0 + (S(40) - editH) / 2,
                     std::max(S(60), (cx1 - cx0) - S(50)), editH, TRUE);
    }
    if (m_hListView) {
        int inset = S(6);
        ::MoveWindow(m_hListView, cx0 + inset, cardTop + inset,
                     (cx1 - cx0) - inset * 2, (cardBottom - cardTop) - inset * 2, TRUE);
        UpdateColumnHeaders();
    }

    ::InvalidateRect(m_hWnd, nullptr, FALSE);
}

void MainWindow::SwitchAppMode(AppMode newMode) {
    if (m_appMode == newMode) return;
    m_appMode = newMode;
    m_hoveredRibbonIdx = -1;
    m_hoveredBannerIdx = -1;

    RebuildRibbonForMode();
    UpdateLayout();

    if (m_hListView) {
        DWORD exStyle = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_SUBITEMIMAGES | LVS_EX_HEADERDRAGDROP;
        if (AppSettings::Instance().showGridLines) {
            exStyle |= LVS_EX_GRIDLINES;
        }
        if (m_appMode == AppMode::SystemCleaner) {
            exStyle |= LVS_EX_CHECKBOXES;
        }
        ListView_SetExtendedListViewStyle(m_hListView, exStyle);
    }

    UpdateColumnHeaders();

    if (m_appMode == AppMode::Uninstaller) {
        ApplyFilterAndSort();
    } else {
        m_diskSpace = SystemCleaner::QuerySystemDiskSpace();
        if (m_cleanerItems.empty() && !m_cleanerScanning.load()) {
            StartCleanerScan();
        } else {
            ApplyCleanerFilter();
        }
    }
    ::InvalidateRect(m_hWnd, nullptr, FALSE);
}

void MainWindow::UpdateColumnHeaders() {
    if (!m_hListView) return;

    // Fit the 6 columns to the list card width (no horizontal scrollbar), keeping their proportions
    RECT rcList = {};
    ::GetClientRect(m_hListView, &rcList);
    int avail = (rcList.right - rcList.left) - ::GetSystemMetricsForDpi(SM_CXVSCROLL, ::GetDpiForWindow(m_hListView)) - 2;
    auto fit = [&](const int (&base)[6], int (&out)[6]) {
        int total = 0;
        for (int v : base) total += v;
        double k = (avail > S(300) && total > 0) ? (double)avail / total : 1.0;
        int used = 0;
        for (int i = 0; i < 6; ++i) { out[i] = (int)(base[i] * k); used += out[i]; }
        if (k != 1.0) out[0] += avail - used;
    };

    if (m_appMode == AppMode::Uninstaller) {
        const wchar_t* baseTitles[6] = {
            TR(L"Nom du programme", L"Program Name"),
            TR(L"Éditeur",          L"Publisher"),
            TR(L"Version",          L"Version"),
            TR(L"Taille",           L"Size"),
            TR(L"Installé le",      L"Installed On"),
            TR(L"Type / Arch.",     L"Type / Arch.")
        };
        const int base[6] = { S(320), S(210), S(120), S(105), S(115), S(120) };
        int widths[6] = {};
        fit(base, widths);
        for (int i = 0; i < 6; ++i) {
            std::wstring title = baseTitles[i];
            if (i == m_sortColumn) {
                title += m_sortAscending ? L" \u25B2" : L" \u25BC";
            }
            LVCOLUMNW col = {};
            col.mask    = LVCF_TEXT | LVCF_WIDTH;
            col.cx      = widths[i];
            col.pszText = const_cast<LPWSTR>(title.c_str());
            ListView_SetColumn(m_hListView, i, &col);
        }
    } else {
        const wchar_t* cleanTitles[6] = {
            TR(L"Élément / Fichier",   L"Item / File"),
            TR(L"Catégorie / Groupe",  L"Category / Group"),
            TR(L"Taille",              L"Size"),
            TR(L"Fichiers",            L"Files"),
            TR(L"Emplacement complet", L"Full Path"),
            TR(L"Détails",             L"Details")
        };
        const int base[6] = { S(250), S(180), S(105), S(80), S(280), S(180) };
        int widths[6] = {};
        fit(base, widths);
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col = {};
            col.mask    = LVCF_TEXT | LVCF_WIDTH;
            col.cx      = widths[i];
            col.pszText = const_cast<LPWSTR>(cleanTitles[i]);
            ListView_SetColumn(m_hListView, i, &col);
        }
    }
}

void MainWindow::ReloadApplications() {
    m_statusEngineText = TR(L"Analyse des programmes installés...", L"Scanning installed programs...");
    m_sizeJobRunning = true;
    ::InvalidateRect(m_hWnd, nullptr, FALSE);

    m_engine.StopBackgroundJobs();

    // Workers are joined: drop icon/size notifications still queued from the previous list,
    // their indices would point to other items once the vector is rebuilt.
    {
        MSG stale = {};
        while (::PeekMessageW(&stale, m_hWnd, WM_APP_ICON_READY, WM_APP_ICON_READY, PM_REMOVE)) {
            if (stale.lParam) ::DestroyIcon(reinterpret_cast<HICON>(stale.lParam));
        }
        while (::PeekMessageW(&stale, m_hWnd, WM_APP_SIZE_READY, WM_APP_SIZE_READY, PM_REMOVE)) {}
    }

    int iconPx = std::max(20, S(24));
    ::ImageList_RemoveAll(m_hImageList);
    HICON hDeskIco  = CreateFallbackVectorIcon(iconPx, m_theme.accent, 0);
    HICON hStoreIco = CreateFallbackVectorIcon(iconPx, m_theme.tnOrange, 1);
    HICON hCleanIco = CreateFallbackVectorIcon(iconPx, m_theme.success, 2);
    m_defaultDesktopIconIdx = ::ImageList_AddIcon(m_hImageList, hDeskIco);
    m_defaultStoreIconIdx   = ::ImageList_AddIcon(m_hImageList, hStoreIco);
    m_defaultCleanerIconIdx = ::ImageList_AddIcon(m_hImageList, hCleanIco);
    if (hDeskIco)  ::DestroyIcon(hDeskIco);
    if (hStoreIco) ::DestroyIcon(hStoreIco);
    if (hCleanIco) ::DestroyIcon(hCleanIco);

    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (auto& it : m_allItems) {
            if (it.hLargeIcon) {
                ::DestroyIcon(it.hLargeIcon);
                it.hLargeIcon = nullptr;
            }
        }
        m_allItems = m_engine.LoadAllApplications();
        for (auto& it : m_allItems) {
            it.iconIndex = (it.category == AppCategory::StoreApp) ? m_defaultStoreIconIdx : m_defaultDesktopIconIdx;
        }
    }

    if (m_appMode == AppMode::Uninstaller) {
        ApplyFilterAndSort();
    }
    m_statusEngineText = TR(L"Calcul de l'espace occupé en cours...", L"Calculating disk space usage...");
    m_engine.StartBackgroundEnrichment(m_hWnd, m_allItems, m_itemsMutex, iconPx, std::max(32, S(40)));
}

void MainWindow::ApplyFilterAndSort() {
    if (m_appMode == AppMode::SystemCleaner) {
        ApplyCleanerFilter();
        return;
    }

    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    m_filteredIndices.clear();

    std::wstring q = ToLower(Trim(m_searchQuery));

    for (size_t i = 0; i < m_allItems.size(); ++i) {
        const auto& item = m_allItems[i];
        if (item.category != m_activeCategory) continue;
        if (m_onlyOrphans && !item.isTracedOnly) continue;

        if (!q.empty()) {
            bool match = (ToLower(item.displayName).find(q) != std::wstring::npos) ||
                         (ToLower(item.publisher).find(q) != std::wstring::npos) ||
                         (ToLower(item.displayVersion).find(q) != std::wstring::npos) ||
                         (ToLower(item.installLocation).find(q) != std::wstring::npos);
            if (!match) continue;
        }

        m_filteredIndices.push_back(i);
    }

    int col = m_sortColumn;
    bool asc = m_sortAscending;
    std::sort(m_filteredIndices.begin(), m_filteredIndices.end(), [&](size_t ia, size_t ib) {
        const auto& a = m_allItems[ia];
        const auto& b = m_allItems[ib];
        int cmp = 0;
        switch (col) {
            case 0: cmp = ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str()); break;
            case 1: cmp = ::_wcsicmp(a.publisher.c_str(), b.publisher.c_str()); break;
            case 2: cmp = ::_wcsicmp(a.displayVersion.c_str(), b.displayVersion.c_str()); break;
            case 3:
                if (a.sizeBytes != b.sizeBytes)
                    return asc ? (a.sizeBytes < b.sizeBytes) : (a.sizeBytes > b.sizeBytes);
                cmp = ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str());
                break;
            case 4:
                if (a.installDateSortable != b.installDateSortable)
                    return asc ? (a.installDateSortable < b.installDateSortable) : (a.installDateSortable > b.installDateSortable);
                cmp = ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str());
                break;
            case 5:
                if (a.is64Bit != b.is64Bit)
                    return asc ? (!a.is64Bit && b.is64Bit) : (a.is64Bit && !b.is64Bit);
                cmp = ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str());
                break;
        }
        return asc ? (cmp < 0) : (cmp > 0);
    });

    PopulateListView();
    UpdateColumnHeaders();
}

void MainWindow::PopulateListView() {
    if (!m_hListView || m_appMode != AppMode::Uninstaller) return;
    // Mémorise la position (ligne sélectionnée, défilement, programme sélectionné)
    // pour la retrouver après une désinstallation ou une actualisation.
    const bool sameView = m_listPopulated && m_listedCategory == m_activeCategory && m_listedOrphans == m_onlyOrphans;
    int prevSel = sameView ? ListView_GetNextItem(m_hListView, -1, LVNI_SELECTED) : -1;
    int prevTop = sameView ? ListView_GetTopIndex(m_hListView) : 0;
    // Lu depuis la ligne affichée : m_allItems a pu être remplacé par une nouvelle analyse.
    std::wstring prevName, prevPub;
    if (prevSel >= 0) {
        wchar_t buf[512] = {};
        ListView_GetItemText(m_hListView, prevSel, 0, buf, 512);
        prevName = buf;
        buf[0] = 0;
        ListView_GetItemText(m_hListView, prevSel, 1, buf, 512);
        prevPub = buf;
    }
    m_listedCategory = m_activeCategory;
    m_listedOrphans  = m_onlyOrphans;
    m_listPopulated  = true;

    ::SendMessageW(m_hListView, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(m_hListView);

    int newSel = -1;
    for (size_t row = 0; row < m_filteredIndices.size(); ++row) {
        size_t allIdx = m_filteredIndices[row];
        const auto& it = m_allItems[allIdx];

        LVITEMW lvi = {};
        lvi.mask     = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        lvi.iItem    = static_cast<int>(row);
        lvi.iSubItem = 0;
        lvi.pszText  = const_cast<LPWSTR>(it.displayName.c_str());
        lvi.iImage   = it.iconIndex >= 0 ? it.iconIndex : m_defaultDesktopIconIdx;
        lvi.lParam   = static_cast<LPARAM>(allIdx);
        ListView_InsertItem(m_hListView, &lvi);

        ListView_SetItemText(m_hListView, (int)row, 1, const_cast<LPWSTR>(it.publisher.c_str()));
        ListView_SetItemText(m_hListView, (int)row, 2, const_cast<LPWSTR>(it.displayVersion.c_str()));

        std::wstring szStr = FormatBytes(it.sizeBytes);
        ListView_SetItemText(m_hListView, (int)row, 3, const_cast<LPWSTR>(szStr.c_str()));

        std::wstring dtStr = it.installDateIso.empty() ? L"\u2014" : it.installDateIso;
        ListView_SetItemText(m_hListView, (int)row, 4, const_cast<LPWSTR>(dtStr.c_str()));

        std::wstring archType;
        if (it.isTracedOnly) {
            archType = TR(L"Orphelin", L"Orphaned");
        } else if (it.category == AppCategory::StoreApp) {
            archType = it.is64Bit ? L"UWP 64-bit" : L"UWP Store";
        } else {
            archType = it.is64Bit ? L"64-bit" : L"32-bit";
            if (it.isMsi) archType += L" MSI";
        }
        ListView_SetItemText(m_hListView, (int)row, 5, const_cast<LPWSTR>(archType.c_str()));

        if (newSel < 0 && !prevName.empty() && it.displayName == prevName && it.publisher == prevPub)
            newSel = static_cast<int>(row);
    }

    const int count = static_cast<int>(m_filteredIndices.size());
    if (count > 0) {
        // Programme toujours présent : on le garde ; sinon (désinstallé) on prend
        // celui qui a pris sa place, au même rang.
        if (newSel < 0) newSel = (prevSel >= 0) ? std::min(prevSel, count - 1) : 0;
        m_selectedFilteredIdx = newSel;
        ListView_SetItemState(m_hListView, newSel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);

        // Restaure le défilement, puis s'assure que la sélection est visible.
        if (prevTop > 0) {
            RECT rc = {};
            if (ListView_GetItemRect(m_hListView, 0, &rc, LVIR_BOUNDS)) {
                int h = rc.bottom - rc.top;
                if (h > 0) ListView_Scroll(m_hListView, 0, std::min(prevTop, count - 1) * h);
            }
        }
        ListView_EnsureVisible(m_hListView, newSel, FALSE);
    } else {
        m_selectedFilteredIdx = -1;
    }

    ::SendMessageW(m_hListView, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(m_hListView, nullptr, TRUE);
    ::InvalidateRect(m_hWnd, nullptr, FALSE);
}

void MainWindow::StartCleanerScan() {
    m_cancelCleanerScan.store(true);
    if (m_cleanerThread.joinable()) m_cleanerThread.join();

    m_cancelCleanerScan.store(false);
    m_cleanerScanning.store(true);
    m_diskSpace = SystemCleaner::QuerySystemDiskSpace();

    switch (m_activeCleanerTool) {
        case CleanerTool::DiskCleanup:     m_statusEngineText = TR(L"Analyse des fichiers temporaires et caches...", L"Scanning temporary files and caches..."); break;
        case CleanerTool::DuplicateFinder: m_statusEngineText = TR(L"Recherche des fichiers en doublon (3 passes)...", L"Scanning for duplicate files (3-pass)..."); break;
        case CleanerTool::LargeFiles:      m_statusEngineText = TR(L"Recherche des fichiers volumineux...", L"Scanning for large files..."); break;
        case CleanerTool::BrokenItems:     m_statusEngineText = TR(L"Recherche des raccourcis brisés et dossiers vides...", L"Scanning for broken shortcuts & empty folders..."); break;
    }
    ::InvalidateRect(m_hWnd, nullptr, FALSE);

    CleanerTool tool = m_activeCleanerTool;
    std::wstring targetDir = m_customCleanerDir;
    HWND hNotify = m_hWnd;

    m_cleanerThread = std::thread([this, tool, targetDir, hNotify]() {
        HRESULT hrCo = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        try {
            auto results = SystemCleaner::RunScan(tool, targetDir, m_cancelCleanerScan);
            if (!m_cancelCleanerScan.load()) {
                {
                    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
                    m_cleanerItems = std::move(results);
                }
                if (::IsWindow(hNotify)) {
                    ::PostMessageW(hNotify, WM_APP_CLEANER_DONE, 0, 0);
                }
            }
        } catch (...) {
        }
        m_cleanerScanning.store(false);
        if (SUCCEEDED(hrCo)) ::CoUninitialize();
    });
}

void MainWindow::SyncCleanerCheckStatesFromListView() {
    if (!m_hListView || m_appMode != AppMode::SystemCleaner) return;
    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    int cnt = ListView_GetItemCount(m_hListView);
    for (int row = 0; row < cnt && (size_t)row < m_filteredCleanerIndices.size(); ++row) {
        size_t idx = m_filteredCleanerIndices[row];
        if (idx < m_cleanerItems.size()) {
            m_cleanerItems[idx].checked = (ListView_GetCheckState(m_hListView, row) != FALSE);
        }
    }
}

void MainWindow::ApplyCleanerFilter() {
    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    m_filteredCleanerIndices.clear();
    std::wstring q = ToLower(Trim(m_searchQuery));

    for (size_t i = 0; i < m_cleanerItems.size(); ++i) {
        const auto& it = m_cleanerItems[i];
        if (!q.empty()) {
            bool match = (ToLower(it.title).find(q) != std::wstring::npos) ||
                         (ToLower(it.category).find(q) != std::wstring::npos) ||
                         (ToLower(it.fullPath).find(q) != std::wstring::npos);
            if (!match) continue;
        }
        m_filteredCleanerIndices.push_back(i);
    }

    PopulateCleanerListView();
}

void MainWindow::PopulateCleanerListView() {
    if (!m_hListView || m_appMode != AppMode::SystemCleaner) return;
    // Inserting a row fires LVN_ITEMCHANGED with the box still unchecked: syncing then would
    // overwrite every item's default "checked" state before ListView_SetCheckState applies it.
    m_populatingCleaner = true;
    ::SendMessageW(m_hListView, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(m_hListView);

    for (size_t row = 0; row < m_filteredCleanerIndices.size(); ++row) {
        size_t idx = m_filteredCleanerIndices[row];
        const auto& it = m_cleanerItems[idx];

        LVITEMW lvi = {};
        lvi.mask     = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        lvi.iItem    = static_cast<int>(row);
        lvi.iSubItem = 0;
        lvi.pszText  = const_cast<LPWSTR>(it.title.c_str());
        lvi.iImage   = m_defaultCleanerIconIdx;
        lvi.lParam   = static_cast<LPARAM>(idx);
        ListView_InsertItem(m_hListView, &lvi);

        ListView_SetItemText(m_hListView, (int)row, 1, const_cast<LPWSTR>(it.category.c_str()));

        std::wstring szStr = FormatBytes(it.sizeBytes);
        ListView_SetItemText(m_hListView, (int)row, 2, const_cast<LPWSTR>(szStr.c_str()));

        std::wstring cntStr = it.fileCount > 0 ? std::to_wstring(it.fileCount) : L"\u2014";
        ListView_SetItemText(m_hListView, (int)row, 3, const_cast<LPWSTR>(cntStr.c_str()));

        ListView_SetItemText(m_hListView, (int)row, 4, const_cast<LPWSTR>(it.fullPath.c_str()));
        ListView_SetItemText(m_hListView, (int)row, 5, const_cast<LPWSTR>(it.detail.c_str()));
        ListView_SetCheckState(m_hListView, (int)row, it.checked ? TRUE : FALSE);
    }

    if (!m_filteredCleanerIndices.empty()) {
        ListView_SetItemState(m_hListView, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    m_populatingCleaner = false;

    ::SendMessageW(m_hListView, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(m_hListView, nullptr, TRUE);
    ::InvalidateRect(m_hWnd, nullptr, FALSE);
}

const CleanerItem* MainWindow::GetSelectedCleanerItem() const {
    if (!m_hListView || m_appMode != AppMode::SystemCleaner) return nullptr;
    int selRow = ListView_GetNextItem(m_hListView, -1, LVNI_SELECTED);
    if (selRow < 0 || (size_t)selRow >= m_filteredCleanerIndices.size()) return nullptr;
    size_t idx = m_filteredCleanerIndices[selRow];
    if (idx >= m_cleanerItems.size()) return nullptr;
    return &m_cleanerItems[idx];
}

size_t MainWindow::GetSelectedAllIndex() const {
    if (!m_hListView || m_appMode != AppMode::Uninstaller) return (size_t)-1;
    int selRow = ListView_GetNextItem(m_hListView, -1, LVNI_SELECTED);
    if (selRow < 0 || (size_t)selRow >= m_filteredIndices.size()) return (size_t)-1;
    return m_filteredIndices[selRow];
}

const UninstallItem* MainWindow::GetSelectedItem() const {
    size_t idx = GetSelectedAllIndex();
    if (idx == (size_t)-1 || idx >= m_allItems.size()) return nullptr;
    return &m_allItems[idx];
}

LRESULT MainWindow::OnListViewCustomDraw(LPNMLVCUSTOMDRAW lvcd) {
    switch (lvcd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;

    case CDDS_ITEMPREPAINT: {
        int row = static_cast<int>(lvcd->nmcd.dwItemSpec);
        bool isSelected = (ListView_GetItemState(m_hListView, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;

        bool isOrphan = false;
        if (m_appMode == AppMode::Uninstaller) {
            size_t allIdx = static_cast<size_t>(lvcd->nmcd.lItemlParam);
            if (allIdx < m_allItems.size()) {
                isOrphan = m_allItems[allIdx].isTracedOnly;
            }
        }

        if (isSelected) {
            // Draw our own accent-soft selection instead of the system highlight
            lvcd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            lvcd->clrTextBk = m_theme.accentSoft;
            lvcd->clrText   = m_theme.isDark ? RGB(255, 255, 255) : m_theme.text;
        } else if (isOrphan) {
            lvcd->clrTextBk = m_theme.dangerSoft;
            lvcd->clrText   = m_theme.danger;
        } else {
            lvcd->clrTextBk = (row % 2 == 0) ? m_theme.panel : m_theme.panelAlt;
            lvcd->clrText   = m_theme.text;
        }
        return CDRF_NOTIFYSUBITEMDRAW;
    }

    case (CDDS_ITEMPREPAINT | CDDS_SUBITEM): {
        int row = static_cast<int>(lvcd->nmcd.dwItemSpec);
        bool isSelected = (ListView_GetItemState(m_hListView, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        if (!isSelected) {
            if (lvcd->iSubItem == 1 || lvcd->iSubItem == 4 || lvcd->iSubItem == 5) {
                lvcd->clrText = m_theme.muted;
            } else {
                lvcd->clrText = m_theme.text;
            }
        }
        return CDRF_DODEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

void MainWindow::DrawTopbar(Gdiplus::Graphics& g, int width) {
    int topH = TopbarH();
    Gdiplus::SolidBrush panelBrush(ToGdip(m_theme.panel));
    g.FillRectangle(&panelBrush, 0, 0, width, topH);

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::FontFamily ffS(UiFontFamily(true));
    Gdiplus::Font fontBtn(&ffR, SF(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontBtnSemi(&ffS, SF(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::StringFormat sfCenter;
    sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::StringFormat sfLeft;
    sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // 1. Logo tile: 40 px, radius 11, accent fill, white stroke pictogram (box being removed)
    Gdiplus::RectF tile(SF(18.0f), (topH - SF(40.0f)) * 0.5f, SF(40.0f), SF(40.0f));
    Gdiplus::SolidBrush accentBrush(ToGdip(m_theme.accent));
    FillRoundedRect(g, tile, SF(11.0f), accentBrush);
    {
        float cx = tile.X + tile.Width * 0.5f;
        float cy = tile.Y + tile.Height * 0.5f + SF(1.0f);
        Gdiplus::Pen p(ToGdip(m_theme.accentText), SF(2.0f));
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::PointF lid[4] = { {cx - SF(9.0f), cy - SF(3.0f)}, {cx - SF(6.5f), cy - SF(8.0f)},
                                   {cx + SF(6.5f), cy - SF(8.0f)}, {cx + SF(9.0f), cy - SF(3.0f)} };
        g.DrawLines(&p, lid, 4);
        Gdiplus::RectF box(cx - SF(8.0f), cy - SF(3.0f), SF(16.0f), SF(11.0f));
        DrawRoundedRect(g, box, SF(2.0f), p);
        g.DrawLine(&p, cx - SF(3.5f), cy + SF(2.5f), cx + SF(3.5f), cy + SF(2.5f));
    }

    // 2. Thin separator
    float sepX = tile.GetRight() + SF(16.0f);
    Gdiplus::Pen sepPen(ToGdip(m_theme.cardBorder), 1.0f);
    g.DrawLine(&sepPen, sepX, topH * 0.5f - SF(14.0f), sepX, topH * 0.5f + SF(14.0f));

    // 3. Segmented control: grey rounded container, active segment white
    {
        int pad = S(4);
        Gdiplus::RectF cont((float)(m_rcTabUninstaller.left - pad), (float)(m_rcTabUninstaller.top - pad),
                            (float)(m_rcTabCleaner.right - m_rcTabUninstaller.left + pad * 2),
                            (float)(m_rcTabUninstaller.bottom - m_rcTabUninstaller.top + pad * 2));
        Gdiplus::SolidBrush pillBrush(ToGdip(m_theme.pill));
        FillRoundedRect(g, cont, SF(12.0f), pillBrush);

        auto drawSeg = [&](const RECT& rs, const wchar_t* label, bool active, bool hovered) {
            Gdiplus::RectF rf((float)rs.left, (float)rs.top, (float)(rs.right - rs.left), (float)(rs.bottom - rs.top));
            if (active) {
                FillRoundedRect(g, rf, SF(9.0f), panelBrush);
            } else if (hovered) {
                Gdiplus::SolidBrush hb(ToGdip(m_theme.pillHover));
                FillRoundedRect(g, rf, SF(9.0f), hb);
            }
            Gdiplus::SolidBrush tb(ToGdip(active ? m_theme.text : m_theme.muted));
            g.DrawString(label, -1, active ? &fontBtnSemi : &fontBtn, rf, &sfCenter, &tb);
        };
        drawSeg(m_rcTabUninstaller, TR(L"Désinstalleur", L"Uninstaller"),
                m_appMode == AppMode::Uninstaller, m_hoverTopId == TOP_TAB_UNINST);
        drawSeg(m_rcTabCleaner, TR(L"Nettoyage système", L"System Cleaner"),
                m_appMode == AppMode::SystemCleaner, m_hoverTopId == TOP_TAB_CLEANER);
    }

    // 4. Pill buttons (grey, borderless, radius 10)
    Gdiplus::SolidBrush textBrush(ToGdip(m_theme.text));
    auto pillRect = [&](const RECT& rb, bool hovered) {
        Gdiplus::RectF rf((float)rb.left, (float)rb.top, (float)(rb.right - rb.left), (float)(rb.bottom - rb.top));
        Gdiplus::SolidBrush b(ToGdip(hovered ? m_theme.pillHover : m_theme.pill));
        FillRoundedRect(g, rf, SF(10.0f), b);
        return rf;
    };
    Gdiplus::Pen iconPen(ToGdip(m_theme.text), SF(1.8f));
    iconPen.SetStartCap(Gdiplus::LineCapRound);
    iconPen.SetEndCap(Gdiplus::LineCapRound);
    iconPen.SetLineJoin(Gdiplus::LineJoinRound);

    {
        Gdiplus::RectF r1 = pillRect(m_rcZoomOutBtn, m_hoverTopId == TOP_ZOOM_OUT);
        g.DrawString(L"−", -1, &fontBtnSemi, r1, &sfCenter, &textBrush);
        Gdiplus::RectF r2 = pillRect(m_rcZoomResetBtn, m_hoverTopId == TOP_ZOOM_RESET);
        std::wstring pct = std::to_wstring(static_cast<int>(std::round(m_zoomFactor * 100.0f))) + L" %";
        g.DrawString(pct.c_str(), -1, &fontBtn, r2, &sfCenter, &textBrush);
        Gdiplus::RectF r3 = pillRect(m_rcZoomInBtn, m_hoverTopId == TOP_ZOOM_IN);
        g.DrawString(L"+", -1, &fontBtnSemi, r3, &sfCenter, &textBrush);
    }
    {
        // Theme pill: moon -> "Thème sombre" when light, sun -> "Thème clair" when dark
        Gdiplus::RectF rf = pillRect(m_rcThemeBtn, m_hoverTopId == TOP_THEME);
        float icx = rf.X + SF(20.0f);
        float icy = rf.Y + rf.Height * 0.5f;
        if (!m_theme.isDark) {
            // Crescent = big circle minus a smaller circle offset to the upper right (Feather "moon")
            const double kPi = 3.14159265358979;
            double r1 = 6.5, r2 = 5.2, ox = 3.4, oy = -3.4;
            double d = std::sqrt(ox * ox + oy * oy);
            double a = (r1 * r1 - r2 * r2 + d * d) / (2.0 * d);
            double phi = std::atan2(oy, ox) * 180.0 / kPi;               // direction of the bite
            double alpha = std::acos(a / r1) * 180.0 / kPi;              // half-angle of the bite on circle 1
            double hx = std::cos((phi - alpha) * kPi / 180.0) * r1 - ox; // second intersection seen from circle 2
            double hy = std::sin((phi - alpha) * kPi / 180.0) * r1 - oy;
            double beta = std::atan2(hy, hx) * 180.0 / kPi;
            double gamma = std::acos((d - a) / r2) * 180.0 / kPi;        // half-angle of the inner arc on circle 2
            Gdiplus::GraphicsPath moon;
            moon.AddArc(icx - SF((float)r1), icy - SF((float)r1), SF((float)(r1 * 2)), SF((float)(r1 * 2)),
                        (float)(phi + alpha), (float)(360.0 - 2.0 * alpha));
            moon.AddArc(icx + SF((float)(ox - r2)), icy + SF((float)(oy - r2)), SF((float)(r2 * 2)), SF((float)(r2 * 2)),
                        (float)beta, (float)(-2.0 * gamma));
            moon.CloseFigure();
            g.DrawPath(&iconPen, &moon);
        } else {
            g.DrawEllipse(&iconPen, icx - SF(3.5f), icy - SF(3.5f), SF(7.0f), SF(7.0f));
            for (int i = 0; i < 8; ++i) {
                float a = i * 3.14159265f / 4.0f;
                g.DrawLine(&iconPen, icx + std::cos(a) * SF(5.8f), icy + std::sin(a) * SF(5.8f),
                                     icx + std::cos(a) * SF(7.6f), icy + std::sin(a) * SF(7.6f));
            }
        }
        Gdiplus::RectF rt(rf.X + SF(34.0f), rf.Y, rf.Width - SF(40.0f), rf.Height);
        g.DrawString(m_theme.isDark ? TR(L"Thème clair", L"Light theme") : TR(L"Thème sombre", L"Dark theme"),
                     -1, &fontBtn, rt, &sfLeft, &textBrush);
    }
    {
        // Settings pill: gear icon only
        Gdiplus::RectF rf = pillRect(m_rcOptionsBtn, m_hoverTopId == TOP_OPTIONS);
        float gcx = rf.X + rf.Width * 0.5f;
        float gcy = rf.Y + rf.Height * 0.5f;
        g.DrawEllipse(&iconPen, gcx - SF(3.0f), gcy - SF(3.0f), SF(6.0f), SF(6.0f));
        g.DrawEllipse(&iconPen, gcx - SF(6.0f), gcy - SF(6.0f), SF(12.0f), SF(12.0f));
        for (int i = 0; i < 8; ++i) {
            float a = i * 3.14159265f / 4.0f;
            g.DrawLine(&iconPen, gcx + std::cos(a) * SF(6.0f), gcy + std::sin(a) * SF(6.0f),
                                 gcx + std::cos(a) * SF(8.2f), gcy + std::sin(a) * SF(8.2f));
        }
    }

    // 5. Single primary button (accent)
    {
        Gdiplus::RectF rf((float)m_rcPrimaryBtn.left, (float)m_rcPrimaryBtn.top,
                          (float)(m_rcPrimaryBtn.right - m_rcPrimaryBtn.left), (float)(m_rcPrimaryBtn.bottom - m_rcPrimaryBtn.top));
        Gdiplus::SolidBrush b(ToGdip(m_hoverTopId == TOP_PRIMARY ? m_theme.accentHover : m_theme.accent));
        FillRoundedRect(g, rf, SF(8.0f), b);
        int cmd = (m_appMode == AppMode::Uninstaller) ? IDM_ACT_UNINSTALL : IDM_CLEAN_EXECUTE;
        const wchar_t* label = (m_appMode == AppMode::Uninstaller)
            ? TR(L"Désinstaller", L"Uninstall")
            : TR(L"Nettoyer la sélection", L"Clean Selected");
        DrawRibbonVectorIcon(g, cmd, rf.X + SF(24.0f), rf.Y + rf.Height * 0.5f, ToGdip(m_theme.accentText));
        Gdiplus::SolidBrush tb(ToGdip(m_theme.accentText));
        Gdiplus::RectF rt(rf.X + SF(40.0f), rf.Y, rf.Width - SF(48.0f), rf.Height);
        g.DrawString(label, -1, &fontBtnSemi, rt, &sfLeft, &tb);
    }
}

void MainWindow::DrawRibbonVectorIcon(Gdiplus::Graphics& g, int cmdId, float cx, float cy, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, SF(1.8f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    auto s = [&](float v) { return v * m_scale; };

    switch (cmdId) {
    case IDM_VIEW_DESKTOP:
        g.DrawRectangle(&pen, cx - s(7.0f), cy - s(6.0f), s(14.0f), s(9.5f));
        g.DrawLine(&pen, cx - s(3.5f), cy + s(6.5f), cx + s(3.5f), cy + s(6.5f));
        g.DrawLine(&pen, cx, cy + s(3.5f), cx, cy + s(6.5f));
        break;
    case IDM_VIEW_STORE:
        g.DrawRectangle(&pen, cx - s(6.0f), cy - s(3.0f), s(12.0f), s(9.5f));
        g.DrawArc(&pen, cx - s(3.5f), cy - s(6.5f), s(7.0f), s(6.5f), 180.0f, 180.0f);
        break;
    case IDM_VIEW_ORPHANS:
    case IDM_CLEAN_BROKEN: {
        Gdiplus::PointF pts[3] = {
            Gdiplus::PointF(cx, cy - s(6.5f)),
            Gdiplus::PointF(cx + s(7.0f), cy + s(6.0f)),
            Gdiplus::PointF(cx - s(7.0f), cy + s(6.0f))
        };
        g.DrawPolygon(&pen, pts, 3);
        g.DrawLine(&pen, cx, cy - s(2.0f), cx, cy + s(2.5f));
        break;
    }
    case IDM_VIEW_REFRESH:
    case IDM_CLEAN_SCAN:
        g.DrawArc(&pen, cx - s(6.0f), cy - s(6.0f), s(12.0f), s(12.0f), 30.0f, 290.0f);
        g.DrawLine(&pen, cx + s(3.0f), cy - s(6.5f), cx + s(6.5f), cy - s(3.5f));
        g.DrawLine(&pen, cx + s(6.5f), cy - s(3.5f), cx + s(2.5f), cy - s(2.5f));
        break;
    case IDM_ACT_UNINSTALL:
    case IDM_CLEAN_EXECUTE:
        g.DrawLine(&pen, cx - s(6.5f), cy - s(4.0f), cx + s(6.5f), cy - s(4.0f));
        g.DrawRectangle(&pen, cx - s(5.0f), cy - s(4.0f), s(10.0f), s(10.5f));
        g.DrawLine(&pen, cx - s(2.0f), cy - s(6.0f), cx + s(2.0f), cy - s(6.0f));
        g.DrawLine(&pen, cx - s(1.8f), cy - s(1.0f), cx - s(1.8f), cy + s(3.8f));
        g.DrawLine(&pen, cx + s(1.8f), cy - s(1.0f), cx + s(1.8f), cy + s(3.8f));
        break;
    case IDM_ACT_FORCE_REMOVE:
        g.DrawEllipse(&pen, cx - s(6.5f), cy - s(6.5f), s(13.0f), s(13.0f));
        g.DrawLine(&pen, cx - s(3.2f), cy - s(3.2f), cx + s(3.2f), cy + s(3.2f));
        g.DrawLine(&pen, cx + s(3.2f), cy - s(3.2f), cx - s(3.2f), cy + s(3.2f));
        break;
    case IDM_ACT_MODIFY:
        g.DrawLine(&pen, cx - s(6.0f), cy - s(3.5f), cx + s(6.0f), cy - s(3.5f));
        g.DrawLine(&pen, cx - s(6.0f), cy + s(3.5f), cx + s(6.0f), cy + s(3.5f));
        g.DrawEllipse(&pen, cx - s(2.0f), cy - s(5.5f), s(4.0f), s(4.0f));
        g.DrawEllipse(&pen, cx + s(1.0f), cy + s(1.5f), s(4.0f), s(4.0f));
        break;
    case IDM_ACT_REMOVE_ENTRY:
    case IDM_CLEAN_SEL_NONE:
        g.DrawLine(&pen, cx - s(6.0f), cy - s(4.5f), cx + s(6.0f), cy - s(4.5f));
        g.DrawLine(&pen, cx - s(6.0f), cy,           cx + s(1.0f), cy);
        g.DrawLine(&pen, cx - s(6.0f), cy + s(4.5f), cx + s(1.0f), cy + s(4.5f));
        g.DrawLine(&pen, cx + s(2.5f), cy + s(2.5f), cx + s(6.5f), cy + s(2.5f));
        break;
    case IDM_CLEAN_SEL_ALL:
        g.DrawRectangle(&pen, cx - s(6.0f), cy - s(6.0f), s(12.0f), s(12.0f));
        g.DrawLine(&pen, cx - s(3.5f), cy, cx - s(1.0f), cy + s(3.0f));
        g.DrawLine(&pen, cx - s(1.0f), cy + s(3.0f), cx + s(4.0f), cy - s(3.0f));
        break;
    case IDM_EXP_INSTALL_DIR:
    case IDM_CLEAN_PICK_DIR:
    case IDM_CLEAN_OPEN_DIR:
        g.DrawRectangle(&pen, cx - s(6.5f), cy - s(3.5f), s(13.0f), s(9.5f));
        g.DrawLine(&pen, cx - s(6.5f), cy - s(5.5f), cx - s(1.5f), cy - s(5.5f));
        g.DrawLine(&pen, cx - s(1.5f), cy - s(5.5f), cx + s(0.5f), cy - s(3.5f));
        break;
    case IDM_EXP_REG_KEY:
    case IDM_CLEAN_DUPLICATES:
        g.DrawRectangle(&pen, cx - s(6.5f), cy - s(6.0f), s(8.0f), s(8.0f));
        g.DrawRectangle(&pen, cx - s(1.5f), cy - s(1.0f), s(8.0f), s(8.0f));
        break;
    case IDM_CLEAN_DISK:
        // Hard drive cylinder / disk icon
        g.DrawRectangle(&pen, cx - s(7.0f), cy - s(4.5f), s(14.0f), s(9.0f));
        g.DrawEllipse(&pen, cx + s(2.5f), cy - s(1.5f), s(2.5f), s(2.5f));
        g.DrawLine(&pen, cx - s(4.5f), cy, cx - s(0.5f), cy);
        break;
    case IDM_CLEAN_LARGE_FILES:
        // Document with size bars
        g.DrawRectangle(&pen, cx - s(5.5f), cy - s(6.5f), s(11.0f), s(13.0f));
        g.DrawLine(&pen, cx - s(3.0f), cy + s(3.0f), cx + s(3.0f), cy + s(3.0f));
        g.DrawLine(&pen, cx - s(3.0f), cy,           cx + s(1.5f), cy);
        g.DrawLine(&pen, cx - s(3.0f), cy - s(3.0f), cx,           cy - s(3.0f));
        break;
    case IDM_EXP_EXPORT_HTML:
        g.DrawRectangle(&pen, cx - s(5.5f), cy - s(6.5f), s(11.0f), s(13.0f));
        g.DrawLine(&pen, cx - s(2.5f), cy - s(2.0f), cx + s(2.5f), cy - s(2.0f));
        g.DrawLine(&pen, cx - s(2.5f), cy + s(1.5f), cx + s(2.5f), cy + s(1.5f));
        break;
    }
}

int MainWindow::HitTopbar(POINT pt) const {
    if (::PtInRect(&m_rcZoomOutBtn, pt))     return TOP_ZOOM_OUT;
    if (::PtInRect(&m_rcZoomResetBtn, pt))   return TOP_ZOOM_RESET;
    if (::PtInRect(&m_rcZoomInBtn, pt))      return TOP_ZOOM_IN;
    if (::PtInRect(&m_rcThemeBtn, pt))       return TOP_THEME;
    if (::PtInRect(&m_rcOptionsBtn, pt))     return TOP_OPTIONS;
    if (::PtInRect(&m_rcPrimaryBtn, pt))     return TOP_PRIMARY;
    if (::PtInRect(&m_rcTabUninstaller, pt)) return TOP_TAB_UNINST;
    if (::PtInRect(&m_rcTabCleaner, pt))     return TOP_TAB_CLEANER;
    return TOP_NONE;
}

void MainWindow::DrawBanner(Gdiplus::Graphics& g, int width) {
    float y0 = (float)TopbarH();
    float bh = (float)BannerH();
    Gdiplus::SolidBrush bg(ToGdip(m_theme.banner));
    g.FillRectangle(&bg, 0.0f, y0, (float)width, bh);
    Gdiplus::Pen line(ToGdip(m_theme.bannerLine), 1.0f);
    g.DrawLine(&line, 0.0f, y0 + bh - 1.0f, (float)width, y0 + bh - 1.0f);

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::Font fontMeta(&ffR, SF(11.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontMsg(&ffR, SF(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.bannerMuted));
    Gdiplus::SolidBrush textBr(ToGdip(m_theme.bannerText));

    Gdiplus::StringFormat sfLeft;
    sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

    // Left: discreet meta
    std::wstring meta;
    if (m_appMode == AppMode::Uninstaller) {
        size_t desk = 0, store = 0, orph = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (const auto& it : m_allItems) {
                if (it.category == AppCategory::DesktopApp) ++desk; else ++store;
                if (it.isTracedOnly) ++orph;
            }
        }
        meta = std::to_wstring(desk) + TRS(L" programmes bureau · ", L" desktop apps · ") +
               std::to_wstring(store) + TRS(L" Store · ", L" Store · ") +
               std::to_wstring(orph) + TRS(L" orphelin(s)", L" orphaned");
    } else {
        meta = TRS(L"Disque ", L"Drive ") + m_diskSpace.driveRoot + L" · " + FormatBytes(m_diskSpace.freeBytes) +
               TRS(L" libres sur ", L" free of ") + FormatBytes(m_diskSpace.totalBytes);
    }
    float metaW = std::min(SF(340.0f), width * 0.30f);
    g.DrawString(meta.c_str(), -1, &fontMeta, Gdiplus::RectF(SF(18.0f), y0, metaW, bh), &sfLeft, &mutedBr);

    // Right: transparent banner buttons (text + icon grey, light fill on hover only)
    float rx = (float)width - SF(18.0f);
    float btnH = SF(26.0f);
    float btnY = y0 + (bh - btnH) * 0.5f;
    for (int i = (int)m_bannerButtons.size() - 1; i >= 0; --i) {
        auto& b = m_bannerButtons[i];
        Gdiplus::RectF measured;
        g.MeasureString(b.label.c_str(), -1, &fontMsg, Gdiplus::PointF(0, 0), &measured);
        float bw = SF(12.0f) + SF(14.0f) + SF(6.0f) + measured.Width + SF(10.0f);
        Gdiplus::RectF rf(rx - bw, btnY, bw, btnH);
        b.bounds = { (LONG)rf.X, (LONG)rf.Y, (LONG)rf.GetRight(), (LONG)rf.GetBottom() };
        bool hov = (i == m_hoveredBannerIdx);
        if (hov) {
            Gdiplus::SolidBrush hb(ToGdip(m_theme.bannerHover));
            FillRoundedRect(g, rf, SF(8.0f), hb);
        }
        COLORREF fg = hov ? m_theme.bannerText : m_theme.bannerMuted;
        DrawRibbonVectorIcon(g, b.cmdId, rf.X + SF(12.0f) + SF(7.0f), rf.Y + btnH * 0.5f, ToGdip(fg));
        Gdiplus::SolidBrush tb(ToGdip(fg));
        g.DrawString(b.label.c_str(), -1, &fontMsg, Gdiplus::RectF(rf.X + SF(32.0f), rf.Y, measured.Width + SF(4.0f), btnH), &sfLeft, &tb);
        rx -= bw + SF(4.0f);
    }

    // Center: status dot (6 px) + message (12 px) + thin progress bar (4 px) while busy
    bool busy = IsBusy();
    Gdiplus::RectF msgSize;
    g.MeasureString(m_statusEngineText.c_str(), -1, &fontMsg, Gdiplus::PointF(0, 0), &msgSize);
    float barW = busy ? SF(90.0f) : 0.0f;
    float total = SF(6.0f) + SF(8.0f) + msgSize.Width + (busy ? SF(10.0f) + barW : 0.0f);
    float minX = SF(18.0f) + metaW + SF(12.0f);
    float maxX = rx - SF(12.0f);
    float sx = std::max(minX, (width - total) * 0.5f);
    if (sx + total > maxX) sx = std::max(minX, maxX - total);
    float cy = y0 + bh * 0.5f;

    Gdiplus::SolidBrush dot(ToGdip(busy ? m_theme.accent : m_theme.success));
    g.FillEllipse(&dot, sx, cy - SF(3.0f), SF(6.0f), SF(6.0f));
    float msgX = sx + SF(14.0f);
    float msgW = std::max(0.0f, std::min(msgSize.Width + SF(2.0f), maxX - msgX - (busy ? SF(10.0f) + barW : 0.0f)));
    g.DrawString(m_statusEngineText.c_str(), -1, &fontMsg, Gdiplus::RectF(msgX, y0, msgW, bh), &sfLeft, &textBr);

    if (busy) {
        Gdiplus::RectF track(msgX + msgW + SF(10.0f), cy - SF(2.0f), barW, SF(4.0f));
        Gdiplus::SolidBrush trackBr(ToGdip(m_theme.bannerIsDefault ? m_theme.pill : m_theme.bannerLine));
        FillRoundedRect(g, track, SF(2.0f), trackBr);
        float segW = barW * 0.35f;
        float travel = barW + segW;
        float pos = std::fmod(m_progressPhase * SF(3.0f), travel) - segW;
        float l = std::max(track.X, track.X + pos);
        float r = std::min(track.GetRight(), track.X + pos + segW);
        if (r > l + 1.0f) {
            Gdiplus::SolidBrush segBr(ToGdip(m_theme.accent));
            FillRoundedRect(g, Gdiplus::RectF(l, track.Y, r - l, track.Height), SF(2.0f), segBr);
        }
    }
}

void MainWindow::DrawCanvas(Gdiplus::Graphics& g) {
    Gdiplus::SolidBrush panelBr(ToGdip(m_theme.panel));
    Gdiplus::Pen cardPen(ToGdip(m_theme.cardBorder), 1.0f);

    // Large white rounded search field (height 40, radius 10) with magnifier on the left
    Gdiplus::RectF rs((float)m_rcSearchBox.left, (float)m_rcSearchBox.top,
                      (float)(m_rcSearchBox.right - m_rcSearchBox.left - 1), (float)(m_rcSearchBox.bottom - m_rcSearchBox.top - 1));
    FillRoundedRect(g, rs, SF(10.0f), panelBr);
    DrawRoundedRect(g, rs, SF(10.0f), cardPen);
    Gdiplus::Pen mag(ToGdip(m_theme.muted), SF(1.8f));
    mag.SetStartCap(Gdiplus::LineCapRound);
    mag.SetEndCap(Gdiplus::LineCapRound);
    float mcx = rs.X + SF(20.0f);
    float mcy = rs.Y + rs.Height * 0.5f;
    g.DrawEllipse(&mag, mcx - SF(6.0f), mcy - SF(6.0f), SF(10.5f), SF(10.5f));
    g.DrawLine(&mag, mcx + SF(3.2f), mcy + SF(3.2f), mcx + SF(6.5f), mcy + SF(6.5f));

    // White card (radius 12, very soft border) holding the list
    Gdiplus::RectF rc((float)m_rcListCard.left, (float)m_rcListCard.top,
                      (float)(m_rcListCard.right - m_rcListCard.left - 1), (float)(m_rcListCard.bottom - m_rcListCard.top - 1));
    FillRoundedRect(g, rc, SF(12.0f), panelBr);
    DrawRoundedRect(g, rc, SF(12.0f), cardPen);
}

void MainWindow::DrawSidebar(Gdiplus::Graphics& g, const RECT& rcSide) {
    float x = (float)rcSide.left;
    float y = (float)rcSide.top;
    float w = (float)(rcSide.right - rcSide.left);
    float h = (float)(rcSide.bottom - rcSide.top);

    Gdiplus::SolidBrush panelBr(ToGdip(m_theme.panel));
    g.FillRectangle(&panelBr, x, y, w, h);
    Gdiplus::Pen cardPen(ToGdip(m_theme.cardBorder), 1.0f);
    g.DrawLine(&cardPen, x + w - 1.0f, y, x + w - 1.0f, y + h);

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::FontFamily ffS(UiFontFamily(true));
    Gdiplus::Font fontTitle(&ffS, SF(17.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontItem(&ffR, SF(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontItemSemi(&ffS, SF(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontSub(&ffR, SF(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::StringFormat sfLeft;
    sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::StringFormat sfRight;
    sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
    sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // Header: semibold 17 px title + chevron, thin bottom line
    float hdrH = SF(58.0f);
    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));
    const wchar_t* title = (m_appMode == AppMode::Uninstaller) ? TR(L"Programmes", L"Programs") : TR(L"Nettoyage", L"Cleanup");
    g.DrawString(title, -1, &fontTitle, Gdiplus::RectF(x + SF(22.0f), y, w - SF(60.0f), hdrH), &sfLeft, &textBr);
    {
        Gdiplus::Pen chev(ToGdip(m_theme.text), SF(2.0f));
        chev.SetStartCap(Gdiplus::LineCapRound);
        chev.SetEndCap(Gdiplus::LineCapRound);
        chev.SetLineJoin(Gdiplus::LineJoinRound);
        float ccx = x + w - SF(28.0f);
        float ccy = y + hdrH * 0.5f;
        Gdiplus::PointF pts[3] = { {ccx - SF(6.0f), ccy - SF(3.0f)}, {ccx, ccy + SF(3.0f)}, {ccx + SF(6.0f), ccy - SF(3.0f)} };
        g.DrawLines(&chev, pts, 3);
    }
    g.DrawLine(&cardPen, x, y + hdrH, x + w - 1.0f, y + hdrH);

    // Active states + per-view counts
    size_t cntDesk = 0, cntStore = 0, cntOrph = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (const auto& it : m_allItems) {
            if (it.category == AppCategory::DesktopApp) ++cntDesk; else ++cntStore;
            if (it.isTracedOnly) ++cntOrph;
        }
    }
    for (auto& btn : m_ribbonButtons) {
        if (m_appMode == AppMode::Uninstaller) {
            if (btn.cmdId == IDM_VIEW_DESKTOP) btn.isActive = (m_activeCategory == AppCategory::DesktopApp && !m_onlyOrphans);
            if (btn.cmdId == IDM_VIEW_STORE)   btn.isActive = (m_activeCategory == AppCategory::StoreApp);
            if (btn.cmdId == IDM_VIEW_ORPHANS) btn.isActive = m_onlyOrphans;
        } else {
            if (btn.cmdId == IDM_CLEAN_DISK)        btn.isActive = (m_activeCleanerTool == CleanerTool::DiskCleanup);
            if (btn.cmdId == IDM_CLEAN_DUPLICATES)  btn.isActive = (m_activeCleanerTool == CleanerTool::DuplicateFinder);
            if (btn.cmdId == IDM_CLEAN_LARGE_FILES) btn.isActive = (m_activeCleanerTool == CleanerTool::LargeFiles);
            if (btn.cmdId == IDM_CLEAN_BROKEN)      btn.isActive = (m_activeCleanerTool == CleanerTool::BrokenItems);
        }
    }

    g.SetClip(Gdiplus::RectF(x, y + hdrH + 1.0f, w - 1.0f, h - hdrH - 1.0f));
    for (size_t i = 0; i < m_ribbonButtons.size(); ++i) {
        const auto& btn = m_ribbonButtons[i];
        if (btn.groupLabelY >= 0) {
            g.DrawString(btn.groupName.c_str(), -1, &fontSub,
                         Gdiplus::RectF(x + SF(24.0f), (float)btn.groupLabelY, w - SF(48.0f), SF(26.0f)), &sfLeft, &mutedBr);
        }
        Gdiplus::RectF r((float)btn.bounds.left, (float)btn.bounds.top,
                         (float)(btn.bounds.right - btn.bounds.left), (float)(btn.bounds.bottom - btn.bounds.top));
        bool hovered = ((int)i == m_hoveredRibbonIdx);
        if (btn.isActive) {
            Gdiplus::SolidBrush br(ToGdip(m_theme.accentSoft));
            FillRoundedRect(g, r, SF(8.0f), br);
        } else if (hovered) {
            Gdiplus::SolidBrush br(ToGdip(m_theme.pill));
            FillRoundedRect(g, r, SF(8.0f), br);
        }

        COLORREF fg = m_theme.text;
        if (btn.isDanger) fg = m_theme.danger;
        if (btn.isActive) fg = m_theme.accent;
        DrawRibbonVectorIcon(g, btn.cmdId, r.X + SF(20.0f), r.Y + r.Height * 0.5f, ToGdip(fg));

        std::wstring count;
        if (btn.cmdId == IDM_VIEW_DESKTOP) count = std::to_wstring(cntDesk);
        if (btn.cmdId == IDM_VIEW_STORE)   count = std::to_wstring(cntStore);
        if (btn.cmdId == IDM_VIEW_ORPHANS) count = std::to_wstring(cntOrph);

        Gdiplus::SolidBrush fgBr(ToGdip(fg));
        float countW = count.empty() ? 0.0f : SF(40.0f);
        g.DrawString(btn.label.c_str(), -1, btn.isActive ? &fontItemSemi : &fontItem,
                     Gdiplus::RectF(r.X + SF(40.0f), r.Y, r.Width - SF(48.0f) - countW, r.Height), &sfLeft, &fgBr);
        if (!count.empty()) {
            Gdiplus::SolidBrush cntBr(ToGdip(btn.isActive ? m_theme.accent : m_theme.muted));
            g.DrawString(count.c_str(), -1, &fontSub, Gdiplus::RectF(r.GetRight() - SF(12.0f) - countW, r.Y, countW, r.Height), &sfRight, &cntBr);
        }
    }
    g.ResetClip();
}

void MainWindow::DrawRightDockCleaner(Gdiplus::Graphics& g, const RECT& rcDock) {
    float x = (float)rcDock.left;
    float y = (float)rcDock.top;
    float w = (float)(rcDock.right - rcDock.left);
    float h = (float)(rcDock.bottom - rcDock.top);

    Gdiplus::SolidBrush panelBr(ToGdip(m_theme.panel));
    g.FillRectangle(&panelBr, x, y, w, h);
    Gdiplus::Pen cardPen(ToGdip(m_theme.cardBorder), 1.0f);
    g.DrawLine(&cardPen, x, y, x, y + h);

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::FontFamily ffS(UiFontFamily(true));
    Gdiplus::Font fontHeader(&ffS, SF(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontBig(&ffS, SF(17.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontLabel(&ffR, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontValue(&ffR, SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontValueSemi(&ffS, SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));
    Gdiplus::SolidBrush accentBr(ToGdip(m_theme.accent));
    Gdiplus::SolidBrush successBr(ToGdip(m_theme.success));
    Gdiplus::SolidBrush blockBr(ToGdip(m_theme.panelAlt));
    Gdiplus::StringFormat sfWrap;
    sfWrap.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);

    float px = x + SF(18.0f);
    float pw = w - SF(36.0f);
    g.DrawString(TR(L"Bilan du nettoyage", L"Cleanup Summary"), -1, &fontHeader, Gdiplus::PointF(px, y + SF(16.0f)), &textBr);
    float curY = y + SF(52.0f);

    // Block 1: system drive usage
    {
        Gdiplus::RectF blk(px, curY, pw, SF(86.0f));
        FillRoundedRect(g, blk, SF(10.0f), blockBr);
        float bx = blk.X + SF(14.0f), bw = blk.Width - SF(28.0f);
        std::wstring diskTitle = TRS(L"Disque système (", L"System drive (") + m_diskSpace.driveRoot + L")";
        g.DrawString(diskTitle.c_str(), -1, &fontLabel, Gdiplus::PointF(bx, blk.Y + SF(12.0f)), &mutedBr);
        Gdiplus::RectF bar(bx, blk.Y + SF(36.0f), bw, SF(6.0f));
        Gdiplus::SolidBrush trackBr(ToGdip(m_theme.pillHover));
        FillRoundedRect(g, bar, SF(3.0f), trackBr);
        float fillW = (float)(bw * std::min(100.0, m_diskSpace.usedPercent) / 100.0);
        if (fillW > SF(6.0f)) {
            Gdiplus::SolidBrush fillBr(ToGdip(m_diskSpace.usedPercent > 88.0 ? m_theme.danger : m_theme.accent));
            FillRoundedRect(g, Gdiplus::RectF(bx, bar.Y, fillW, bar.Height), SF(3.0f), fillBr);
        }
        std::wstring stats = FormatBytes(m_diskSpace.freeBytes) + TRS(L" libres sur ", L" free of ") + FormatBytes(m_diskSpace.totalBytes);
        g.DrawString(stats.c_str(), -1, &fontValue, Gdiplus::PointF(bx, blk.Y + SF(52.0f)), &textBr);
        curY += blk.Height + SF(12.0f);
    }

    // Block 2: recoverable space + target folder
    uint64_t checkedBytes = 0;
    size_t   checkedCount = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (const auto& it : m_cleanerItems) {
            if (it.checked) { checkedBytes += it.sizeBytes; ++checkedCount; }
        }
    }
    {
        Gdiplus::RectF blk(px, curY, pw, SF(130.0f));
        FillRoundedRect(g, blk, SF(10.0f), blockBr);
        float bx = blk.X + SF(14.0f), bw = blk.Width - SF(28.0f);
        g.DrawString(TR(L"Espace récupérable sélectionné", L"Selected recoverable space"), -1, &fontLabel, Gdiplus::PointF(bx, blk.Y + SF(12.0f)), &mutedBr);
        g.DrawString(FormatBytes(checkedBytes).c_str(), -1, &fontBig, Gdiplus::PointF(bx, blk.Y + SF(30.0f)), &successBr);
        std::wstring cnt = std::to_wstring(checkedCount) + TRS(L" élément(s) coché(s)", L" item(s) checked");
        g.DrawString(cnt.c_str(), -1, &fontLabel, Gdiplus::PointF(bx, blk.Y + SF(56.0f)), &mutedBr);
        g.DrawString(TR(L"Dossier cible", L"Target folder"), -1, &fontLabel, Gdiplus::PointF(bx, blk.Y + SF(80.0f)), &mutedBr);
        std::wstring targetDesc = m_customCleanerDir.empty()
            ? TRS(L"Dossiers utilisateur et système par défaut", L"Default user and system folders")
            : m_customCleanerDir;
        g.DrawString(targetDesc.c_str(), -1, &fontValue, Gdiplus::RectF(bx, blk.Y + SF(98.0f), bw, SF(22.0f)), &sfWrap, &textBr);
        curY += blk.Height + SF(12.0f);
    }

    // Block 3: selected item
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const CleanerItem* pSel = GetSelectedCleanerItem();
        if (pSel) {
            Gdiplus::RectF blk(px, curY, pw, SF(110.0f));
            FillRoundedRect(g, blk, SF(10.0f), blockBr);
            float bx = blk.X + SF(14.0f), bw = blk.Width - SF(28.0f);
            g.DrawString(TR(L"Élément sélectionné", L"Selected item"), -1, &fontLabel, Gdiplus::PointF(bx, blk.Y + SF(12.0f)), &mutedBr);
            g.DrawString(pSel->title.c_str(), -1, &fontValueSemi, Gdiplus::RectF(bx, blk.Y + SF(30.0f), bw, SF(20.0f)), &sfWrap, &textBr);
            g.DrawString(pSel->fullPath.c_str(), -1, &fontLabel, Gdiplus::RectF(bx, blk.Y + SF(52.0f), bw, SF(32.0f)), &sfWrap, &mutedBr);
            g.DrawString(pSel->detail.c_str(), -1, &fontLabel, Gdiplus::RectF(bx, blk.Y + SF(86.0f), bw, SF(18.0f)), &sfWrap, &accentBr);
        }
    }

    // Pill action buttons at the bottom
    int btnH  = S(36);
    int btnY  = rcDock.bottom - S(18) - btnH * 2 - S(8);
    int halfW = (int)(pw - SF(8.0f)) / 2;
    int l     = (int)px;
    m_rcDockBtn1 = { l, btnY, l + halfW, btnY + btnH };
    m_rcDockBtn2 = { l + halfW + S(8), btnY, (int)(px + pw), btnY + btnH };
    m_rcDockBtn3 = { l, btnY + btnH + S(8), l + halfW, btnY + btnH * 2 + S(8) };
    m_rcDockBtn4 = { l + halfW + S(8), btnY + btnH + S(8), (int)(px + pw), btnY + btnH * 2 + S(8) };

    Gdiplus::StringFormat sfC;
    sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    auto drawPillBtn = [&](const RECT& rb, const wchar_t* text, COLORREF fg) {
        Gdiplus::RectF rf((float)rb.left, (float)rb.top, (float)(rb.right - rb.left), (float)(rb.bottom - rb.top));
        Gdiplus::SolidBrush b(ToGdip(m_theme.pill));
        FillRoundedRect(g, rf, SF(10.0f), b);
        Gdiplus::SolidBrush tb(ToGdip(fg));
        g.DrawString(text, -1, &fontValue, rf, &sfC, &tb);
    };
    drawPillBtn(m_rcDockBtn1, TR(L"Nettoyer la sélection", L"Clean Selected"), m_theme.danger);
    drawPillBtn(m_rcDockBtn2, TR(L"Relancer l'analyse", L"Rescan"), m_theme.text);
    drawPillBtn(m_rcDockBtn3, TR(L"Ouvrir le dossier", L"Open Folder"), m_theme.text);
    drawPillBtn(m_rcDockBtn4, TR(L"Choisir un dossier…", L"Pick a Folder…"), m_theme.text);
}

void MainWindow::DrawRightDock(Gdiplus::Graphics& g, const RECT& rcDock) {
    if (m_appMode == AppMode::SystemCleaner) {
        DrawRightDockCleaner(g, rcDock);
        return;
    }

    float x = (float)rcDock.left;
    float y = (float)rcDock.top;
    float w = (float)(rcDock.right - rcDock.left);
    float h = (float)(rcDock.bottom - rcDock.top);

    Gdiplus::SolidBrush panelBr(ToGdip(m_theme.panel));
    g.FillRectangle(&panelBr, x, y, w, h);
    Gdiplus::Pen cardPen(ToGdip(m_theme.cardBorder), 1.0f);
    g.DrawLine(&cardPen, x, y, x, y + h);

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::FontFamily ffS(UiFontFamily(true));
    Gdiplus::Font fontHeader(&ffS, SF(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontName(&ffS, SF(14.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontLabel(&ffR, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontValue(&ffR, SF(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));
    Gdiplus::SolidBrush blockBr(ToGdip(m_theme.panelAlt));

    float px = x + SF(18.0f);
    float pw = w - SF(36.0f);
    g.DrawString(TR(L"Détails du programme", L"Program Details"), -1, &fontHeader, Gdiplus::PointF(px, y + SF(16.0f)), &textBr);

    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    const UninstallItem* pItem = GetSelectedItem();
    if (!pItem) {
        g.DrawString(TR(L"Sélectionnez un programme dans la liste.", L"Select a program from the list."), -1, &fontValue,
                     Gdiplus::PointF(px, y + SF(54.0f)), &mutedBr);
        m_rcDockBtn1 = m_rcDockBtn2 = m_rcDockBtn3 = m_rcDockBtn4 = {0, 0, 0, 0};
        return;
    }

    // Identity block: icon + name + publisher/version
    float curY = y + SF(52.0f);
    {
        Gdiplus::RectF blk(px, curY, pw, SF(66.0f));
        FillRoundedRect(g, blk, SF(10.0f), blockBr);
        int lgIconPx = std::max(32, S(38));
        if (pItem->hLargeIcon) {
            HDC hdc = g.GetHDC();
            ::DrawIconEx(hdc, (int)blk.X + S(14), (int)(blk.Y + (blk.Height - lgIconPx) * 0.5f), pItem->hLargeIcon, lgIconPx, lgIconPx, 0, nullptr, DI_NORMAL);
            g.ReleaseHDC(hdc);
        } else {
            DrawTechNapaLogo(g, blk.X + SF(32.0f), blk.Y + blk.Height * 0.5f, SF(14.0f), m_theme);
        }
        Gdiplus::StringFormat sfEllipsis;
        sfEllipsis.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfEllipsis.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        float tx = blk.X + SF(64.0f), tw = blk.Width - SF(76.0f);
        g.DrawString(pItem->displayName.c_str(), -1, &fontName, Gdiplus::RectF(tx, blk.Y + SF(12.0f), tw, SF(22.0f)), &sfEllipsis, &textBr);
        std::wstring pubVer = (pItem->publisher.empty() ? TRS(L"Éditeur inconnu", L"Unknown publisher") : pItem->publisher);
        if (!pItem->displayVersion.empty()) pubVer += L" · v" + pItem->displayVersion;
        g.DrawString(pubVer.c_str(), -1, &fontLabel, Gdiplus::RectF(tx, blk.Y + SF(36.0f), tw, SF(20.0f)), &sfEllipsis, &mutedBr);
        curY += blk.Height + SF(12.0f);
    }

    // Detail fields block
    std::wstring typeDesc;
    if (pItem->category == AppCategory::StoreApp) {
        typeDesc = TRS(L"Application Windows Store (", L"Windows Store app (") + std::wstring(pItem->is64Bit ? L"64-bit" : L"32-bit") + L")";
    } else {
        typeDesc = std::wstring(pItem->is64Bit ? TR(L"Application 64-bit", L"64-bit application") : TR(L"Application 32-bit", L"32-bit application"));
        if (pItem->isMsi) typeDesc += L" · Windows Installer";
    }
    if (pItem->isTracedOnly) typeDesc += TR(L" · trace orpheline", L" · orphaned trace");

    struct Field { const wchar_t* label; std::wstring value; COLORREF color; };
    std::vector<Field> fields = {
        { TR(L"Architecture et format", L"Architecture & format"), typeDesc, pItem->isTracedOnly ? m_theme.danger : m_theme.text },
        { TR(L"Taille et date d'installation", L"Size & install date"),
          FormatBytes(pItem->sizeBytes) + L"  ·  " + (pItem->installDateIso.empty() ? TRS(L"date inconnue", L"unknown date") : pItem->installDateIso), m_theme.text },
        { TR(L"Dossier d'installation", L"Installation folder"),
          pItem->installLocation.empty() ? TRS(L"Non spécifié", L"Not specified") : pItem->installLocation, m_theme.text },
        { TR(L"Clé de registre", L"Registry key"), GetRootKeyShortName(pItem->regRoot) + L"\\" + pItem->regSubKey, m_theme.text },
        { TR(L"Commande de désinstallation", L"Uninstall command"), pItem->uninstallString, m_theme.text }
    };

    int btnH = S(36);
    int btnY = rcDock.bottom - S(18) - btnH * 2 - S(8);
    float blkH = std::max(SF(60.0f), (float)btnY - SF(12.0f) - curY);
    Gdiplus::RectF blk(px, curY, pw, blkH);
    FillRoundedRect(g, blk, SF(10.0f), blockBr);
    g.SetClip(blk);
    float fy = blk.Y + SF(12.0f);
    Gdiplus::StringFormat sfWrap;
    sfWrap.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
    for (const auto& f : fields) {
        g.DrawString(f.label, -1, &fontLabel, Gdiplus::PointF(blk.X + SF(14.0f), fy), &mutedBr);
        fy += SF(17.0f);
        float valH = (f.value.size() > 40) ? SF(34.0f) : SF(18.0f);
        Gdiplus::SolidBrush valBr(ToGdip(f.color));
        g.DrawString(f.value.empty() ? L"—" : f.value.c_str(), -1, &fontValue,
                     Gdiplus::RectF(blk.X + SF(14.0f), fy, blk.Width - SF(28.0f), valH), &sfWrap, &valBr);
        fy += valH + SF(10.0f);
    }
    g.ResetClip();

    // Pill action buttons
    int halfW = (int)(pw - SF(8.0f)) / 2;
    int l     = (int)px;
    m_rcDockBtn1 = { l, btnY, l + halfW, btnY + btnH };
    m_rcDockBtn2 = { l + halfW + S(8), btnY, (int)(px + pw), btnY + btnH };
    m_rcDockBtn3 = { l, btnY + btnH + S(8), l + halfW, btnY + btnH * 2 + S(8) };
    m_rcDockBtn4 = { l + halfW + S(8), btnY + btnH + S(8), (int)(px + pw), btnY + btnH * 2 + S(8) };

    Gdiplus::StringFormat sfC;
    sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    auto drawPillBtn = [&](const RECT& rb, const wchar_t* text, COLORREF fg) {
        Gdiplus::RectF rf((float)rb.left, (float)rb.top, (float)(rb.right - rb.left), (float)(rb.bottom - rb.top));
        Gdiplus::SolidBrush b(ToGdip(m_theme.pill));
        FillRoundedRect(g, rf, SF(10.0f), b);
        Gdiplus::SolidBrush tb(ToGdip(fg));
        g.DrawString(text, -1, &fontValue, rf, &sfC, &tb);
    };
    drawPillBtn(m_rcDockBtn1, TR(L"Désinstaller", L"Uninstall"), m_theme.accent);
    drawPillBtn(m_rcDockBtn2, TR(L"Suppression forcée", L"Force Remove"), m_theme.danger);
    drawPillBtn(m_rcDockBtn3, TR(L"Ouvrir le dossier", L"Open Folder"), m_theme.text);
    drawPillBtn(m_rcDockBtn4, TR(L"Ouvrir RegEdit", L"Open RegEdit"), m_theme.text);
}

void MainWindow::DrawStatusBar(Gdiplus::Graphics& g, const RECT& rcStatus) {
    float x = (float)rcStatus.left;
    float y = (float)rcStatus.top;
    float w = (float)(rcStatus.right - rcStatus.left);
    float h = (float)(rcStatus.bottom - rcStatus.top);

    Gdiplus::SolidBrush bgBr(ToGdip(m_theme.panel));
    g.FillRectangle(&bgBr, x, y, w, h);
    Gdiplus::Pen cardPen(ToGdip(m_theme.cardBorder), 1.0f);
    g.DrawLine(&cardPen, x, y, x + w, y);

    std::wstringstream leftSs;
    if (m_appMode == AppMode::Uninstaller) {
        uint64_t totalSize = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (size_t idx : m_filteredIndices) {
                if (idx < m_allItems.size()) totalSize += m_allItems[idx].sizeBytes;
            }
        }
        leftSs << m_filteredIndices.size() << TR(L" programme(s) affiché(s) · espace occupé : ", L" program(s) shown · total size: ")
               << FormatBytes(totalSize);
    } else {
        uint64_t checkedSize = 0;
        size_t checkedCnt = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (const auto& it : m_cleanerItems) {
                if (it.checked) { checkedSize += it.sizeBytes; ++checkedCnt; }
            }
        }
        leftSs << m_filteredCleanerIndices.size() << TR(L" élément(s) détecté(s) · sélection : ", L" item(s) found · selected: ")
               << checkedCnt << L" (" << FormatBytes(checkedSize) << L")";
    }

    Gdiplus::FontFamily ffR(UiFontFamily());
    Gdiplus::Font fontStatus(&ffR, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));

    Gdiplus::StringFormat sfLeft;
    sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::StringFormat sfRight;
    sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
    sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    g.DrawString(leftSs.str().c_str(), -1, &fontStatus, Gdiplus::RectF(x + SF(18.0f), y, w * 0.65f, h), &sfLeft, &mutedBr);
    const wchar_t* right = m_isAdmin
        ? TR(L"TNUninstaller · Administrateur", L"TNUninstaller · Administrator")
        : TR(L"TNUninstaller · Mode standard", L"TNUninstaller · Standard mode");
    g.DrawString(right, -1, &fontStatus, Gdiplus::RectF(x + w * 0.6f, y, w * 0.4f - SF(18.0f), h), &sfRight, &mutedBr);
}

void MainWindow::OnPaint(HDC hdcWindow) {
    RECT rc = {};
    ::GetClientRect(m_hWnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC hdcMem = ::CreateCompatibleDC(hdcWindow);
    HBITMAP hbmMem = ::CreateCompatibleBitmap(hdcWindow, w, h);
    HBITMAP hbmOld = (HBITMAP)::SelectObject(hdcMem, hbmMem);

    {
        Gdiplus::Graphics g(hdcMem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        Gdiplus::SolidBrush bgBr(ToGdip(m_theme.bg));
        g.FillRectangle(&bgBr, 0, 0, w, h);

        DrawTopbar(g, w);
        DrawBanner(g, w);

        RECT rcSide = { 0, HeaderH(), SidebarW(), h - StatusBarH() };
        DrawSidebar(g, rcSide);
        DrawCanvas(g);

        int dockW = RightDockW();
        if (dockW > 0) {
            RECT rcDock = { w - dockW, HeaderH(), w, h - StatusBarH() };
            DrawRightDock(g, rcDock);
        } else {
            m_rcDockBtn1 = m_rcDockBtn2 = m_rcDockBtn3 = m_rcDockBtn4 = {0, 0, 0, 0};
        }

        RECT rcStatus = { 0, h - StatusBarH(), w, h };
        DrawStatusBar(g, rcStatus);
    }

    ::BitBlt(hdcWindow, 0, 0, w, h, hdcMem, 0, 0, SRCCOPY);
    ::SelectObject(hdcMem, hbmOld);
    ::DeleteObject(hbmMem);
    ::DeleteDC(hdcMem);
}

// Nom de programme raccourci pour l'intitulé du menu contextuel.
static std::wstring ShortMenuName(const std::wstring& name) {
    const size_t maxLen = 32;
    if (name.size() <= maxLen) return name;
    return name.substr(0, maxLen - 1) + L"…";
}

void MainWindow::ShowListContextMenu(POINT ptScreen) {
    if (m_appMode == AppMode::SystemCleaner) {
        const CleanerItem* pClean = GetSelectedCleanerItem();
        if (!pClean) return;

        std::vector<CustomMenuEntry> entries = {
            { IDM_CLEAN_EXECUTE,   TRS(L"Nettoyer la sélection",       L"Clean Selected Items"),     L"",   false, true,  false, false },
            { 0,                   L"",                                L"",                          true,  false, false, false },
            { IDM_EXP_INSTALL_DIR, TRS(L"Afficher dans l'Explorateur", L"Reveal in File Explorer"),  L"",   false, false, false, pClean->isRecycleBin },
            { IDM_CLEAN_SEL_ALL,   TRS(L"Tout sélectionner",           L"Select All"),               L"",   false, false, false, false },
            { IDM_CLEAN_SEL_NONE,  TRS(L"Tout désélectionner",         L"Unselect All"),             L"",   false, false, false, false },
            { 0,                   L"",                                L"",                          true,  false, false, false },
            { IDM_CLEAN_SCAN,      TRS(L"Actualiser l'analyse",        L"Refresh Scan"),             L"F5", false, false, false, false }
        };
        int cmd = WizardDialog::ShowContextMenuModal(m_hWnd, ptScreen, entries, m_theme, m_scale);
        if (cmd != 0) OnCommand(cmd);
        return;
    }

    const UninstallItem* pItem = GetSelectedItem();
    if (!pItem) return;

    std::vector<CustomMenuEntry> entries;
    entries.push_back({ IDM_ACT_UNINSTALL,    TRS(L"Désinstaller & nettoyer les traces", L"Uninstall & Clean Leftovers"), TRS(L"Entrée", L"Enter"),      false, false, true,  false });
    entries.push_back({ IDM_ACT_FORCE_REMOVE, TRS(L"Analyse & suppression forcée",       L"Deep Scan & Force Remove"),    TRS(L"Ctrl+Suppr", L"Ctrl+Del"),false, true,  false, false });
    if (!pItem->modifyPath.empty() && !pItem->noModify) {
        entries.push_back({ IDM_ACT_MODIFY,   TRS(L"Réparer / Modifier l'installation",  L"Repair / Modify Installation"),L"",                          false, false, false, false });
    }
    entries.push_back({ 0,                    L"",                                       L"",                             true,  false, false, false });
    entries.push_back({ IDM_EXP_INSTALL_DIR,  TRS(L"Ouvrir le dossier sur le disque",    L"Open Install Folder"),         L"Ctrl+D",                    false, false, false, pItem->installLocation.empty() });
    entries.push_back({ IDM_EXP_REG_KEY,      TRS(L"Inspecter dans le Registre",         L"Inspect in Registry Editor"),  L"Ctrl+R",                    false, false, false, pItem->regSubKey.empty() });
    entries.push_back({ IDM_EXP_GOOGLE,       TRS(L"Rechercher « ", L"Search for \"") + ShortMenuName(pItem->displayName) + TRS(L" » sur Google", L"\" on Google"), L"", false, false, false, pItem->displayName.empty() });
    entries.push_back({ IDM_EXP_COPY_INFO,    TRS(L"Copier la fiche technique",         L"Copy Program Details"),        L"",                          false, false, false, false });
    entries.push_back({ 0,                    L"",                                       L"",                             true,  false, false, false });
    entries.push_back({ IDM_ACT_REMOVE_ENTRY, TRS(L"Retirer l'entrée de la liste",       L"Remove Entry from List"),      L"",                          false, false, false, false });

    int cmd = WizardDialog::ShowContextMenuModal(m_hWnd, ptScreen, entries, m_theme, m_scale);
    if (cmd != 0) OnCommand(cmd);
}

void MainWindow::ActionPickCleanerFolder() {
    IFileOpenDialog* pfd = nullptr;
    if (SUCCEEDED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, reinterpret_cast<void**>(&pfd))) && pfd) {
        DWORD opts = 0;
        if (SUCCEEDED(pfd->GetOptions(&opts))) {
            pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        }
        pfd->SetTitle(TR(L"Choisir le dossier à analyser (Doublons / Fichiers volumineux)",
                         L"Select folder to scan (Duplicates / Large Files)"));
        if (SUCCEEDED(pfd->Show(m_hWnd))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    std::wstring picked = pszPath;
                    ::CoTaskMemFree(pszPath);
                    if (m_activeCleanerTool != CleanerTool::LargeFiles && SystemCleaner::IsOsOrProgramsFolder(picked)) {
                        // Security (S-14): never hunt for "duplicates" among system or program files
                        psi->Release();
                        pfd->Release();
                        WizardDialog::ShowMessageModal(
                            m_hWnd,
                            TR(L"Dossier refusé", L"Folder Refused"),
                            picked,
                            TR(L"Ce dossier contient Windows ou des programmes installés (ou c'est un lecteur entier). Choisissez un dossier personnel, par exemple Documents ou Téléchargements.",
                               L"This folder holds Windows or installed programs (or is a whole drive). Pick a personal folder such as Documents or Downloads."),
                            m_theme,
                            m_scale);
                        return;
                    }
                    m_customCleanerDir = picked;
                }
                psi->Release();
            }
            if (m_activeCleanerTool != CleanerTool::DuplicateFinder && m_activeCleanerTool != CleanerTool::LargeFiles) {
                m_activeCleanerTool = CleanerTool::DuplicateFinder;
            }
            StartCleanerScan();
        }
        pfd->Release();
    }
}

void MainWindow::ActionExecuteCleaner() {
    if (m_cleanerScanning.load()) return;
    SyncCleanerCheckStatesFromListView();

    // S-15: only the lines visible on screen are cleaned; checked items hidden by the
    // search filter are left alone.
    size_t checkedCount = 0;
    uint64_t checkedBytes = 0;
    std::vector<CleanerItem> toRun;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        toRun = m_cleanerItems;
        std::vector<bool> visible(toRun.size(), false);
        for (size_t idx : m_filteredCleanerIndices) {
            if (idx < visible.size()) visible[idx] = true;
        }
        for (size_t i = 0; i < toRun.size(); ++i) {
            toRun[i].checked = toRun[i].checked && visible[i];
            if (toRun[i].checked) {
                ++checkedCount;
                checkedBytes += toRun[i].sizeBytes;
            }
        }
    }

    if (checkedCount == 0) {
        WizardDialog::ShowMessageModal(
            m_hWnd,
            TR(L"Nettoyage Système", L"System Cleaner"),
            TR(L"Aucun élément coché", L"No items selected"),
            TR(L"Veuillez cocher au moins un élément dans la liste avant de lancer le nettoyage.",
               L"Please check at least one item in the list before starting cleanup."),
            m_theme,
            m_scale
        );
        return;
    }

    std::wstringstream ask;
    if (AppSettings::Instance().lang == AppLanguage::English) {
        ask << L"Do you confirm deleting " << checkedCount << L" selected item(s) to free approximately "
            << FormatBytes(checkedBytes) << L" of disk space?";
    } else {
        ask << L"Confirmez-vous la suppression de " << checkedCount << L" élément(s) sélectionné(s) pour libérer environ "
            << FormatBytes(checkedBytes) << L" d'espace disque ?";
    }
    if (!WizardDialog::ShowConfirmModal(
            m_hWnd,
            TR(L"Confirmer le nettoyage système", L"Confirm System Cleanup"),
            std::to_wstring(checkedCount) + TRS(L" élément(s) • ", L" item(s) • ") + FormatBytes(checkedBytes),
            ask.str(),
            TR(L"Nettoyer maintenant", L"Clean Now"),
            TR(L"Annuler", L"Cancel"),
            true,
            m_theme,
            m_scale)) {
        return;
    }

    HCURSOR hWait = ::LoadCursorW(nullptr, IDC_WAIT);
    HCURSOR hOld  = ::SetCursor(hWait);

    CleanerExecutionResult res = SystemCleaner::ExecuteCleanup(toRun);

    if (!res.recycleRefused.empty()) {
        // Security (S-08): the Recycle Bin refused some items; never destroy them without asking.
        ::SetCursor(hOld);
        std::wstringstream ask;
        ask << res.recycleRefused.size()
            << TR(L" élément(s) n'ont pas pu être envoyés à la Corbeille (trop volumineux, lecteur sans Corbeille ou refus).\n\nLes supprimer définitivement ? Cette action est irréversible.",
                  L" item(s) could not be sent to the Recycle Bin (too large, drive without Recycle Bin, or declined).\n\nDelete them permanently? This cannot be undone.");
        if (WizardDialog::ShowConfirmModal(
                m_hWnd,
                TR(L"Suppression définitive", L"Permanent Delete"),
                std::to_wstring(res.recycleRefused.size()) + TRS(L" élément(s)", L" item(s)"),
                ask.str(),
                TR(L"Supprimer définitivement", L"Delete Permanently"),
                TR(L"Conserver", L"Keep"),
                true,
                m_theme,
                m_scale)) {
            std::vector<CleanerItem> second = toRun;
            for (auto& c : second) c.checked = false;
            for (size_t i : res.recycleRefused) if (i < second.size()) second[i].checked = true;
            CleanerExecutionResult r2 = SystemCleaner::ExecuteCleanup(second, true);
            res.itemsCleaned += r2.itemsCleaned;
            res.bytesFreed   += r2.bytesFreed;
            res.errorsCount  += r2.errorsCount;
        }
    }

    ::SetCursor(hOld);

    std::wstringstream doneMsg;
    doneMsg << TR(L"Opération de nettoyage système terminée :\n\n", L"System cleanup completed:\n\n")
            << TR(L"\u2022 Éléments nettoyés : ", L"\u2022 Items cleaned: ") << res.itemsCleaned << L"\n"
            << TR(L"\u2022 Espace disque libéré : ", L"\u2022 Disk space freed: ") << FormatBytes(res.bytesFreed);
    if (res.errorsCount > 0) {
        doneMsg << TR(L"\n\u2022 Fichiers en cours d'utilisation ignorés : ", L"\n\u2022 Locked files in use skipped: ") << res.errorsCount;
    }
    WizardDialog::ShowMessageModal(
        m_hWnd,
        TR(L"Nettoyage Système terminé", L"System Cleanup Completed"),
        FormatBytes(res.bytesFreed) + TRS(L" libérés", L" freed"),
        doneMsg.str(),
        m_theme,
        m_scale
    );

    StartCleanerScan();
}

void MainWindow::ActionOpenCleanerItemFolder() {
    std::wstring path;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const CleanerItem* p = GetSelectedCleanerItem();
        if (!p || p->isRecycleBin) return;
        path = p->fullPath;
    }
    if (path.empty()) return;

    DWORD attr = ::GetFileAttributesW(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        ::ShellExecuteW(m_hWnd, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        std::wstring param = L"/select,\"" + path + L"\"";
        static const std::wstring explorerPath = SystemToolPath(L"explorer.exe", false);
        ::ShellExecuteW(m_hWnd, L"open", explorerPath.c_str(), param.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

void MainWindow::ApplySettingsAndRefresh(bool reloadApps, bool zoomChanged) {
    const auto& cfg = AppSettings::Instance();
    m_theme      = ThemePalette::FromSettings(cfg);
    m_zoomFactor = std::clamp(cfg.zoomPercent / 100.0f, 0.80f, 2.00f);

    if (m_hSearchEdit) {
        ::SendMessageW(m_hSearchEdit, EM_SETCUEBANNER, TRUE,
                       reinterpret_cast<LPARAM>(TR(L"Rechercher", L"Search")));
    }

    if (m_hListView) {
        DWORD exStyle = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_SUBITEMIMAGES | LVS_EX_HEADERDRAGDROP;
        if (cfg.showGridLines) exStyle |= LVS_EX_GRIDLINES;
        if (m_appMode == AppMode::SystemCleaner) exStyle |= LVS_EX_CHECKBOXES;
        ListView_SetExtendedListViewStyle(m_hListView, exStyle);
    }

    RebuildScaledResources(zoomChanged);
    ApplyTheme();

    if (reloadApps) {
        ReloadApplications();
    } else if (m_appMode == AppMode::Uninstaller) {
        if (!m_sizeJobRunning) m_statusEngineText = TR(L"Prêt", L"Ready");
        ApplyFilterAndSort();
    } else {
        StartCleanerScan();
    }
}

void MainWindow::ActionOpenOptions() {
    bool prevSysComps = AppSettings::Instance().showSystemComps;
    int  prevZoom     = AppSettings::Instance().zoomPercent;

    OptionsResult res = WizardDialog::ShowOptionsModal(m_hWnd, m_isAdmin, m_scale);
    if (!res.changed) return;

    if (res.relaunchAdminRequested && !m_isAdmin) {
        std::wstring exePath = GetSelfExePath();
        if (!exePath.empty()) {
            HINSTANCE hRes = ::ShellExecuteW(m_hWnd, L"runas", exePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(hRes) > 32) {
                ::DestroyWindow(m_hWnd);
                return;
            }
        }
    }

    if (res.clearCacheRequested) {
        m_engine.ClearSizeCache();
    }

    bool zoomChanged = (AppSettings::Instance().zoomPercent != prevZoom);
    bool reloadApps  = res.clearCacheRequested || zoomChanged || (AppSettings::Instance().showSystemComps != prevSysComps);
    ApplySettingsAndRefresh(reloadApps, zoomChanged);
}

void MainWindow::ActionUninstallSelected(bool useModify) {
    if (m_uninstallRunning) return;

    UninstallItem itemCopy;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) {
            WizardDialog::ShowMessageModal(
                m_hWnd,
                TR(L"Aucun programme sélectionné", L"No Program Selected"),
                TR(L"Désinstalleur", L"Uninstaller"),
                TR(L"Veuillez sélectionner un programme dans la liste avant de lancer cette action.",
                   L"Please select a program from the list before starting this action."),
                m_theme,
                m_scale
            );
            return;
        }
        itemCopy = *p;
    }

    if (!useModify && AppSettings::Instance().confirmUninstall) {
        std::wstring sub = (itemCopy.publisher.empty() ? TRS(L"Application installée", L"Installed Application") : itemCopy.publisher);
        if (itemCopy.sizeBytes > 0) {
            sub += L" • " + FormatBytes(itemCopy.sizeBytes);
        }
        std::wstring confirmMsg = (AppSettings::Instance().lang == AppLanguage::English)
            ? (L"Are you sure you want to completely uninstall \"" + itemCopy.displayName +
               L"\" and all of its components, then scan for leftover traces (files, folders and registry)?")
            : (L"Voulez-vous vraiment désinstaller complètement « " + itemCopy.displayName +
               L" » et tous ses composants, puis analyser les traces résiduelles (fichiers, dossiers et registre) ?");

        if (!WizardDialog::ShowConfirmModal(
                m_hWnd,
                TRS(L"Désinstaller ", L"Uninstall ") + itemCopy.displayName,
                sub,
                confirmMsg,
                TR(L"Désinstaller & Nettoyer", L"Uninstall & Clean"),
                TR(L"Annuler", L"Cancel"),
                false,
                m_theme,
                m_scale)) {
            return;
        }
    }

    if (!itemCopy.installLocation.empty()) {
        auto running = UninstallProcess::GetRunningProcessesInFolder(itemCopy.installLocation);
        if (!running.empty()) {
            std::wstringstream ss;
            if (AppSettings::Instance().lang == AppLanguage::English) {
                ss << running.size() << L" process(es) belonging to \"" << itemCopy.displayName
                   << L"\" are currently running:\n";
            } else {
                ss << running.size() << L" processus appartenant à « " << itemCopy.displayName
                   << L" » est/sont actuellement en cours d'exécution :\n";
            }
            for (const auto& rp : running) {
                ss << L"\u2022 " << rp.exeName << L" (PID " << rp.pid << L")\n";
            }
            ss << TR(L"\nVoulez-vous fermer ces processus et poursuivre la désinstallation ?",
                     L"\nDo you want to terminate these processes and continue uninstalling?");
            if (!WizardDialog::ShowConfirmModal(
                    m_hWnd,
                    TR(L"Processus actifs détectés", L"Running Processes Detected"),
                    itemCopy.displayName,
                    ss.str(),
                    TR(L"Fermer & Continuer", L"Terminate & Continue"),
                    TR(L"Annuler", L"Cancel"),
                    true,
                    m_theme,
                    m_scale)) {
                return;
            }
            for (const auto& rp : running) {
                UninstallProcess::TerminateProcessIfSame(rp);
            }
        }
    }

    m_uninstallRunning = true;
    m_statusEngineText = TRS(L"Désinstallation de « ", L"Uninstalling \"") + itemCopy.displayName + TRS(L" » en cours...", L"\"...");
    ::InvalidateRect(m_hWnd, nullptr, FALSE);

    std::atomic<bool> cancelFlag{false};
    std::wstring errText;
    bool ok = UninstallProcess::ExecuteAndWaitForChildren(itemCopy, useModify, cancelFlag, errText);
    m_uninstallRunning = false;

    if (!ok) {
        std::wstring prompt = errText + TRS(
            L"\n\nVoulez-vous lancer l'Assistant de Suppression Forcée (analyse profonde des fichiers et du registre) ?",
            L"\n\nDo you want to launch the Force Removal Wizard (deep scan of files and registry)?");
        if (WizardDialog::ShowConfirmModal(
                m_hWnd,
                TR(L"Échec du désinstalleur standard", L"Standard Uninstaller Failed"),
                itemCopy.displayName,
                prompt,
                TR(L"Suppression forcée", L"Force Removal"),
                TR(L"Annuler", L"Cancel"),
                true,
                m_theme,
                m_scale)) {
            WizardDialog::ShowModal(m_hWnd, itemCopy, true, m_theme, m_scale);
        }
    } else if (!useModify && UninstallerEngine::IsStillRegistered(itemCopy)) {
        // The vendor uninstaller exited but the program is still registered (cancelled or failed):
        // do not pre-select the files of a program that is still installed.
        std::wstring prompt = TRS(
            L"Le programme est toujours enregistré : la désinstallation a probablement été annulée ou a échoué.\n\n"
            L"Voulez-vous quand même ouvrir l'Assistant de Suppression Forcée ?",
            L"The program is still registered: the uninstall was probably cancelled or failed.\n\n"
            L"Do you still want to open the Force Removal Wizard?");
        if (WizardDialog::ShowConfirmModal(
                m_hWnd,
                TR(L"Désinstallation non terminée", L"Uninstall Not Completed"),
                itemCopy.displayName,
                prompt,
                TR(L"Suppression forcée", L"Force Removal"),
                TR(L"Fermer", L"Close"),
                true,
                m_theme,
                m_scale)) {
            WizardDialog::ShowModal(m_hWnd, itemCopy, true, m_theme, m_scale);
        }
    } else if (!useModify && AppSettings::Instance().autoScanLeftovers) {
        WizardDialog::ShowModal(m_hWnd, itemCopy, false, m_theme, m_scale);
    }

    ReloadApplications();
}

void MainWindow::ActionForceRemoveSelected() {
    UninstallItem itemCopy;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) {
            WizardDialog::ShowMessageModal(
                m_hWnd,
                TR(L"Aucun programme sélectionné", L"No Program Selected"),
                TR(L"Suppression forcée", L"Force Removal"),
                TR(L"Veuillez sélectionner un programme dans la liste à analyser.",
                   L"Please select a program from the list to scan."),
                m_theme,
                m_scale
            );
            return;
        }
        itemCopy = *p;
    }

    if (WizardDialog::ShowModal(m_hWnd, itemCopy, true, m_theme, m_scale)) {
        ReloadApplications();
    }
}

void MainWindow::ActionRemoveEntryOnly() {
    UninstallItem itemCopy;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) return;
        itemCopy = *p;
    }

    if (itemCopy.category == AppCategory::StoreApp) {
        // A Store app's "entry" is its AppModel repository key: deleting it would corrupt the package state.
        WizardDialog::ShowMessageModal(
            m_hWnd,
            TR(L"Action indisponible", L"Action Unavailable"),
            itemCopy.displayName,
            TR(L"Les applications du Microsoft Store n'ont pas d'entrée de désinstallation à retirer. Utilisez « Désinstaller ».",
               L"Microsoft Store apps have no uninstall entry to remove. Use \"Uninstall\" instead."),
            m_theme,
            m_scale);
        return;
    }

    std::wstring msg = (AppSettings::Instance().lang == AppLanguage::English)
        ? (L"Do you want to remove only the registry entry for \"" + itemCopy.displayName +
           L"\" without deleting its files on disk?\n\nKey: " + GetRootKeyShortName(itemCopy.regRoot) + L"\\" + itemCopy.regSubKey)
        : (L"Voulez-vous retirer uniquement l'entrée de registre de « " + itemCopy.displayName +
           L" » sans supprimer ses fichiers sur le disque ?\n\nClé : " + GetRootKeyShortName(itemCopy.regRoot) + L"\\" + itemCopy.regSubKey);
    if (WizardDialog::ShowConfirmModal(
            m_hWnd,
            TR(L"Retirer l'entrée de la liste", L"Remove Entry from List"),
            itemCopy.displayName,
            msg,
            TR(L"Retirer l'entrée", L"Remove Entry"),
            TR(L"Annuler", L"Cancel"),
            true,
            m_theme,
            m_scale)) {
        std::wstring err;
        if (UninstallerEngine::RemoveUninstallRegistryEntry(itemCopy, err)) {
            ReloadApplications();
        } else {
            WizardDialog::ShowMessageModal(m_hWnd, TR(L"Erreur de suppression", L"Removal Error"), itemCopy.displayName, err, m_theme, m_scale);
        }
    }
}

void MainWindow::ActionOpenInstallFolder() {
    if (m_appMode == AppMode::SystemCleaner) {
        ActionOpenCleanerItemFolder();
        return;
    }
    std::wstring loc;
    std::wstring name;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) return;
        loc  = p->installLocation;
        name = p->displayName;
    }
    if (loc.empty()) {
        WizardDialog::ShowMessageModal(
            m_hWnd,
            TR(L"Emplacement non défini", L"Location Not Defined"),
            name,
            TR(L"Le dossier d'installation n'est pas renseigné dans le registre pour ce programme.",
               L"The installation folder is not specified in the registry for this program."),
            m_theme,
            m_scale
        );
        return;
    }
    ::ShellExecuteW(m_hWnd, L"explore", loc.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MainWindow::ActionOpenRegistryKey() {
    HKEY root = nullptr;
    std::wstring subKey;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) return;
        root   = p->regRoot;
        subKey = p->regSubKey;
    }
    if (!subKey.empty()) {
        UninstallerEngine::OpenRegistryKeyInRegEdit(root, subKey);
    }
}

void MainWindow::ActionGoogleSearch() {
    std::wstring query;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) return;
        query = p->displayName;
    }
    if (query.empty()) return;

    // Encodage URL (UTF-8, pourcentage) : espaces, &, #, +, accents... sinon la requête est tronquée.
    std::string utf8;
    int len = ::WideCharToMultiByte(CP_UTF8, 0, query.c_str(), static_cast<int>(query.size()), nullptr, 0, nullptr, nullptr);
    if (len > 0) {
        utf8.resize(static_cast<size_t>(len));
        ::WideCharToMultiByte(CP_UTF8, 0, query.c_str(), static_cast<int>(query.size()), utf8.data(), len, nullptr, nullptr);
    }
    std::wstring encoded;
    static const wchar_t* hex = L"0123456789ABCDEF";
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            encoded += static_cast<wchar_t>(c);
        } else if (c == ' ') {
            encoded += L'+';
        } else {
            encoded += L'%';
            encoded += hex[c >> 4];
            encoded += hex[c & 0x0F];
        }
    }
    std::wstring url = L"https://www.google.com/search?q=" + encoded;
    ::ShellExecuteW(m_hWnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MainWindow::ActionExportHtml() {
    wchar_t fileBuf[MAX_PATH] = L"TNUninstaller_Applications.html";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = m_hWnd;
    ofn.lpstrFilter = TR(L"Rapport HTML (*.html)\0*.html\0Tous les fichiers (*.*)\0*.*\0",
                         L"HTML Report (*.html)\0*.html\0All Files (*.*)\0*.*\0");
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"html";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (::GetSaveFileNameW(&ofn)) {
        std::vector<UninstallItem> toExport;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (size_t idx : m_filteredIndices) {
                if (idx < m_allItems.size()) toExport.push_back(m_allItems[idx]);
            }
        }
        // The file is opened right after export: force an HTML extension so it can never run as .bat/.cmd/.js...
        std::wstring outPath = fileBuf;
        std::wstring lowOut = ToLower(outPath);
        auto endsWith = [&](const wchar_t* ext) {
            size_t n = wcslen(ext);
            return lowOut.size() >= n && lowOut.compare(lowOut.size() - n, n, ext) == 0;
        };
        if (!endsWith(L".html") && !endsWith(L".htm")) {
            outPath += L".html";
            // The dialog only asked about the name typed by the user: ask again for the renamed file
            if (::GetFileAttributesW(outPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                std::wstring msg = outPath + TR(L"\n\nCe fichier existe déjà. Voulez-vous le remplacer ?",
                                                L"\n\nThis file already exists. Do you want to replace it?");
                if (::MessageBoxW(m_hWnd, msg.c_str(), L"TNUninstall", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
            }
        }
        if (UninstallerEngine::ExportToHtml(outPath, toExport)) {
            ::ShellExecuteW(m_hWnd, L"open", outPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }
}

void MainWindow::ActionCopySelectedInfo() {
    std::wstringstream ss;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        const UninstallItem* p = GetSelectedItem();
        if (!p) return;
        ss << TR(L"Nom : ",       L"Name: ")      << p->displayName << L"\r\n"
           << TR(L"Éditeur : ",   L"Publisher: ") << p->publisher << L"\r\n"
           << TR(L"Version : ",   L"Version: ")   << p->displayVersion << L"\r\n"
           << TR(L"Taille : ",    L"Size: ")      << FormatBytes(p->sizeBytes) << L"\r\n"
           << TR(L"Installé le : ",L"Installed: ")<< p->installDateIso << L"\r\n"
           << TR(L"Dossier : ",   L"Folder: ")    << p->installLocation << L"\r\n"
           << TR(L"Registre : ",  L"Registry: ")  << GetRootKeyShortName(p->regRoot) << L"\\" << p->regSubKey << L"\r\n"
           << L"UninstallString : " << p->uninstallString << L"\r\n";
    }
    std::wstring text = ss.str();
    if (::OpenClipboard(m_hWnd)) {
        ::EmptyClipboard();
        size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* ptr = ::GlobalLock(hMem);
            if (ptr) {
                memcpy(ptr, text.c_str(), bytes);
                ::GlobalUnlock(hMem);
                ::SetClipboardData(CF_UNICODETEXT, hMem);
            }
        }
        ::CloseClipboard();
    }
}

void MainWindow::OnCommand(int cmdId) {
    switch (cmdId) {
    // Mode & UI Scale
    case IDM_MODE_UNINSTALLER:
        SwitchAppMode(AppMode::Uninstaller);
        break;
    case IDM_MODE_CLEANER:
        SwitchAppMode(AppMode::SystemCleaner);
        break;
    case IDM_OPEN_OPTIONS:
        ActionOpenOptions();
        break;
    case IDM_ZOOM_OUT:
        if (m_zoomFactor > 0.85f) {
            m_zoomFactor = std::max(0.80f, m_zoomFactor - 0.15f);
            AppSettings::Instance().zoomPercent = static_cast<int>(std::round(m_zoomFactor * 100.0f));
            AppSettings::Instance().Save();
            RebuildScaledResources(true);
            if (m_appMode == AppMode::Uninstaller) ReloadApplications();
            else PopulateCleanerListView();
        }
        break;
    case IDM_ZOOM_RESET:
        m_zoomFactor = 1.20f;
        AppSettings::Instance().zoomPercent = 120;
        AppSettings::Instance().Save();
        RebuildScaledResources(true);
        if (m_appMode == AppMode::Uninstaller) ReloadApplications();
        else PopulateCleanerListView();
        break;
    case IDM_ZOOM_IN:
        if (m_zoomFactor < 2.0f) {
            m_zoomFactor = std::min(2.0f, m_zoomFactor + 0.15f);
            AppSettings::Instance().zoomPercent = static_cast<int>(std::round(m_zoomFactor * 100.0f));
            AppSettings::Instance().Save();
            RebuildScaledResources(true);
            if (m_appMode == AppMode::Uninstaller) ReloadApplications();
            else PopulateCleanerListView();
        }
        break;

    // Uninstaller commands
    case IDM_VIEW_DESKTOP:
        m_activeCategory = AppCategory::DesktopApp;
        m_onlyOrphans = false;
        ApplyFilterAndSort();
        break;
    case IDM_VIEW_STORE:
        m_activeCategory = AppCategory::StoreApp;
        m_onlyOrphans = false;
        ApplyFilterAndSort();
        break;
    case IDM_VIEW_ORPHANS:
        m_activeCategory = AppCategory::DesktopApp;
        m_onlyOrphans = !m_onlyOrphans;
        ApplyFilterAndSort();
        break;
    case IDM_VIEW_REFRESH:
        ReloadApplications();
        break;
    case IDM_VIEW_THEME:
        AppSettings::Instance().darkTheme = !m_theme.isDark;
        AppSettings::Instance().Save();
        m_theme = ThemePalette::FromSettings(AppSettings::Instance());
        ApplyTheme();
        break;
    case IDM_ACT_UNINSTALL:
        ActionUninstallSelected(false);
        break;
    case IDM_ACT_MODIFY:
        ActionUninstallSelected(true);
        break;
    case IDM_ACT_FORCE_REMOVE:
        ActionForceRemoveSelected();
        break;
    case IDM_ACT_REMOVE_ENTRY:
        ActionRemoveEntryOnly();
        break;
    case IDM_EXP_INSTALL_DIR:
        ActionOpenInstallFolder();
        break;
    case IDM_EXP_REG_KEY:
        ActionOpenRegistryKey();
        break;
    case IDM_EXP_GOOGLE:
        ActionGoogleSearch();
        break;
    case IDM_EXP_EXPORT_HTML:
        ActionExportHtml();
        break;
    case IDM_EXP_COPY_INFO:
        ActionCopySelectedInfo();
        break;

    // System Cleaner commands
    case IDM_CLEAN_DISK:
        m_activeCleanerTool = CleanerTool::DiskCleanup;
        StartCleanerScan();
        break;
    case IDM_CLEAN_DUPLICATES:
        m_activeCleanerTool = CleanerTool::DuplicateFinder;
        StartCleanerScan();
        break;
    case IDM_CLEAN_LARGE_FILES:
        m_activeCleanerTool = CleanerTool::LargeFiles;
        StartCleanerScan();
        break;
    case IDM_CLEAN_BROKEN:
        m_activeCleanerTool = CleanerTool::BrokenItems;
        StartCleanerScan();
        break;
    case IDM_CLEAN_SCAN:
        StartCleanerScan();
        break;
    case IDM_CLEAN_PICK_DIR:
        ActionPickCleanerFolder();
        break;
    case IDM_CLEAN_SEL_ALL:
    case IDM_CLEAN_SEL_NONE: {
        BOOL chk = (cmdId == IDM_CLEAN_SEL_ALL) ? TRUE : FALSE;
        int cnt = ListView_GetItemCount(m_hListView);
        for (int i = 0; i < cnt; ++i) {
            ListView_SetCheckState(m_hListView, i, chk);
        }
        SyncCleanerCheckStatesFromListView();
        ::InvalidateRect(m_hWnd, nullptr, FALSE);
        break;
    }
    case IDM_CLEAN_EXECUTE:
        ActionExecuteCleaner();
        break;
    case IDM_CLEAN_OPEN_DIR:
        ActionOpenCleanerItemFolder();
        break;
    }
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateChildControls();
        ::SetTimer(m_hWnd, kBannerTimerId, 50, nullptr);
        return 0;

    case WM_DPICHANGED: {
        auto* prcNew = reinterpret_cast<RECT*>(lParam);
        if (prcNew) {
            ::SetWindowPos(m_hWnd, nullptr, prcNew->left, prcNew->top,
                           prcNew->right - prcNew->left, prcNew->bottom - prcNew->top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        RebuildScaledResources(true);
        return 0;
    }

    case WM_SIZE:
        UpdateLayout();
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = S(980);
        mmi->ptMinTrackSize.y = S(560);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = ::BeginPaint(m_hWnd, &ps);
        OnPaint(hdc);
        ::EndPaint(m_hWnd, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC hdcEdit = reinterpret_cast<HDC>(wParam);
        ::SetTextColor(hdcEdit, m_theme.text);
        ::SetBkColor(hdcEdit, m_theme.panel);
        return reinterpret_cast<LRESULT>(m_hSearchBrush);
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int newSide = -1;
        for (size_t i = 0; i < m_ribbonButtons.size(); ++i) {
            if (::PtInRect(&m_ribbonButtons[i].bounds, pt)) { newSide = (int)i; break; }
        }
        int newBanner = -1;
        for (size_t i = 0; i < m_bannerButtons.size(); ++i) {
            if (::PtInRect(&m_bannerButtons[i].bounds, pt)) { newBanner = (int)i; break; }
        }
        int newTop = HitTopbar(pt);
        if (newSide != m_hoveredRibbonIdx || newBanner != m_hoveredBannerIdx || newTop != m_hoverTopId) {
            m_hoveredRibbonIdx = newSide;
            m_hoveredBannerIdx = newBanner;
            m_hoverTopId       = newTop;
            ::InvalidateRect(m_hWnd, nullptr, FALSE);
            if (newSide >= 0 || newBanner >= 0 || newTop != TOP_NONE) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hWnd, 0 };
                ::TrackMouseEvent(&tme);
            }
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (m_hoveredRibbonIdx >= 0 || m_hoveredBannerIdx >= 0 || m_hoverTopId != TOP_NONE) {
            m_hoveredRibbonIdx = -1;
            m_hoveredBannerIdx = -1;
            m_hoverTopId       = TOP_NONE;
            ::InvalidateRect(m_hWnd, nullptr, FALSE);
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && reinterpret_cast<HWND>(wParam) == m_hWnd &&
            (m_hoveredRibbonIdx >= 0 || m_hoveredBannerIdx >= 0 || m_hoverTopId != TOP_NONE)) {
            ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;

    case WM_TIMER:
        if (wParam == kBannerTimerId) {
            bool busy = IsBusy();
            if (busy || m_wasBusy) {
                if (busy) ++m_progressPhase;
                RECT rcBanner = { 0, TopbarH(), 1 << 15, HeaderH() };
                ::InvalidateRect(m_hWnd, &rcBanner, FALSE);
            }
            m_wasBusy = busy;
            return 0;
        }
        break;

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        switch (HitTopbar(pt)) {
            case TOP_TAB_UNINST:  OnCommand(IDM_MODE_UNINSTALLER); return 0;
            case TOP_TAB_CLEANER: OnCommand(IDM_MODE_CLEANER);     return 0;
            case TOP_ZOOM_OUT:    OnCommand(IDM_ZOOM_OUT);         return 0;
            case TOP_ZOOM_RESET:  OnCommand(IDM_ZOOM_RESET);       return 0;
            case TOP_ZOOM_IN:     OnCommand(IDM_ZOOM_IN);          return 0;
            case TOP_THEME:       OnCommand(IDM_VIEW_THEME);       return 0;
            case TOP_OPTIONS:     OnCommand(IDM_OPEN_OPTIONS);     return 0;
            case TOP_PRIMARY:
                OnCommand(m_appMode == AppMode::Uninstaller ? IDM_ACT_UNINSTALL : IDM_CLEAN_EXECUTE);
                return 0;
            default: break;
        }

        for (const auto& btn : m_bannerButtons) {
            if (::PtInRect(&btn.bounds, pt)) {
                OnCommand(btn.cmdId);
                return 0;
            }
        }
        for (const auto& btn : m_ribbonButtons) {
            if (::PtInRect(&btn.bounds, pt)) {
                OnCommand(btn.cmdId);
                return 0;
            }
        }

        if (RightDockW() > 0) {
            if (m_appMode == AppMode::Uninstaller) {
                if (::PtInRect(&m_rcDockBtn1, pt)) { OnCommand(IDM_ACT_UNINSTALL);    return 0; }
                if (::PtInRect(&m_rcDockBtn2, pt)) { OnCommand(IDM_ACT_FORCE_REMOVE); return 0; }
                if (::PtInRect(&m_rcDockBtn3, pt)) { OnCommand(IDM_EXP_INSTALL_DIR);  return 0; }
                if (::PtInRect(&m_rcDockBtn4, pt)) { OnCommand(IDM_EXP_REG_KEY);      return 0; }
            } else {
                if (::PtInRect(&m_rcDockBtn1, pt)) { OnCommand(IDM_CLEAN_EXECUTE);    return 0; }
                if (::PtInRect(&m_rcDockBtn2, pt)) { OnCommand(IDM_CLEAN_SCAN);       return 0; }
                if (::PtInRect(&m_rcDockBtn3, pt)) { ActionOpenCleanerItemFolder();   return 0; }
                if (::PtInRect(&m_rcDockBtn4, pt)) { OnCommand(IDM_CLEAN_PICK_DIR);   return 0; }
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);
        if (id == IDC_SEARCH_EDIT && code == EN_CHANGE) {
            wchar_t buf[256] = {};
            ::GetWindowTextW(m_hSearchEdit, buf, 256);
            m_searchQuery = buf;
            ApplyFilterAndSort();
            return 0;
        }
        OnCommand(id);
        return 0;
    }

    case WM_NOTIFY: {
        auto* nmhdr = reinterpret_cast<LPNMHDR>(lParam);
        if (nmhdr->idFrom == IDC_APP_LISTVIEW) {
            if (nmhdr->code == NM_CUSTOMDRAW) {
                return OnListViewCustomDraw(reinterpret_cast<LPNMLVCUSTOMDRAW>(lParam));
            }
            if (nmhdr->code == LVN_ITEMCHANGED) {
                auto* nmlv = reinterpret_cast<LPNMLISTVIEW>(lParam);
                if (m_appMode == AppMode::SystemCleaner && !m_populatingCleaner) {
                    SyncCleanerCheckStatesFromListView();
                    ::InvalidateRect(m_hWnd, nullptr, FALSE);   // refresh recoverable-space summary
                }
                if ((nmlv->uChanged & LVIF_STATE) != 0) {
                    m_selectedFilteredIdx = nmlv->iItem;
                    if (RightDockW() > 0) {
                        RECT rc = {};
                        ::GetClientRect(m_hWnd, &rc);
                        RECT rcDock = { rc.right - RightDockW(), HeaderH(), rc.right, rc.bottom };
                        ::InvalidateRect(m_hWnd, &rcDock, FALSE);
                    }
                }
                return 0;
            }
            if (nmhdr->code == LVN_COLUMNCLICK && m_appMode == AppMode::Uninstaller) {
                auto* nmlv = reinterpret_cast<LPNMLISTVIEW>(lParam);
                if (m_sortColumn == nmlv->iSubItem) {
                    m_sortAscending = !m_sortAscending;
                } else {
                    m_sortColumn = nmlv->iSubItem;
                    m_sortAscending = (m_sortColumn != 3 && m_sortColumn != 4);
                }
                ApplyFilterAndSort();
                return 0;
            }
            if (nmhdr->code == NM_DBLCLK) {
                if (m_appMode == AppMode::Uninstaller) OnCommand(IDM_ACT_UNINSTALL);
                else ActionOpenCleanerItemFolder();
                return 0;
            }
            if (nmhdr->code == NM_RCLICK) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                ShowListContextMenu(pt);
                return 0;
            }
        }
        break;
    }

    case WM_APP_ICON_READY: {
        size_t allIdx = static_cast<size_t>(wParam);
        HICON hSmall  = reinterpret_cast<HICON>(lParam);
        int newIconIdx = -1;
        if (hSmall && m_hImageList) {
            newIconIdx = ::ImageList_AddIcon(m_hImageList, hSmall);
            ::DestroyIcon(hSmall);
        }
        if (newIconIdx >= 0) {
            {
                std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
                if (allIdx < m_allItems.size()) {
                    m_allItems[allIdx].iconIndex = newIconIdx;
                }
            }
            if (m_appMode == AppMode::Uninstaller) {
                for (size_t row = 0; row < m_filteredIndices.size(); ++row) {
                    if (m_filteredIndices[row] == allIdx) {
                        LVITEMW lvi = {};
                        lvi.mask   = LVIF_IMAGE;
                        lvi.iItem  = static_cast<int>(row);
                        lvi.iImage = newIconIdx;
                        ListView_SetItem(m_hListView, &lvi);
                        ListView_RedrawItems(m_hListView, (int)row, (int)row);
                        break;
                    }
                }
            }
        }
        return 0;
    }

    case WM_APP_SIZE_READY: {
        if (lParam == 1) {
            m_sizeJobRunning = false;
            if (m_appMode == AppMode::Uninstaller) {
                m_statusEngineText = TR(L"Prêt", L"Ready");
            }
            ::InvalidateRect(m_hWnd, nullptr, FALSE);
            return 0;
        }
        size_t allIdx = static_cast<size_t>(wParam);
        std::wstring szStr;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            if (allIdx < m_allItems.size()) {
                szStr = FormatBytes(m_allItems[allIdx].sizeBytes);
            }
        }
        if (!szStr.empty() && m_appMode == AppMode::Uninstaller) {
            for (size_t row = 0; row < m_filteredIndices.size(); ++row) {
                if (m_filteredIndices[row] == allIdx) {
                    ListView_SetItemText(m_hListView, (int)row, 3, const_cast<LPWSTR>(szStr.c_str()));
                    break;
                }
            }
            ::InvalidateRect(m_hWnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_APP_CLEANER_DONE: {
        m_statusEngineText = TR(L"Analyse terminée \u2014 Prêt", L"Scan complete \u2014 Ready");
        if (m_appMode == AppMode::SystemCleaner) {
            ApplyCleanerFilter();
        }
        ::InvalidateRect(m_hWnd, nullptr, FALSE);
        return 0;
    }

    case WM_DESTROY:
        ::KillTimer(m_hWnd, kBannerTimerId);
        m_cancelCleanerScan.store(true);
        if (m_cleanerThread.joinable()) m_cleanerThread.join();
        m_engine.StopBackgroundJobs();
        ::PostQuitMessage(0);
        return 0;
    }

    return ::DefWindowProcW(m_hWnd, msg, wParam, lParam);
}

} // namespace TN
