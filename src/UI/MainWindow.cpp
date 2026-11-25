#include "MainWindow.h"
#include "WizardDialog.h"
#include "../Engine/UninstallProcess.h"
#include "../Resource.h"
#include <windowsx.h>
#include <commdlg.h>

namespace TN {

namespace {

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
    : m_theme(ThemePalette::Light())
    , m_isAdmin(CheckIsCurrentProcessAdmin()) {
    AppSettings::Instance().Load();
    m_theme      = AppSettings::Instance().darkTheme ? ThemePalette::Dark() : ThemePalette::Light();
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

    m_hFontRegular = ::CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m_hFontBold = ::CreateFontW(-S(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m_hFontTitle = ::CreateFontW(-S(16), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m_hFontSmall = ::CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    m_hFontMono = ::CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, L"Consolas");

    if (m_hSearchBrush) ::DeleteObject(m_hSearchBrush);
    m_hSearchBrush = ::CreateSolidBrush(m_theme.panelAlt);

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

    if (m_appMode == AppMode::Uninstaller) {
        std::wstring grpView = TRS(L"AFFICHAGE",            L"VIEW");
        std::wstring grpAct  = TRS(L"DÉSINSTALLATION",      L"UNINSTALL");
        std::wstring grpExp  = TRS(L"EXPLORATION & OUTILS", L"EXPLORE & TOOLS");

        m_ribbonButtons = {
            { IDM_VIEW_DESKTOP,     TRS(L"Programmes Bureau", L"Desktop Apps"),  grpView, {}, true,  false, false, false },
            { IDM_VIEW_STORE,       TRS(L"Windows Store",     L"Windows Store"), grpView, {}, true,  false, false, false },
            { IDM_VIEW_ORPHANS,     TRS(L"Orphelins",         L"Orphaned"),      grpView, {}, true,  false, false, false },
            { IDM_VIEW_REFRESH,     TRS(L"Actualiser",        L"Refresh"),       grpView, {}, false, false, false, false },

            { IDM_ACT_UNINSTALL,    TRS(L"Désinstaller",      L"Uninstall"),     grpAct,  {}, false, false, false, true  },
            { IDM_ACT_FORCE_REMOVE, TRS(L"Suppression forcée",L"Force Remove"),  grpAct,  {}, false, false, true,  false },
            { IDM_ACT_MODIFY,       TRS(L"Modifier",          L"Modify"),        grpAct,  {}, false, false, false, false },
            { IDM_ACT_REMOVE_ENTRY, TRS(L"Suppr. l'entrée",   L"Remove Entry"),  grpAct,  {}, false, false, false, false },

            { IDM_EXP_INSTALL_DIR,  TRS(L"Dossier d'install.",L"Install Folder"),grpExp,  {}, false, false, false, false },
            { IDM_EXP_REG_KEY,      TRS(L"Clé de Registre",   L"Registry Key"),  grpExp,  {}, false, false, false, false },
            { IDM_EXP_GOOGLE,       TRS(L"Recherche Web",     L"Web Search"),    grpExp,  {}, false, false, false, false },
            { IDM_EXP_EXPORT_HTML,  TRS(L"Exporter HTML",     L"Export HTML"),   grpExp,  {}, false, false, false, false }
        };
    } else {
        std::wstring grpTools = TRS(L"OUTILS DE NETTOYAGE",   L"CLEANUP TOOLS");
        std::wstring grpScan  = TRS(L"ANALYSE & CIBLE",       L"SCAN & TARGET");
        std::wstring grpExec  = TRS(L"SÉLECTION & EXÉCUTION", L"SELECT & CLEAN");

        m_ribbonButtons = {
            { IDM_CLEAN_DISK,        TRS(L"Nettoyage Disques",  L"Disk Cleanup"),     grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_DUPLICATES,  TRS(L"Recherche Doublons", L"Duplicate Finder"), grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_LARGE_FILES, TRS(L"Fichiers Volumineux",L"Large Files"),      grpTools, {}, true,  false, false, false },
            { IDM_CLEAN_BROKEN,      TRS(L"Raccourcis & Vides", L"Broken & Empty"),   grpTools, {}, true,  false, false, false },

            { IDM_CLEAN_SCAN,        TRS(L"Relancer l'analyse", L"Rescan Now"),       grpScan,  {}, false, false, false, true  },
            { IDM_CLEAN_PICK_DIR,    TRS(L"Choisir dossier...", L"Select Folder..."), grpScan,  {}, false, false, false, false },

            { IDM_CLEAN_SEL_ALL,     TRS(L"Tout cocher",        L"Select All"),       grpExec,  {}, false, false, false, false },
            { IDM_CLEAN_SEL_NONE,    TRS(L"Tout décocher",      L"Unselect All"),     grpExec,  {}, false, false, false, false },
            { IDM_CLEAN_EXECUTE,     TRS(L"Nettoyer sélection", L"Clean Selected"),   grpExec,  {}, false, false, true,  false }
        };
    }

    int x = S(12);
    int topY = TopbarH() + S(6);
    int botY = TopbarH() + S(49);
    std::wstring prevGroup;

    for (size_t i = 0; i < m_ribbonButtons.size(); ++i) {
        if (!prevGroup.empty() && m_ribbonButtons[i].groupName != prevGroup) {
            x += S(18);
        }
        prevGroup = m_ribbonButtons[i].groupName;
        int w = S(108);
        if (m_ribbonButtons[i].label.size() >= 16) w = S(124);
        m_ribbonButtons[i].bounds = { x, topY, x + w, botY };
        x += w + S(4);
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
    ::SendMessageW(m_hSearchEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(TR(L"Rechercher (Ctrl+F)...", L"Search (Ctrl+F)...")));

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
    m_hSearchBrush = ::CreateSolidBrush(m_theme.panelAlt);

    if (m_hListView) {
        ListView_SetBkColor(m_hListView, m_theme.panel);
        ListView_SetTextBkColor(m_hListView, m_theme.panel);
        ListView_SetTextColor(m_hListView, m_theme.text);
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
    int btnPadY = S(8);
    int btnBottom = topH - S(8);

    // Top-level Mode Tabs in Topbar (right after title)
    int tabStartX = S(172);
    int tab1W     = S(148);
    int tab2W     = S(162);
    m_rcTabUninstaller = { tabStartX, btnPadY, tabStartX + tab1W, btnBottom };
    m_rcTabCleaner     = { tabStartX + tab1W + S(6), btnPadY, tabStartX + tab1W + S(6) + tab2W, btnBottom };

    // Right side of Topbar: Options button + Theme button + Zoom controls (A- / % / A+) + Search Box
    int rightCursor = w - S(12);
    int optW = S(98);
    m_rcOptionsBtn = { rightCursor - optW, btnPadY, rightCursor, btnBottom };
    rightCursor -= (optW + S(6));

    int themeW = S(116);
    m_rcThemeBtn = { rightCursor - themeW, btnPadY, rightCursor, btnBottom };
    rightCursor -= (themeW + S(8));

    int zoomBtnW = S(28);
    int zoomLblW = S(48);
    m_rcZoomInBtn    = { rightCursor - zoomBtnW, btnPadY, rightCursor, btnBottom };
    rightCursor -= (zoomBtnW + S(2));
    m_rcZoomResetBtn = { rightCursor - zoomLblW, btnPadY, rightCursor, btnBottom };
    rightCursor -= (zoomLblW + S(2));
    m_rcZoomOutBtn   = { rightCursor - zoomBtnW, btnPadY, rightCursor, btnBottom };
    rightCursor -= (zoomBtnW + S(10));

    int searchW = S(245);
    int searchX = rightCursor - searchW;
    if (searchX < m_rcTabCleaner.right + S(12)) {
        searchX = m_rcTabCleaner.right + S(12);
        searchW = std::max(S(110), rightCursor - searchX);
    }

    if (m_hSearchEdit) {
        int editH = S(20);
        int editY = (topH - editH) / 2 + S(1);
        ::MoveWindow(m_hSearchEdit, searchX + S(28), editY, std::max(S(60), searchW - S(36)), editH, TRUE);
    }

    int dockW = RightDockW();
    int listW = (dockW > 0) ? (w - dockW - 1) : w;
    int listH = h - HeaderH() - StatusBarH();
    if (listW < S(200)) listW = S(200);
    if (listH < S(100)) listH = S(100);

    if (m_hListView) {
        ::MoveWindow(m_hListView, 0, HeaderH(), listW, listH, TRUE);
    }

    ::InvalidateRect(m_hWnd, nullptr, FALSE);
}

void MainWindow::SwitchAppMode(AppMode newMode) {
    if (m_appMode == newMode) return;
    m_appMode = newMode;

    RebuildRibbonForMode();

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

    if (m_appMode == AppMode::Uninstaller) {
        const wchar_t* baseTitles[6] = {
            TR(L"Nom du programme", L"Program Name"),
            TR(L"Éditeur",          L"Publisher"),
            TR(L"Version",          L"Version"),
            TR(L"Taille",           L"Size"),
            TR(L"Installé le",      L"Installed On"),
            TR(L"Type / Arch.",     L"Type / Arch.")
        };
        const int widths[6] = { S(320), S(210), S(120), S(105), S(115), S(120) };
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
        const int widths[6] = { S(250), S(180), S(105), S(80), S(280), S(180) };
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
    ::SendMessageW(m_hListView, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(m_hListView);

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
    }

    if (!m_filteredIndices.empty()) {
        m_selectedFilteredIdx = 0;
        ListView_SetItemState(m_hListView, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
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

    Gdiplus::Pen borderPen(ToGdip(m_theme.border), 1.0f);
    g.DrawLine(&borderPen, 0, topH - 1, width, topH - 1);

    // 1. TechNapa Logo + Clean Application Title
    DrawTechNapaLogo(g, SF(26.0f), topH * 0.5f, SF(13.5f), m_theme);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font fontTitle(&ff, SF(14.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontTab(&ff, SF(12.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontSub(&ff, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush textBrush(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBrush(ToGdip(m_theme.muted));

    Gdiplus::StringFormat sfCenter;
    sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    Gdiplus::StringFormat sfLeftVCenter;
    sfLeftVCenter.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeftVCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    Gdiplus::RectF rcAppTitle(SF(48.0f), 0.0f, SF(120.0f), (float)topH);
    g.DrawString(L"TNUninstaller", -1, &fontTitle, rcAppTitle, &sfLeftVCenter, &textBrush);

    // Separator pipe
    Gdiplus::Pen sepPen(ToGdip(m_theme.borderStrong), 1.0f);
    g.DrawLine(&sepPen, S(162), S(12), S(162), topH - S(12));

    // 2. Top-level Mode Switcher Tabs (Désinstalleur | Nettoyage Système)
    auto drawModeTab = [&](const RECT& rcTab, const wchar_t* label, bool active) {
        Gdiplus::RectF rf((float)rcTab.left, (float)rcTab.top, (float)(rcTab.right - rcTab.left), (float)(rcTab.bottom - rcTab.top));
        if (active) {
            Gdiplus::SolidBrush bg(ToGdip(m_theme.accent));
            FillRoundedRect(g, rf, SF(5.0f), bg);
            Gdiplus::SolidBrush fg(Gdiplus::Color(255, 255, 255, 255));
            g.DrawString(label, -1, &fontTab, rf, &sfCenter, &fg);
        } else {
            Gdiplus::SolidBrush bg(ToGdip(m_theme.panelAlt));
            Gdiplus::Pen bd(ToGdip(m_theme.border), 1.0f);
            FillRoundedRect(g, rf, SF(5.0f), bg);
            DrawRoundedRect(g, rf, SF(5.0f), bd);
            g.DrawString(label, -1, &fontSub, rf, &sfCenter, &textBrush);
        }
    };

    drawModeTab(m_rcTabUninstaller, TR(L"Désinstalleur",     L"Uninstaller"),    m_appMode == AppMode::Uninstaller);
    drawModeTab(m_rcTabCleaner,     TR(L"Nettoyage Système", L"System Cleaner"), m_appMode == AppMode::SystemCleaner);

    // 3. Search Box Frame
    int searchRight = m_rcZoomOutBtn.left - S(10);
    int searchW     = S(245);
    int searchX     = searchRight - searchW;
    if (searchX < m_rcTabCleaner.right + S(12)) {
        searchX = m_rcTabCleaner.right + S(12);
        searchW = std::max(S(110), searchRight - searchX);
    }
    Gdiplus::RectF rcSearch((float)searchX, (float)S(8), (float)searchW, (float)(topH - S(16)));
    Gdiplus::SolidBrush searchBgBrush(ToGdip(m_theme.panelAlt));
    Gdiplus::Pen searchBorderPen(ToGdip(m_theme.borderStrong), 1.0f);
    FillRoundedRect(g, rcSearch, SF(5.0f), searchBgBrush);
    DrawRoundedRect(g, rcSearch, SF(5.0f), searchBorderPen);

    Gdiplus::Pen iconPen(ToGdip(m_theme.muted), SF(1.6f));
    float magCy = topH * 0.5f - SF(1.0f);
    g.DrawEllipse(&iconPen, (float)searchX + SF(9.0f), magCy - SF(5.0f), SF(9.5f), SF(9.5f));
    g.DrawLine(&iconPen, (float)searchX + SF(17.0f), magCy + SF(3.0f), (float)searchX + SF(21.0f), magCy + SF(7.0f));

    // 4. UI Scale Controls (A- | 120% | A+)
    auto drawSmallTopBtn = [&](const RECT& rBtn, const std::wstring& txt) {
        Gdiplus::RectF rf((float)rBtn.left, (float)rBtn.top, (float)(rBtn.right - rBtn.left), (float)(rBtn.bottom - rBtn.top));
        Gdiplus::SolidBrush bg(ToGdip(m_theme.panelAlt));
        Gdiplus::Pen bd(ToGdip(m_theme.border), 1.0f);
        FillRoundedRect(g, rf, SF(4.0f), bg);
        DrawRoundedRect(g, rf, SF(4.0f), bd);
        g.DrawString(txt.c_str(), -1, &fontSub, rf, &sfCenter, &textBrush);
    };
    int pct = static_cast<int>(std::round(m_zoomFactor * 100.0f));
    drawSmallTopBtn(m_rcZoomOutBtn,   L"A-");
    drawSmallTopBtn(m_rcZoomResetBtn, std::to_wstring(pct) + L"%");
    drawSmallTopBtn(m_rcZoomInBtn,    L"A+");

    // 5. Theme Toggle Button
    Gdiplus::RectF rcTheme((float)m_rcThemeBtn.left, (float)m_rcThemeBtn.top,
                           (float)(m_rcThemeBtn.right - m_rcThemeBtn.left),
                           (float)(m_rcThemeBtn.bottom - m_rcThemeBtn.top));
    Gdiplus::SolidBrush themeBg(ToGdip(m_hoverThemeBtn ? m_theme.panelHover : m_theme.panelAlt));
    Gdiplus::Pen themePen(ToGdip(m_theme.border), 1.0f);
    FillRoundedRect(g, rcTheme, SF(5.0f), themeBg);
    DrawRoundedRect(g, rcTheme, SF(5.0f), themePen);

    const wchar_t* themeLabel = m_theme.isDark
        ? TR(L"Thème : Sombre", L"Theme: Dark")
        : TR(L"Thème : Clair",  L"Theme: Light");
    g.DrawString(themeLabel, -1, &fontSub, rcTheme, &sfCenter, &textBrush);

    // 6. Options Button (Gear vector icon + Options label)
    Gdiplus::RectF rcOpt((float)m_rcOptionsBtn.left, (float)m_rcOptionsBtn.top,
                         (float)(m_rcOptionsBtn.right - m_rcOptionsBtn.left),
                         (float)(m_rcOptionsBtn.bottom - m_rcOptionsBtn.top));
    Gdiplus::SolidBrush optBg(ToGdip(m_hoverOptionsBtn ? m_theme.panelHover : m_theme.panelAlt));
    Gdiplus::Pen optPen(ToGdip(m_hoverOptionsBtn ? m_theme.accent : m_theme.borderStrong), 1.0f);
    FillRoundedRect(g, rcOpt, SF(5.0f), optBg);
    DrawRoundedRect(g, rcOpt, SF(5.0f), optPen);

    float gcx = rcOpt.X + SF(18.0f);
    float gcy = rcOpt.Y + rcOpt.Height * 0.5f;
    Gdiplus::Pen gearIconPen(ToGdip(m_hoverOptionsBtn ? m_theme.accent : m_theme.text), SF(1.5f));
    g.DrawEllipse(&gearIconPen, gcx - SF(4.5f), gcy - SF(4.5f), SF(9.0f), SF(9.0f));
    for (int i = 0; i < 8; ++i) {
        float a = i * 3.14159265f / 4.0f;
        g.DrawLine(&gearIconPen,
            gcx + std::cos(a) * SF(4.5f), gcy + std::sin(a) * SF(4.5f),
            gcx + std::cos(a) * SF(6.8f), gcy + std::sin(a) * SF(6.8f));
    }
    Gdiplus::RectF rcOptText(rcOpt.X + SF(28.0f), rcOpt.Y, rcOpt.Width - SF(32.0f), rcOpt.Height);
    g.DrawString(TR(L"Options", L"Options"), -1, &fontTab, rcOptText, &sfLeftVCenter, &textBrush);
}

void MainWindow::DrawRibbonVectorIcon(Gdiplus::Graphics& g, int cmdId, float cx, float cy, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, SF(1.7f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);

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
    case IDM_EXP_GOOGLE:
        g.DrawEllipse(&pen, cx - s(6.5f), cy - s(6.5f), s(13.0f), s(13.0f));
        g.DrawLine(&pen, cx - s(6.5f), cy, cx + s(6.5f), cy);
        g.DrawArc(&pen, cx - s(3.2f), cy - s(6.5f), s(6.4f), s(13.0f), 0.0f, 360.0f);
        break;
    case IDM_EXP_EXPORT_HTML:
        g.DrawRectangle(&pen, cx - s(5.5f), cy - s(6.5f), s(11.0f), s(13.0f));
        g.DrawLine(&pen, cx - s(2.5f), cy - s(2.0f), cx + s(2.5f), cy - s(2.0f));
        g.DrawLine(&pen, cx - s(2.5f), cy + s(1.5f), cx + s(2.5f), cy + s(1.5f));
        break;
    }
}

void MainWindow::DrawRibbon(Gdiplus::Graphics& g, int width) {
    int topH = TopbarH();
    int ribH = RibbonH();
    int hdrH = HeaderH();

    Gdiplus::SolidBrush ribbonBg(ToGdip(m_theme.panelAlt));
    g.FillRectangle(&ribbonBg, 0, topH, width, ribH);

    Gdiplus::Pen borderPen(ToGdip(m_theme.border), 1.0f);
    g.DrawLine(&borderPen, 0, hdrH - 1, width, hdrH - 1);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font fontBtn(&ff, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontBtnBold(&ff, SF(11.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontGroup(&ff, SF(9.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::StringFormat sfCenter;
    sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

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

    int groupStartX = S(12);
    for (size_t i = 0; i < m_ribbonButtons.size(); ++i) {
        const auto& btn = m_ribbonButtons[i];
        bool hovered = ((int)i == m_hoveredRibbonIdx);

        Gdiplus::RectF r((float)btn.bounds.left, (float)btn.bounds.top,
                         (float)(btn.bounds.right - btn.bounds.left),
                         (float)(btn.bounds.bottom - btn.bounds.top));

        if (btn.isActive) {
            Gdiplus::SolidBrush br(ToGdip(m_theme.accentSoft));
            Gdiplus::Pen pen(ToGdip(m_theme.accent), SF(1.2f));
            FillRoundedRect(g, r, SF(5.0f), br);
            DrawRoundedRect(g, r, SF(5.0f), pen);
        } else if (hovered) {
            Gdiplus::SolidBrush br(ToGdip(btn.isDanger ? m_theme.dangerSoft : m_theme.panelHover));
            Gdiplus::Pen pen(ToGdip(btn.isDanger ? m_theme.danger : m_theme.borderStrong), 1.0f);
            FillRoundedRect(g, r, SF(5.0f), br);
            DrawRoundedRect(g, r, SF(5.0f), pen);
        } else if (btn.isPrimary) {
            Gdiplus::SolidBrush br(ToGdip(m_theme.panel));
            Gdiplus::Pen pen(ToGdip(m_theme.border), 1.0f);
            FillRoundedRect(g, r, SF(5.0f), br);
            DrawRoundedRect(g, r, SF(5.0f), pen);
        }

        Gdiplus::Color fgColor = ToGdip(m_theme.text);
        if (btn.isActive || btn.isPrimary) fgColor = ToGdip(m_theme.accent);
        if (btn.isDanger)                  fgColor = ToGdip(m_theme.danger);

        float iconCx = r.X + r.Width * 0.5f;
        float iconCy = r.Y + SF(13.5f);
        DrawRibbonVectorIcon(g, btn.cmdId, iconCx, iconCy, fgColor);

        Gdiplus::RectF rcText(r.X + SF(2.0f), r.Y + SF(23.0f), r.Width - SF(4.0f), SF(19.0f));
        Gdiplus::SolidBrush txtBr(fgColor);
        g.DrawString(btn.label.c_str(), -1, (btn.isActive || btn.isPrimary) ? &fontBtnBold : &fontBtn, rcText, &sfCenter, &txtBr);

        bool groupEnds = (i + 1 == m_ribbonButtons.size()) || (m_ribbonButtons[i + 1].groupName != btn.groupName);
        if (groupEnds) {
            int groupEndX = btn.bounds.right;
            Gdiplus::RectF rcGrp((float)groupStartX, (float)(topH + S(51)), (float)(groupEndX - groupStartX), SF(17.0f));
            Gdiplus::SolidBrush grpBr(ToGdip(m_theme.muted));
            g.DrawString(btn.groupName.c_str(), -1, &fontGroup, rcGrp, &sfCenter, &grpBr);

            if (i + 1 < m_ribbonButtons.size()) {
                int sepX = groupEndX + S(9);
                Gdiplus::Pen divPen(ToGdip(m_theme.border), 1.0f);
                g.DrawLine(&divPen, sepX, topH + S(8), sepX, hdrH - S(8));
                groupStartX = m_ribbonButtons[i + 1].bounds.left;
            }
        }
    }
}

void MainWindow::DrawRightDockCleaner(Gdiplus::Graphics& g, const RECT& rcDock) {
    float x = (float)rcDock.left;
    float y = (float)rcDock.top;
    float w = (float)(rcDock.right - rcDock.left);
    float h = (float)(rcDock.bottom - rcDock.top);

    Gdiplus::SolidBrush panelBr(ToGdip(m_theme.panel));
    g.FillRectangle(&panelBr, x, y, w, h);

    Gdiplus::Pen borderPen(ToGdip(m_theme.border), 1.0f);
    g.DrawLine(&borderPen, x, y, x, y + h);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font fontHeader(&ff, SF(11.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontTitle(&ff, SF(14.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontLabel(&ff, SF(10.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontValue(&ff, SF(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));
    Gdiplus::SolidBrush accentBr(ToGdip(m_theme.accent));
    Gdiplus::SolidBrush successBr(ToGdip(m_theme.success));

    float hdrH = SF(34.0f);
    Gdiplus::SolidBrush headerBg(ToGdip(m_theme.panelAlt));
    g.FillRectangle(&headerBg, x + 1.0f, y, w - 1.0f, hdrH);
    g.DrawLine(&borderPen, x, y + hdrH, x + w, y + hdrH);
    g.DrawString(TR(L"BILAN DE NETTOYAGE SYSTÈME", L"SYSTEM CLEANUP SUMMARY"), -1, &fontHeader, Gdiplus::PointF(x + SF(14.0f), y + SF(8.0f)), &mutedBr);

    float curY = y + hdrH + SF(14.0f);

    // 1. System Disk Space Card (C:\)
    std::wstring diskTitle = TRS(L"Disque Système (", L"System Drive (") + m_diskSpace.driveRoot + L")";
    g.DrawString(diskTitle.c_str(), -1, &fontLabel, Gdiplus::PointF(x + SF(14.0f), curY), &mutedBr);
    curY += SF(18.0f);

    Gdiplus::RectF rcBarBg(x + SF(14.0f), curY, w - SF(28.0f), SF(12.0f));
    Gdiplus::SolidBrush barBgBr(ToGdip(m_theme.panelAlt));
    FillRoundedRect(g, rcBarBg, SF(4.0f), barBgBr);
    DrawRoundedRect(g, rcBarBg, SF(4.0f), borderPen);

    float fillW = (float)((w - SF(28.0f)) * std::min(100.0, m_diskSpace.usedPercent) / 100.0);
    if (fillW > SF(6.0f)) {
        Gdiplus::RectF rcBarFill(x + SF(14.0f), curY, fillW, SF(12.0f));
        Gdiplus::SolidBrush barFillBr(ToGdip(m_diskSpace.usedPercent > 88.0 ? m_theme.danger : m_theme.accent));
        FillRoundedRect(g, rcBarFill, SF(4.0f), barFillBr);
    }
    curY += SF(18.0f);

    std::wstring diskStats = TRS(L"Libre : ", L"Free: ") + FormatBytes(m_diskSpace.freeBytes) + TRS(L"  /  Total : ", L"  /  Total: ") + FormatBytes(m_diskSpace.totalBytes);
    g.DrawString(diskStats.c_str(), -1, &fontValue, Gdiplus::PointF(x + SF(14.0f), curY), &textBr);
    curY += SF(28.0f);

    g.DrawLine(&borderPen, x + SF(14.0f), curY, x + w - SF(14.0f), curY);
    curY += SF(12.0f);

    // 2. Recoverable Space Summary
    uint64_t checkedBytes = 0;
    size_t   checkedCount = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (const auto& it : m_cleanerItems) {
            if (it.checked) {
                checkedBytes += it.sizeBytes;
                ++checkedCount;
            }
        }
    }

    g.DrawString(TR(L"ESPACE RÉCUPÉRABLE SÉLECTIONNÉ", L"SELECTED RECOVERABLE SPACE"), -1, &fontLabel, Gdiplus::PointF(x + SF(14.0f), curY), &mutedBr);
    curY += SF(18.0f);
    std::wstring recStr = FormatBytes(checkedBytes) + L" (" + std::to_wstring(checkedCount) + TRS(L" élément(s) coché(s))", L" selected item(s))");
    g.DrawString(recStr.c_str(), -1, &fontTitle, Gdiplus::PointF(x + SF(14.0f), curY), &successBr);
    curY += SF(30.0f);

    g.DrawString(TR(L"DOSSIER CIBLE D'ANALYSE", L"SCAN TARGET FOLDER"), -1, &fontLabel, Gdiplus::PointF(x + SF(14.0f), curY), &mutedBr);
    curY += SF(17.0f);
    std::wstring targetDesc = m_customCleanerDir.empty()
        ? TRS(L"Dossiers Utilisateur & Système par défaut", L"Default User & System Folders")
        : m_customCleanerDir;
    Gdiplus::RectF rcTarget(x + SF(14.0f), curY, w - SF(28.0f), SF(36.0f));
    Gdiplus::StringFormat sfWrap;
    sfWrap.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
    g.DrawString(targetDesc.c_str(), -1, &fontValue, rcTarget, &sfWrap, &textBr);
    curY += SF(36.0f);

    g.DrawLine(&borderPen, x + SF(14.0f), curY, x + w - SF(14.0f), curY);
    curY += SF(12.0f);

    // 3. Selected Item Details
    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    const CleanerItem* pSel = GetSelectedCleanerItem();
    if (pSel) {
        g.DrawString(TR(L"ÉLÉMENT SÉLECTIONNÉ", L"SELECTED ITEM"), -1, &fontLabel, Gdiplus::PointF(x + SF(14.0f), curY), &mutedBr);
        curY += SF(17.0f);
        Gdiplus::RectF rcTitle(x + SF(14.0f), curY, w - SF(28.0f), SF(24.0f));
        g.DrawString(pSel->title.c_str(), -1, &fontHeader, rcTitle, &sfWrap, &textBr);
        curY += SF(24.0f);

        Gdiplus::RectF rcPath(x + SF(14.0f), curY, w - SF(28.0f), SF(44.0f));
        g.DrawString(pSel->fullPath.c_str(), -1, &fontValue, rcPath, &sfWrap, &mutedBr);
        curY += SF(46.0f);

        g.DrawString(pSel->detail.c_str(), -1, &fontValue, Gdiplus::PointF(x + SF(14.0f), curY), &accentBr);
    }

    // 4. Action Buttons at bottom of Right Dock
    int btnAreaH = S(96);
    int btnY     = rcDock.bottom - btnAreaH;
    int halfW    = (int)(w - SF(36.0f)) / 2;
    int btnH     = S(36);

    m_rcDockBtn1 = { (int)x + S(14), btnY, (int)x + S(14) + halfW, btnY + btnH };
    m_rcDockBtn2 = { (int)x + S(22) + halfW, btnY, (int)rcDock.right - S(14), btnY + btnH };
    m_rcDockBtn3 = { (int)x + S(14), btnY + btnH + S(8), (int)x + S(14) + halfW, btnY + btnH * 2 + S(8) };
    m_rcDockBtn4 = { (int)x + S(22) + halfW, btnY + btnH + S(8), (int)rcDock.right - S(14), btnY + btnH * 2 + S(8) };

    auto drawDockBtn = [&](const RECT& rBtn, const wchar_t* text, COLORREF bgCol, COLORREF fgCol, COLORREF borderCol) {
        Gdiplus::RectF rf((float)rBtn.left, (float)rBtn.top, (float)(rBtn.right - rBtn.left), (float)(rBtn.bottom - rBtn.top));
        Gdiplus::SolidBrush bBg(ToGdip(bgCol));
        Gdiplus::Pen pBd(ToGdip(borderCol), 1.0f);
        FillRoundedRect(g, rf, SF(5.0f), bBg);
        DrawRoundedRect(g, rf, SF(5.0f), pBd);

        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::SolidBrush bFg(ToGdip(fgCol));
        g.DrawString(text, -1, &fontHeader, rf, &sf, &bFg);
    };

    drawDockBtn(m_rcDockBtn1, TR(L"Nettoyer sélection", L"Clean Selected"), m_theme.danger,   RGB(255, 255, 255), m_theme.danger);
    drawDockBtn(m_rcDockBtn2, TR(L"Relancer l'analyse", L"Rescan Now"),     m_theme.accent,   RGB(255, 255, 255), m_theme.accent);
    drawDockBtn(m_rcDockBtn3, TR(L"Ouvrir Dossier",     L"Open Folder"),    m_theme.panelAlt, m_theme.text,       m_theme.borderStrong);
    drawDockBtn(m_rcDockBtn4, TR(L"Choisir Dossier...", L"Select Folder..."),m_theme.panelAlt,m_theme.text,       m_theme.borderStrong);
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

    Gdiplus::Pen borderPen(ToGdip(m_theme.border), 1.0f);
    g.DrawLine(&borderPen, x, y, x, y + h);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font fontHeader(&ff, SF(11.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontTitle(&ff, SF(13.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontLabel(&ff, SF(10.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontValue(&ff, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    Gdiplus::SolidBrush mutedBr(ToGdip(m_theme.muted));

    float hdrH = SF(34.0f);
    Gdiplus::SolidBrush headerBg(ToGdip(m_theme.panelAlt));
    g.FillRectangle(&headerBg, x + 1.0f, y, w - 1.0f, hdrH);
    g.DrawLine(&borderPen, x, y + hdrH, x + w, y + hdrH);
    g.DrawString(TR(L"DÉTAILS DU PROGRAMME", L"PROGRAM DETAILS"), -1, &fontHeader, Gdiplus::PointF(x + SF(14.0f), y + SF(8.0f)), &mutedBr);

    std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
    const UninstallItem* pItem = GetSelectedItem();
    if (!pItem) {
        g.DrawString(TR(L"Sélectionnez un programme dans la liste.", L"Select a program from the list."), -1, &fontValue, Gdiplus::PointF(x + SF(16.0f), y + SF(54.0f)), &mutedBr);
        return;
    }

    float curY = y + hdrH + SF(14.0f);
    int lgIconPx = std::max(32, S(38));

    if (pItem->hLargeIcon) {
        HDC hdc = g.GetHDC();
        ::DrawIconEx(hdc, (int)x + S(16), (int)curY + S(2), pItem->hLargeIcon, lgIconPx, lgIconPx, 0, nullptr, DI_NORMAL);
        g.ReleaseHDC(hdc);
    } else {
        DrawTechNapaLogo(g, x + SF(34.0f), curY + SF(20.0f), SF(14.0f), m_theme);
    }

    Gdiplus::RectF rcName(x + SF(64.0f), curY - SF(2.0f), w - SF(76.0f), SF(24.0f));
    Gdiplus::StringFormat sfEllipsis;
    sfEllipsis.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sfEllipsis.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    g.DrawString(pItem->displayName.c_str(), -1, &fontTitle, rcName, &sfEllipsis, &textBr);

    std::wstring pubVer = (pItem->publisher.empty() ? TRS(L"Éditeur inconnu", L"Unknown Publisher") : pItem->publisher);
    if (!pItem->displayVersion.empty()) pubVer += L" \u2022 v" + pItem->displayVersion;
    Gdiplus::RectF rcPub(x + SF(64.0f), curY + SF(21.0f), w - SF(76.0f), SF(20.0f));
    g.DrawString(pubVer.c_str(), -1, &fontValue, rcPub, &sfEllipsis, &mutedBr);

    curY += SF(52.0f);
    g.DrawLine(&borderPen, x + SF(14.0f), curY, x + w - SF(14.0f), curY);
    curY += SF(12.0f);

    auto drawField = [&](const wchar_t* label, const std::wstring& val, bool highlightAccent = false, bool highlightDanger = false) {
        g.DrawString(label, -1, &fontLabel, Gdiplus::PointF(x + SF(14.0f), curY), &mutedBr);
        curY += SF(16.0f);
        Gdiplus::RectF rcVal(x + SF(14.0f), curY, w - SF(28.0f), SF(36.0f));
        Gdiplus::SolidBrush valBr(ToGdip(highlightDanger ? m_theme.danger : (highlightAccent ? m_theme.accent : m_theme.text)));
        Gdiplus::StringFormat sfWrap;
        sfWrap.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);
        g.DrawString(val.empty() ? L"\u2014" : val.c_str(), -1, &fontValue, rcVal, &sfWrap, &valBr);
        curY += (val.size() > 40) ? SF(35.0f) : SF(23.0f);
    };

    std::wstring typeDesc;
    if (pItem->category == AppCategory::StoreApp) {
        typeDesc = TRS(L"Application Windows Store (", L"Windows Store App (") + std::wstring(pItem->is64Bit ? L"64-bit" : L"32-bit") + L")";
    } else {
        typeDesc = std::wstring(pItem->is64Bit ? TR(L"Application 64-bit", L"64-bit Application") : TR(L"Application 32-bit", L"32-bit Application"));
        if (pItem->isMsi) typeDesc += L" \u2022 Windows Installer";
    }
    if (pItem->isTracedOnly) {
        typeDesc += TR(L" [TRACE ORPHELINE]", L" [ORPHANED TRACE]");
    }

    drawField(TR(L"ARCHITECTURE & FORMAT", L"ARCHITECTURE & FORMAT"), typeDesc, false, pItem->isTracedOnly);
    drawField(TR(L"TAILLE SUR DISQUE & DATE", L"DISK SIZE & INSTALL DATE"),
              FormatBytes(pItem->sizeBytes) + TRS(L"   |   Installé le : ", L"   |   Installed: ") + (pItem->installDateIso.empty() ? TRS(L"Inconnu", L"Unknown") : pItem->installDateIso),
              true, false);
    drawField(TR(L"DOSSIER D'INSTALLATION", L"INSTALLATION FOLDER"), pItem->installLocation.empty() ? TRS(L"Non spécifié", L"Not specified") : pItem->installLocation);
    drawField(TR(L"CLÉ DE REGISTRE", L"REGISTRY KEY"), GetRootKeyShortName(pItem->regRoot) + L"\\" + pItem->regSubKey);
    drawField(TR(L"COMMANDE DE DÉSINSTALLATION", L"UNINSTALL COMMAND"), pItem->uninstallString);

    int btnAreaH = S(96);
    int btnY     = rcDock.bottom - btnAreaH;
    int halfW    = (int)(w - SF(36.0f)) / 2;
    int btnH     = S(36);

    m_rcDockBtn1 = { (int)x + S(14), btnY, (int)x + S(14) + halfW, btnY + btnH };
    m_rcDockBtn2 = { (int)x + S(22) + halfW, btnY, (int)rcDock.right - S(14), btnY + btnH };
    m_rcDockBtn3 = { (int)x + S(14), btnY + btnH + S(8), (int)x + S(14) + halfW, btnY + btnH * 2 + S(8) };
    m_rcDockBtn4 = { (int)x + S(22) + halfW, btnY + btnH + S(8), (int)rcDock.right - S(14), btnY + btnH * 2 + S(8) };

    auto drawDockBtn = [&](const RECT& rBtn, const wchar_t* text, COLORREF bgCol, COLORREF fgCol, COLORREF borderCol) {
        Gdiplus::RectF rf((float)rBtn.left, (float)rBtn.top, (float)(rBtn.right - rBtn.left), (float)(rBtn.bottom - rBtn.top));
        Gdiplus::SolidBrush bBg(ToGdip(bgCol));
        Gdiplus::Pen pBd(ToGdip(borderCol), 1.0f);
        FillRoundedRect(g, rf, SF(5.0f), bBg);
        DrawRoundedRect(g, rf, SF(5.0f), pBd);

        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::SolidBrush bFg(ToGdip(fgCol));
        g.DrawString(text, -1, &fontHeader, rf, &sf, &bFg);
    };

    drawDockBtn(m_rcDockBtn1, TR(L"Désinstaller",   L"Uninstall"),    m_theme.accent,     RGB(255, 255, 255), m_theme.accent);
    drawDockBtn(m_rcDockBtn2, TR(L"Suppr. forcée",  L"Force Remove"), m_theme.dangerSoft, m_theme.danger,     m_theme.danger);
    drawDockBtn(m_rcDockBtn3, TR(L"Ouvrir Dossier", L"Open Folder"),  m_theme.panelAlt,   m_theme.text,       m_theme.borderStrong);
    drawDockBtn(m_rcDockBtn4, TR(L"Ouvrir RegEdit", L"Open RegEdit"), m_theme.panelAlt,   m_theme.text,       m_theme.borderStrong);
}

void MainWindow::DrawStatusBar(Gdiplus::Graphics& g, const RECT& rcStatus) {
    float x = (float)rcStatus.left;
    float y = (float)rcStatus.top;
    float w = (float)(rcStatus.right - rcStatus.left);
    float h = (float)(rcStatus.bottom - rcStatus.top);

    Gdiplus::SolidBrush bgBr(ToGdip(m_theme.panelAlt));
    g.FillRectangle(&bgBr, x, y, w, h);

    Gdiplus::Pen borderPen(ToGdip(m_theme.border), 1.0f);
    g.DrawLine(&borderPen, x, y, x + w, y);

    std::wstringstream leftSs;
    if (m_appMode == AppMode::Uninstaller) {
        uint64_t totalSize = 0;
        size_t desktopCount = 0;
        size_t storeCount = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (size_t idx : m_filteredIndices) {
                if (idx < m_allItems.size()) totalSize += m_allItems[idx].sizeBytes;
            }
            for (const auto& it : m_allItems) {
                if (it.category == AppCategory::DesktopApp) ++desktopCount;
                else ++storeCount;
            }
        }
        leftSs << m_filteredIndices.size() << TR(L" programme(s) affiché(s)  \u2022  Espace occupé : ", L" program(s) shown  \u2022  Total size: ") << FormatBytes(totalSize)
               << TR(L"  |  Bureau : ", L"  |  Desktop: ") << desktopCount << TR(L"  \u2022  Windows Store : ", L"  \u2022  Windows Store: ") << storeCount;
    } else {
        uint64_t checkedSize = 0;
        size_t checkedCnt = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
            for (const auto& it : m_cleanerItems) {
                if (it.checked) {
                    checkedSize += it.sizeBytes;
                    ++checkedCnt;
                }
            }
        }
        leftSs << m_filteredCleanerIndices.size() << TR(L" élément(s) détecté(s)  \u2022  Sélection à nettoyer : ", L" item(s) found  \u2022  Selected to clean: ")
               << checkedCnt << L" (" << FormatBytes(checkedSize) << TR(L")  |  Disque ", L")  |  Drive ") << m_diskSpace.driveRoot
               << TR(L" libre : ", L" free: ") << FormatBytes(m_diskSpace.freeBytes);
    }

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font fontStatus(&ff, SF(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush textBr(ToGdip(m_theme.text));
    bool busy = m_sizeJobRunning || m_cleanerScanning.load();
    Gdiplus::SolidBrush statusBr(ToGdip(busy ? m_theme.accent : m_theme.success));

    Gdiplus::StringFormat sfLeftVCenter;
    sfLeftVCenter.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeftVCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    Gdiplus::StringFormat sfRightVCenter;
    sfRightVCenter.SetAlignment(Gdiplus::StringAlignmentFar);
    sfRightVCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    Gdiplus::RectF rcLeft(x + SF(12.0f), y, w * 0.68f, h);
    g.DrawString(leftSs.str().c_str(), -1, &fontStatus, rcLeft, &sfLeftVCenter, &textBr);

    Gdiplus::RectF rcRight(x + w * 0.65f, y, w * 0.35f - SF(12.0f), h);
    g.DrawString(m_statusEngineText.c_str(), -1, &fontStatus, rcRight, &sfRightVCenter, &statusBr);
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
        DrawRibbon(g, w);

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
    entries.push_back({ IDM_EXP_COPY_INFO,    TRS(L"Copier la fiche technique",          L"Copy Program Details"),        L"",                          false, false, false, false });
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
                    m_customCleanerDir = pszPath;
                    ::CoTaskMemFree(pszPath);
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

    size_t checkedCount = 0;
    uint64_t checkedBytes = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        for (const auto& it : m_cleanerItems) {
            if (it.checked) {
                ++checkedCount;
                checkedBytes += it.sizeBytes;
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

    CleanerExecutionResult res;
    {
        std::lock_guard<std::recursive_mutex> lk(m_itemsMutex);
        res = SystemCleaner::ExecuteCleanup(m_cleanerItems);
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
        ::ShellExecuteW(m_hWnd, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

void MainWindow::ApplySettingsAndRefresh(bool reloadApps, bool zoomChanged) {
    const auto& cfg = AppSettings::Instance();
    m_theme      = cfg.darkTheme ? ThemePalette::Dark() : ThemePalette::Light();
    m_zoomFactor = std::clamp(cfg.zoomPercent / 100.0f, 0.80f, 2.00f);

    if (m_hSearchEdit) {
        ::SendMessageW(m_hSearchEdit, EM_SETCUEBANNER, TRUE,
                       reinterpret_cast<LPARAM>(TR(L"Rechercher (Ctrl+F)...", L"Search (Ctrl+F)...")));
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
        wchar_t exePath[MAX_PATH] = {};
        if (::GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            HINSTANCE hRes = ::ShellExecuteW(m_hWnd, L"runas", exePath, nullptr, nullptr, SW_SHOWNORMAL);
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
                UninstallProcess::TerminateProcessById(rp.pid);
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
        query = p->displayName + L" " + p->publisher;
    }
    std::wstring url = L"https://www.google.com/search?q=" + query;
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
        if (UninstallerEngine::ExportToHtml(fileBuf, toExport)) {
            ::ShellExecuteW(m_hWnd, L"open", fileBuf, nullptr, nullptr, SW_SHOWNORMAL);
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
        m_theme = m_theme.isDark ? ThemePalette::Light() : ThemePalette::Dark();
        AppSettings::Instance().darkTheme = m_theme.isDark;
        AppSettings::Instance().Save();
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
    }
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateChildControls();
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
        ::SetBkColor(hdcEdit, m_theme.panelAlt);
        return reinterpret_cast<LRESULT>(m_hSearchBrush);
    }

    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int newHover = -1;
        for (size_t i = 0; i < m_ribbonButtons.size(); ++i) {
            if (::PtInRect(&m_ribbonButtons[i].bounds, pt)) {
                newHover = (int)i;
                break;
            }
        }
        bool newHoverTheme   = (::PtInRect(&m_rcThemeBtn, pt) != FALSE);
        bool newHoverOptions = (::PtInRect(&m_rcOptionsBtn, pt) != FALSE);
        if (newHover != m_hoveredRibbonIdx || newHoverTheme != m_hoverThemeBtn || newHoverOptions != m_hoverOptionsBtn) {
            m_hoveredRibbonIdx = newHover;
            m_hoverThemeBtn    = newHoverTheme;
            m_hoverOptionsBtn  = newHoverOptions;
            RECT rcTop = { 0, 0, 4000, HeaderH() };
            ::InvalidateRect(m_hWnd, &rcTop, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (::PtInRect(&m_rcTabUninstaller, pt)) { OnCommand(IDM_MODE_UNINSTALLER); return 0; }
        if (::PtInRect(&m_rcTabCleaner, pt))     { OnCommand(IDM_MODE_CLEANER);     return 0; }
        if (::PtInRect(&m_rcZoomOutBtn, pt))     { OnCommand(IDM_ZOOM_OUT);         return 0; }
        if (::PtInRect(&m_rcZoomResetBtn, pt))   { OnCommand(IDM_ZOOM_RESET);       return 0; }
        if (::PtInRect(&m_rcZoomInBtn, pt))      { OnCommand(IDM_ZOOM_IN);          return 0; }
        if (::PtInRect(&m_rcThemeBtn, pt))       { OnCommand(IDM_VIEW_THEME);       return 0; }
        if (::PtInRect(&m_rcOptionsBtn, pt))     { OnCommand(IDM_OPEN_OPTIONS);     return 0; }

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
                if (m_appMode == AppMode::SystemCleaner) {
                    SyncCleanerCheckStatesFromListView();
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
            RECT rc = {};
            ::GetClientRect(m_hWnd, &rc);
            RECT rcStatus = { 0, rc.bottom - StatusBarH(), rc.right, rc.bottom };
            ::InvalidateRect(m_hWnd, &rcStatus, FALSE);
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
            RECT rc = {};
            ::GetClientRect(m_hWnd, &rc);
            RECT rcStatus = { 0, rc.bottom - StatusBarH(), rc.right, rc.bottom };
            ::InvalidateRect(m_hWnd, &rcStatus, FALSE);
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
        m_cancelCleanerScan.store(true);
        if (m_cleanerThread.joinable()) m_cleanerThread.join();
        m_engine.StopBackgroundJobs();
        ::PostQuitMessage(0);
        return 0;
    }

    return ::DefWindowProcW(m_hWnd, msg, wParam, lParam);
}

} // namespace TN
