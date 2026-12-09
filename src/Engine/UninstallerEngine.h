#pragma once
#include "../Core/Types.h"

namespace TN {

struct CacheEntry {
    uint64_t     sizeBytes = 0;
    std::wstring installLocation;
    std::wstring installDateIso;
    uint32_t     installDateSortable = 0;
};

class UninstallerEngine {
public:
    UninstallerEngine();
    ~UninstallerEngine();

    // Stop any running background icon/size worker threads
    void StopBackgroundJobs();

    // Clear XML size cache and force full recalculation
    void ClearSizeCache();

    // Enumerate all Desktop (Win32/Win64/MSI) and Windows Store (UWP) apps
    std::vector<UninstallItem> LoadAllApplications();

    // Start asynchronous icon extraction & folder size calculation threads
    void StartBackgroundEnrichment(
        HWND hNotifyWnd,
        std::vector<UninstallItem>& items,
        std::recursive_mutex& itemsMutex,
        int smallIconPx = 24,
        int largeIconPx = 40
    );

    // Export HTML report (like Geek Uninstaller Ctrl+E / Export to HTML)
    static bool ExportToHtml(const std::wstring& filePath, const std::vector<UninstallItem>& items);

    // Jump to Registry key in RegEdit (sets LastKey and launches regedit.exe /m)
    static bool OpenRegistryKeyInRegEdit(HKEY root, const std::wstring& subKey);

    // Remove entry from registry only
    static bool RemoveUninstallRegistryEntry(const UninstallItem& item, std::wstring& errOut);

    // True for drive roots, Windows, Program Files/ProgramData roots, user profile roots, shared caches...
    // Such folders must never be treated as an application's own install folder or deleted as a leftover.
    static bool IsSystemOrSharedFolder(const std::wstring& dir);

    // Same check on an already normalized, lower-cased path (no canonicalization)
    static bool IsProtectedLowPath(const std::wstring& lowPath);

    // True for a Store (MSIX) package install folder: %ProgramFiles%\WindowsApps\<package>
    static bool IsStorePackageFolder(const std::wstring& dir);

    // True if the uninstall registry entry (or Store package registration) still exists
    static bool IsStillRegistered(const UninstallItem& item);

    // Calculate folder size recursively
    static uint64_t CalculateDirectorySize(const std::wstring& dirPath, const std::atomic<bool>& cancelFlag);

private:
    std::atomic<bool> m_cancelJobs{false};
    std::thread       m_sizeThread;
    std::thread       m_iconThread;

    std::unordered_map<std::wstring, CacheEntry> m_cache;

    void LoadCacheFromFile();
    void SaveCacheToFile(const std::vector<UninstallItem>& items);
    static std::wstring GetCacheFilePath();

    // Registry scanning helpers (CUninstaller / CUninstallRegData)
    void ScanUninstallHive(
        HKEY root,
        const std::wstring& baseSubKey,
        REGSAM wow64Flag,
        bool is64BitView,
        std::vector<UninstallItem>& outItems
    );

    // Merge MSI internal database metadata (Installer\UserData\...\Products)
    void EnrichFromMsiUserData(std::vector<UninstallItem>& items);

    // Deduplicate 32-bit/64-bit/MSI duplicates (CUninstaller::WhichItemBetter)
    void DeduplicateItems(std::vector<UninstallItem>& items);

    // CInstallLocationFinder::FindInstallLocation
    static void FindInstallLocation(UninstallItem& item);
    static std::wstring ExtractExecutableFromCommand(const std::wstring& cmdLine);

    // Date resolution (CUninstallRegData::LoadDate / tryToGetBetterInstallDateForItem)
    static void ResolveInstallDate(UninstallItem& item, const FILETIME& regKeyWriteTime);

    // CUninstaller::FindTraced (detect orphaned entries)
    static void DetectTracedStatus(UninstallItem& item);

    // MetroAppsLoader::loadMetroApps
    void LoadMetroApps(std::vector<UninstallItem>& outItems);
    static void ParseAppxManifest(const std::wstring& rootFolder, UninstallItem& item, std::wstring& logoRelPathOut);
    static std::wstring ResolveScaledLogoFile(const std::wstring& rootFolder, const std::wstring& logoRelPath);

    // CFindIconJob::extractIcon
    static HICON ResolveApplicationIcon(const UninstallItem& item, int desiredPx);
};

} // namespace TN
