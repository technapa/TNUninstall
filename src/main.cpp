#include "Core/Types.h"
#include "UI/MainWindow.h"
#include "Engine/UninstallerEngine.h"
#include "Engine/WizardScanner.h"
#include <iostream>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    // Load DLLs only from System32 (never from the exe folder or the current directory): blocks DLL planting
    // when the app runs elevated. Static imports are covered by /DEPENDENTLOADFLAG:0x800 in build.ps1.
    ::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    ::SetDllDirectoryW(L"");
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HRESULT hrCo = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icex = {};
    icex.dwSize = sizeof(icex);
    icex.dwICC  = ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    ::InitCommonControlsEx(&icex);

    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    if (lpCmdLine && wcsstr(lpCmdLine, L"--diag") != nullptr) {
        TN::UninstallerEngine eng;
        auto apps = eng.LoadAllApplications();
        size_t desk = 0, store = 0, msi = 0, orphans = 0;
        for (const auto& a : apps) {
            if (a.category == TN::AppCategory::DesktopApp) ++desk;
            else ++store;
            if (a.isMsi) ++msi;
            if (a.isTracedOnly) ++orphans;
        }
        std::wstring reportPath = TN::GetSelfExePath();
        const size_t slash = reportPath.find_last_of(L"\\/");
        reportPath = (slash == std::wstring::npos ? std::wstring() : reportPath.substr(0, slash + 1)) + L"diag_report.txt";
        std::ofstream ofs(reportPath.c_str(), std::ios::trunc);
        ofs << "Total=" << apps.size()
            << " Desktop=" << desk
            << " Store=" << store
            << " MSI=" << msi
            << " Orphans=" << orphans << "\n";
        Gdiplus::GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(hrCo)) ::CoUninitialize();
        return 0;
    }

    int exitCode = 0;
    {
        TN::MainWindow mainWnd;
        if (mainWnd.Create(hInstance, nCmdShow)) {
            exitCode = mainWnd.MessageLoop();
        } else {
            exitCode = 1;
        }
    }

    if (gdiplusToken != 0) {
        Gdiplus::GdiplusShutdown(gdiplusToken);
    }
    if (SUCCEEDED(hrCo)) {
        ::CoUninitialize();
    }
    return exitCode;
}
