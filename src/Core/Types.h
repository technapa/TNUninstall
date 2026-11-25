#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <tlhelp32.h>
#include <unknwn.h>
#include <gdiplus.h>

#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <set>
#include <algorithm>
#include <mutex>
#include <atomic>
#include <thread>
#include <functional>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <cstdint>

namespace TN {

enum class AppCategory {
    DesktopApp = 0,
    StoreApp   = 1
};

enum class TraceKind {
    Directory = 0,
    File,
    Shortcut,
    RegistryKey,
    RegistryValue,
    MsiTrace,
    MetroTrace
};

enum class ScannerKind {
    NormalScanner = 0,
    MsiScanner,
    MetroScanner,
    CustomRuleScanner
};

struct UninstallItem {
    std::wstring id;                    // Unique key (e.g. Registry path or PackageFullName)
    AppCategory  category = AppCategory::DesktopApp;

    std::wstring displayName;
    std::wstring publisher;
    std::wstring displayVersion;
    std::wstring installDateIso;        // YYYY-MM-DD
    uint32_t     installDateSortable = 0; // YYYYMMDD

    std::wstring installLocation;
    std::wstring installSource;
    std::wstring uninstallString;
    std::wstring quietUninstallString;
    std::wstring modifyPath;
    std::wstring displayIconPath;
    std::wstring helpLink;
    std::wstring urlInfoAbout;

    // Registry origin
    HKEY         regRoot = HKEY_LOCAL_MACHINE;
    std::wstring regSubKey;
    std::wstring regKeyName;
    REGSAM       regWow64Flag = KEY_WOW64_64KEY;

    // Windows Store / UWP specific
    std::wstring packageFullName;
    std::wstring packageFamilyName;

    // Capabilities & flags
    bool         is64Bit = true;
    bool         isMsi = false;
    bool         noModify = false;
    bool         noRemove = false;
    bool         isTracedOnly = false;  // Orphaned / broken entry (FindTraced)
    std::wstring msiProductCode;        // {GUID}
    std::wstring msiPackedGuid;         // 32-char packed MSI GUID

    // Size & Icon state
    uint64_t     sizeBytes = 0;
    bool         sizeCalculated = false;
    int          iconIndex = -1;
    HICON        hLargeIcon = nullptr;
};

struct LeftoverTraceItem {
    TraceKind    kind = TraceKind::File;
    ScannerKind  scanner = ScannerKind::NormalScanner;
    std::wstring displayPath;           // Full file path or HKLM\... registry path
    std::wstring subDetail;             // Value name or reason description
    std::wstring scannerLabel;          // e.g. "CScannerNormal", "CScannerMSI"
    HKEY         regRoot = nullptr;
    std::wstring regSubKey;
    std::wstring regValueName;
    REGSAM       regWow64Flag = KEY_WOW64_64KEY;
    uint64_t     sizeBytes = 0;
    bool         checked = true;
};

struct RunningProcessInfo {
    DWORD        pid = 0;
    DWORD        parentPid = 0;
    std::wstring exeName;
    std::wstring fullPath;
    FILETIME     creationTime = {0, 0};
};

// String Utilities
inline std::wstring Trim(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n' || s[start] == L'\0')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n' || s[end - 1] == L'\0')) {
        --end;
    }
    return s.substr(start, end - start);
}

inline std::wstring TrimQuotes(const std::wstring& s) {
    std::wstring t = Trim(s);
    if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') {
        return Trim(t.substr(1, t.size() - 2));
    }
    return t;
}

inline std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)::towlower(c); });
    return s;
}

inline std::wstring ExpandEnvStrings(const std::wstring& input) {
    if (input.find(L'%') == std::wstring::npos) return input;
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD len = ::ExpandEnvironmentStringsW(input.c_str(), buf, (DWORD)(sizeof(buf) / sizeof(wchar_t)));
    if (len > 0 && len < (sizeof(buf) / sizeof(wchar_t))) {
        return std::wstring(buf);
    }
    return input;
}

inline std::wstring NormalizeDirPath(const std::wstring& rawPath) {
    std::wstring p = TrimQuotes(ExpandEnvStrings(rawPath));
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) {
        if (p.size() == 3 && p[1] == L':') break;
        p.pop_back();
    }
    return p;
}

// True when lowPath equals lowDir or lies inside it (directory-boundary aware, both already lower-cased)
inline bool LowPathIsUnder(const std::wstring& lowPath, const std::wstring& lowDir) {
    if (lowDir.empty() || lowPath.size() < lowDir.size()) return false;
    if (lowPath.compare(0, lowDir.size(), lowDir) != 0) return false;
    return lowPath.size() == lowDir.size() || lowPath[lowDir.size()] == L'\\' || lowDir.back() == L'\\';
}

// True when lowText contains a reference to lowDir followed by a path boundary (\, quote, space, comma or end)
inline bool LowTextReferencesDir(const std::wstring& lowText, const std::wstring& lowDir) {
    if (lowDir.empty()) return false;
    size_t pos = 0;
    while ((pos = lowText.find(lowDir, pos)) != std::wstring::npos) {
        size_t end = pos + lowDir.size();
        if (end == lowText.size()) return true;
        wchar_t c = lowText[end];
        if (c == L'\\' || c == L'"' || c == L' ' || c == L',' || c == L'/') return true;
        pos = end;
    }
    return false;
}

// Parse "#RRGGBB" or "RRGGBB" (surrounding spaces allowed) into a COLORREF
inline bool ParseHexColor(const std::wstring& raw, COLORREF& out) {
    std::wstring s = Trim(raw);
    if (!s.empty() && s[0] == L'#') s = s.substr(1);
    if (s.size() != 6) return false;
    unsigned v = 0;
    for (wchar_t c : s) {
        v <<= 4;
        if (c >= L'0' && c <= L'9') v |= (unsigned)(c - L'0');
        else if (c >= L'a' && c <= L'f') v |= (unsigned)(c - L'a' + 10);
        else if (c >= L'A' && c <= L'F') v |= (unsigned)(c - L'A' + 10);
        else return false;
    }
    out = RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
    return true;
}

inline std::wstring NormalizeHexColor(const std::wstring& raw) {
    COLORREF c = 0;
    if (!ParseHexColor(raw, c)) return L"";
    wchar_t buf[16] = {};
    swprintf_s(buf, L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return buf;
}

enum class AppLanguage {
    French  = 0,
    English = 1
};

struct AppSettings {
    // 1. Interface & Display
    AppLanguage lang              = AppLanguage::French;
    bool        darkTheme         = false;
    int         zoomPercent       = 120;   // 80 to 200
    bool        showRightDock     = true;  // Show/hide right inspector panel
    bool        showGridLines     = false; // Show/hide ListView gridlines

    // 2. Uninstaller & Safety
    bool        silentUninstall   = true;  // Prefer QuietUninstallString & silent switches
    bool        autoScanLeftovers = true;  // Automatically scan leftovers after uninstall
    bool        confirmUninstall  = true;  // Show confirmation modal before uninstalling
    bool        useRecycleBin     = true;  // Send deleted files to Recycle Bin instead of permanent delete
    bool        showSystemComps   = false; // Include SystemComponent=1 entries in program list

    // 3. System Cleaner Thresholds
    uint32_t    largeFileMinMB    = 25;    // 10, 25, 50, 100, 500 MB
    uint32_t    duplicateMinKB    = 64;    // 1, 64, 1024, 10240 KB

    // 4. Charte TN v2 contrast colors ("#RRGGBB", empty = theme default)
    std::wstring accentColor;
    std::wstring bannerColor;

    static AppSettings& Instance() {
        static AppSettings inst;
        return inst;
    }

    static std::wstring GetSettingsFilePath() {
        wchar_t appData[MAX_PATH] = {};
        if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
            std::wstring dir = std::wstring(appData) + L"\\TNUninstaller";
            ::CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\Settings.ini";
        }
        return L"Settings.ini";
    }

    void Load() {
        std::wstring ini = GetSettingsFilePath();
        lang              = (::GetPrivateProfileIntW(L"UI", L"Language", 0, ini.c_str()) == 1) ? AppLanguage::English : AppLanguage::French;
        darkTheme         = (::GetPrivateProfileIntW(L"UI", L"DarkTheme", 0, ini.c_str()) != 0);
        zoomPercent       = ::GetPrivateProfileIntW(L"UI", L"ZoomPercent", 120, ini.c_str());
        if (zoomPercent < 80)  zoomPercent = 80;
        if (zoomPercent > 200) zoomPercent = 200;
        showRightDock     = (::GetPrivateProfileIntW(L"UI", L"ShowRightDock", 1, ini.c_str()) != 0);
        showGridLines     = (::GetPrivateProfileIntW(L"UI", L"ShowGridLines", 0, ini.c_str()) != 0);

        silentUninstall   = (::GetPrivateProfileIntW(L"Engine", L"SilentUninstall", 1, ini.c_str()) != 0);
        autoScanLeftovers = (::GetPrivateProfileIntW(L"Engine", L"AutoScanLeftovers", 1, ini.c_str()) != 0);
        confirmUninstall  = (::GetPrivateProfileIntW(L"Engine", L"ConfirmUninstall", 1, ini.c_str()) != 0);
        useRecycleBin     = (::GetPrivateProfileIntW(L"Engine", L"UseRecycleBin", 1, ini.c_str()) != 0);
        showSystemComps   = (::GetPrivateProfileIntW(L"Engine", L"ShowSystemComps", 0, ini.c_str()) != 0);

        largeFileMinMB    = (uint32_t)::GetPrivateProfileIntW(L"Cleaner", L"LargeFileMinMB", 25, ini.c_str());
        if (largeFileMinMB < 5) largeFileMinMB = 25;
        duplicateMinKB    = (uint32_t)::GetPrivateProfileIntW(L"Cleaner", L"DuplicateMinKB", 64, ini.c_str());
        if (duplicateMinKB < 1) duplicateMinKB = 64;

        auto readHex = [&](const wchar_t* key) {
            wchar_t buf[32] = {};
            ::GetPrivateProfileStringW(L"UI", key, L"", buf, 32, ini.c_str());
            COLORREF c = 0;
            return ParseHexColor(buf, c) ? NormalizeHexColor(buf) : std::wstring();
        };
        accentColor = readHex(L"AccentColor");
        bannerColor = readHex(L"BannerColor");
    }

    void Save() const {
        std::wstring ini = GetSettingsFilePath();
        auto writeInt = [&](const wchar_t* sec, const wchar_t* key, int val) {
            std::wstring s = std::to_wstring(val);
            ::WritePrivateProfileStringW(sec, key, s.c_str(), ini.c_str());
        };
        writeInt(L"UI", L"Language",        lang == AppLanguage::English ? 1 : 0);
        writeInt(L"UI", L"DarkTheme",       darkTheme ? 1 : 0);
        writeInt(L"UI", L"ZoomPercent",     zoomPercent);
        writeInt(L"UI", L"ShowRightDock",   showRightDock ? 1 : 0);
        writeInt(L"UI", L"ShowGridLines",   showGridLines ? 1 : 0);

        writeInt(L"Engine", L"SilentUninstall",   silentUninstall ? 1 : 0);
        writeInt(L"Engine", L"AutoScanLeftovers", autoScanLeftovers ? 1 : 0);
        writeInt(L"Engine", L"ConfirmUninstall",  confirmUninstall ? 1 : 0);
        writeInt(L"Engine", L"UseRecycleBin",     useRecycleBin ? 1 : 0);
        writeInt(L"Engine", L"ShowSystemComps",   showSystemComps ? 1 : 0);

        writeInt(L"Cleaner", L"LargeFileMinMB", (int)largeFileMinMB);
        writeInt(L"Cleaner", L"DuplicateMinKB", (int)duplicateMinKB);

        ::WritePrivateProfileStringW(L"UI", L"AccentColor", accentColor.c_str(), ini.c_str());
        ::WritePrivateProfileStringW(L"UI", L"BannerColor", bannerColor.c_str(), ini.c_str());
    }
};

inline const wchar_t* TR(const wchar_t* fr, const wchar_t* en) {
    return (AppSettings::Instance().lang == AppLanguage::English) ? en : fr;
}

inline std::wstring TRS(const wchar_t* fr, const wchar_t* en) {
    return (AppSettings::Instance().lang == AppLanguage::English) ? std::wstring(en) : std::wstring(fr);
}

inline bool MovePathToRecycleBin(const std::wstring& path) {
    if (path.empty()) return false;
    std::wstring dblPath = path;
    dblPath.push_back(L'\0');
    dblPath.push_back(L'\0');
    SHFILEOPSTRUCTW shfo = {};
    shfo.wFunc  = FO_DELETE;
    shfo.pFrom  = dblPath.c_str();
    shfo.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    return (::SHFileOperationW(&shfo) == 0 && !shfo.fAnyOperationsAborted);
}

inline std::wstring FormatBytes(uint64_t bytes) {
    if (bytes == 0) return L"\u2014";
    bool en = (AppSettings::Instance().lang == AppLanguage::English);
    wchar_t buf[64] = {};
    const double kb = 1024.0;
    const double mb = kb * 1024.0;
    const double gb = mb * 1024.0;
    if (bytes >= (uint64_t)gb) {
        swprintf_s(buf, en ? L"%.2f GB" : L"%.2f Go", (double)bytes / gb);
    } else if (bytes >= (uint64_t)mb) {
        swprintf_s(buf, en ? L"%.1f MB" : L"%.1f Mo", (double)bytes / mb);
    } else if (bytes >= (uint64_t)kb) {
        swprintf_s(buf, en ? L"%.0f KB" : L"%.0f Ko", (double)bytes / kb);
    } else {
        swprintf_s(buf, en ? L"%llu B" : L"%llu o", (unsigned long long)bytes);
    }
    return buf;
}

// Convert standard MSI GUID "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" to 32-char Packed GUID
inline std::wstring ConvertMsiGuidToPacked(const std::wstring& guid) {
    std::wstring g = Trim(guid);
    if (g.size() != 38 || g.front() != L'{' || g.back() != L'}') return L"";
    if (g[9] != L'-' || g[14] != L'-' || g[19] != L'-' || g[24] != L'-') return L"";

    auto rev = [&](size_t pos, size_t len) {
        std::wstring sub = g.substr(pos, len);
        std::reverse(sub.begin(), sub.end());
        return sub;
    };

    std::wstring packed;
    packed.reserve(32);
    packed += rev(1, 8);
    packed += rev(10, 4);
    packed += rev(15, 4);
    packed += rev(20, 2);
    packed += rev(22, 2);
    for (size_t i = 25; i < 37; i += 2) {
        packed += rev(i, 2);
    }
    for (auto& c : packed) c = (wchar_t)::towupper(c);
    return packed;
}

// Convert 32-char Packed GUID to standard "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}"
inline std::wstring ConvertPackedToMsiGuid(const std::wstring& packed) {
    if (packed.size() != 32) return L"";
    auto rev = [&](size_t pos, size_t len) {
        std::wstring sub = packed.substr(pos, len);
        std::reverse(sub.begin(), sub.end());
        return sub;
    };
    std::wstring g = L"{";
    g += rev(0, 8) + L"-";
    g += rev(8, 4) + L"-";
    g += rev(12, 4) + L"-";
    g += rev(16, 2) + rev(18, 2) + L"-";
    for (size_t i = 20; i < 32; i += 2) {
        g += rev(i, 2);
    }
    g += L"}";
    for (auto& c : g) c = (wchar_t)::towupper(c);
    return g;
}

inline std::wstring GetRootKeyShortName(HKEY root) {
    if (root == HKEY_LOCAL_MACHINE) return L"HKLM";
    if (root == HKEY_CURRENT_USER)  return L"HKCU";
    if (root == HKEY_CLASSES_ROOT)  return L"HKCR";
    if (root == HKEY_USERS)         return L"HKU";
    return L"HKLM";
}

inline std::wstring GetRootKeyFullName(HKEY root) {
    if (root == HKEY_LOCAL_MACHINE) return L"HKEY_LOCAL_MACHINE";
    if (root == HKEY_CURRENT_USER)  return L"HKEY_CURRENT_USER";
    if (root == HKEY_CLASSES_ROOT)  return L"HKEY_CLASSES_ROOT";
    if (root == HKEY_USERS)         return L"HKEY_USERS";
    return L"HKEY_LOCAL_MACHINE";
}

} // namespace TN
