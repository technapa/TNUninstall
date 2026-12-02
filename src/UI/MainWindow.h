#pragma once
#include "../Core/Types.h"
#include "Theme.h"
#include "../Engine/UninstallerEngine.h"
#include "../Engine/SystemCleaner.h"
#include <cmath>

namespace TN {

struct RibbonButton {
    int          cmdId = 0;
    std::wstring label;
    std::wstring groupName;
    RECT         bounds = {0, 0, 0, 0};
    bool         isToggle = false;
    bool         isActive = false;
    bool         isDanger = false;
    bool         isPrimary = false;
    int          groupLabelY = -1;   // sidebar: y of the sub-section label drawn above this item (-1 = none)
};

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool Create(HINSTANCE hInstance, int nCmdShow);
    int  MessageLoop();

private:
    HINSTANCE          m_hInst = nullptr;
    HWND               m_hWnd = nullptr;
    HWND               m_hSearchEdit = nullptr;
    HWND               m_hListView = nullptr;
    HIMAGELIST         m_hImageList = nullptr;
    int                m_defaultDesktopIconIdx = 0;
    int                m_defaultStoreIconIdx = 0;
    int                m_defaultCleanerIconIdx = 0;

    // High-DPI & 4K Scaling
    float              m_dpiScale   = 1.5f;
    float              m_zoomFactor = 1.20f; // 120% comfortable default on 4K
    float              m_scale      = 1.80f;

    int   S(int v) const     { return static_cast<int>(std::round(v * m_scale)); }
    float SF(float v) const  { return v * m_scale; }
    // Charte TN v2 layout metrics
    int   TopbarH() const    { return S(64); }
    int   BannerH() const    { return S(34); }
    int   HeaderH() const    { return TopbarH() + BannerH(); }
    int   StatusBarH() const { return S(28); }
    int   SidebarW() const   { return S(270); }
    int   RightDockW() const { return AppSettings::Instance().showRightDock ? S(360) : 0; }

    HFONT              m_hFontRegular = nullptr;
    HFONT              m_hFontBold = nullptr;
    HFONT              m_hFontTitle = nullptr;
    HFONT              m_hFontSmall = nullptr;
    HFONT              m_hFontMono = nullptr;
    HBRUSH             m_hSearchBrush = nullptr;

    ThemePalette          m_theme;
    UninstallerEngine     m_engine;
    std::recursive_mutex  m_itemsMutex;

    // Active top-level Mode (Uninstaller vs System Cleaner)
    AppMode            m_appMode = AppMode::Uninstaller;

    // Uninstaller State
    std::vector<UninstallItem> m_allItems;
    std::vector<size_t>        m_filteredIndices;
    AppCategory        m_activeCategory = AppCategory::DesktopApp;
    bool               m_onlyOrphans = false;
    std::wstring       m_searchQuery;
    int                m_sortColumn = 0;
    bool               m_sortAscending = true;
    int                m_selectedFilteredIdx = -1;
    // Vue affichée lors du dernier remplissage de la liste (pour conserver la position).
    AppCategory        m_listedCategory = AppCategory::DesktopApp;
    bool               m_listedOrphans  = false;
    bool               m_listPopulated  = false;

    // System Cleaner State
    CleanerTool                m_activeCleanerTool = CleanerTool::DiskCleanup;
    std::wstring               m_customCleanerDir;
    std::vector<CleanerItem>   m_cleanerItems;
    std::vector<size_t>        m_filteredCleanerIndices;
    DiskSpaceInfo              m_diskSpace;
    std::atomic<bool>          m_cleanerScanning{false};
    std::atomic<bool>          m_cancelCleanerScan{false};
    std::thread                m_cleanerThread;
    bool                       m_populatingCleaner = false;  // ignore LVN_ITEMCHANGED while rows are inserted

    bool               m_sizeJobRunning = false;
    bool               m_uninstallRunning = false;
    std::wstring       m_statusEngineText = L"Prêt";
    bool               m_isAdmin = false;

    std::vector<RibbonButton> m_ribbonButtons;   // sidebar navigation / actions
    int                m_hoveredRibbonIdx = -1;
    std::vector<RibbonButton> m_bannerButtons;   // transparent banner buttons (right side)
    int                m_hoveredBannerIdx = -1;
    int                m_hoverTopId = 0;         // hovered topbar control (TopHit enum in .cpp)
    int                m_progressPhase = 0;      // indeterminate banner progress animation
    bool               m_wasBusy = false;
    RECT               m_rcPrimaryBtn = {0, 0, 0, 0};
    RECT               m_rcSearchBox  = {0, 0, 0, 0};
    RECT               m_rcListCard   = {0, 0, 0, 0};

    // Topbar interactive hit rects
    RECT               m_rcTabUninstaller = {0, 0, 0, 0};
    RECT               m_rcTabCleaner     = {0, 0, 0, 0};
    RECT               m_rcZoomOutBtn     = {0, 0, 0, 0};
    RECT               m_rcZoomResetBtn   = {0, 0, 0, 0};
    RECT               m_rcZoomInBtn      = {0, 0, 0, 0};
    RECT               m_rcThemeBtn       = {0, 0, 0, 0};
    RECT               m_rcOptionsBtn     = {0, 0, 0, 0};
    bool               m_hoverThemeBtn    = false;
    bool               m_hoverOptionsBtn  = false;

    // Inspector dock action buttons
    RECT               m_rcDockBtn1 = {0, 0, 0, 0};
    RECT               m_rcDockBtn2 = {0, 0, 0, 0};
    RECT               m_rcDockBtn3 = {0, 0, 0, 0};
    RECT               m_rcDockBtn4 = {0, 0, 0, 0};

    static LRESULT CALLBACK StaticWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void UpdateScaleFromDpi();
    void RebuildScaledResources(bool reloadIcons);
    void RebuildRibbonForMode();
    void CreateChildControls();
    void UpdateLayout();
    void ApplyTheme();

    // Uninstaller methods
    void ReloadApplications();
    void ApplyFilterAndSort();
    void PopulateListView();
    void UpdateColumnHeaders();
    const UninstallItem* GetSelectedItem() const;
    size_t GetSelectedAllIndex() const;

    // System Cleaner methods
    void SwitchAppMode(AppMode newMode);
    void StartCleanerScan();
    void ApplyCleanerFilter();
    void PopulateCleanerListView();
    void SyncCleanerCheckStatesFromListView();
    const CleanerItem* GetSelectedCleanerItem() const;
    void ActionPickCleanerFolder();
    void ActionExecuteCleaner();
    void ActionOpenCleanerItemFolder();

    // Paint routines
    void OnPaint(HDC hdcWindow);
    void DrawTopbar(Gdiplus::Graphics& g, int width);
    void DrawSidebar(Gdiplus::Graphics& g, const RECT& rcSide);
    void DrawBanner(Gdiplus::Graphics& g, int width);
    void DrawCanvas(Gdiplus::Graphics& g);
    int  HitTopbar(POINT pt) const;
    bool IsBusy() const { return m_sizeJobRunning || m_cleanerScanning.load() || m_uninstallRunning; }
    void DrawRibbonVectorIcon(Gdiplus::Graphics& g, int cmdId, float cx, float cy, const Gdiplus::Color& col);
    void DrawRightDock(Gdiplus::Graphics& g, const RECT& rcDock);
    void DrawRightDockCleaner(Gdiplus::Graphics& g, const RECT& rcDock);
    void DrawStatusBar(Gdiplus::Graphics& g, const RECT& rcStatus);

    // Custom Draw for ListView
    LRESULT OnListViewCustomDraw(LPNMLVCUSTOMDRAW lvcd);
    void ShowListContextMenu(POINT ptScreen);

    // Actions
    void OnCommand(int cmdId);
    void ActionOpenOptions();
    void ApplySettingsAndRefresh(bool reloadApps, bool zoomChanged);
    void ActionUninstallSelected(bool useModify);
    void ActionForceRemoveSelected();
    void ActionRemoveEntryOnly();
    void ActionOpenInstallFolder();
    void ActionOpenRegistryKey();
    void ActionGoogleSearch();
    void ActionExportHtml();
    void ActionCopySelectedInfo();
};

} // namespace TN
