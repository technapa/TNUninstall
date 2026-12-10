#include "WizardScanner.h"
#include "UninstallerEngine.h"
#include "../Core/SafeDelete.h"

namespace TN {

namespace {

bool PathExistsAny(const std::wstring& path, bool& isDirOut) {
    if (path.empty()) return false;
    DWORD attr = ::GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return false;
    isDirOut = ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
    return true;
}

bool RegKeyExists(HKEY root, const std::wstring& subKey, REGSAM wow64Flag) {
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_READ | wow64Flag, &hKey) == ERROR_SUCCESS) {
        ::RegCloseKey(hKey);
        return true;
    }
    return false;
}

bool IsGenericStopWord(const std::wstring& lowWord) {
    static const std::set<std::wstring> stopWords = {
        L"microsoft", L"windows", L"corporation", L"corp", L"inc", L"ltd", L"llc", L"gmbh",
        L"software", L"system", L"systems", L"common", L"files", L"program", L"programs",
        L"application", L"applications", L"app", L"apps", L"client", L"server", L"service",
        L"services", L"update", L"updater", L"setup", L"install", L"installer", L"driver",
        L"drivers", L"runtime", L"redistributable", L"package", L"packages", L"default",
        L"user", L"users", L"public", L"local", L"roaming", L"temp", L"classes", L"currentversion",
        L"policies", L"internet", L"explorer", L"shell", L"desktop", L"start", L"menu"
    };
    return lowWord.size() < 4 || stopWords.count(lowWord) > 0;
}

// Security (S-07): a name used to build a path must be ONE plain segment.
// Rejects separators, "..", names made only of dots/spaces and names ending with a dot
// or a space (Windows trims those, so "X..." would designate the parent folder).
bool IsSafePathSegment(const std::wstring& s) {
    if (s.empty()) return false;
    if (s.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) return false;
    if (s.find(L"..") != std::wstring::npos) return false;
    if (s.back() == L'.' || s.back() == L' ') return false;
    if (s.find_first_not_of(L". ") == std::wstring::npos) return false;
    return true;
}

// Security (S-07): registry key names directly under SOFTWARE (or under a publisher key)
// that hold data for many programs and must never be offered for deletion.
bool IsReservedRegistryName(const std::wstring& lowName) {
    static const std::set<std::wstring> reserved = {
        L"wow6432node", L"wow64", L"classes", L"microsoft", L"policies", L"clients",
        L"registeredapplications", L"odbc", L"windows", L"currentversion", L"uninstall",
        L"appdatalow", L"defaultusersettings", L"partner", L"oem", L"description",
        L"intel", L"nvidia corporation", L"google", L"apple inc.", L"apple computer, inc.",
        L"adobe", L"oracle", L"python", L"javasoft", L"khronos", L"macromedia"
    };
    return reserved.count(lowName) > 0;
}

// Security (S-07): back up a registry key to a .reg file before deleting it (or one of its
// values). Files go to %APPDATA%\TNUninstaller\Backups\<date-time>\. Returns false if the
// backup could not be written: the caller then keeps the key.
bool BackupRegistryKey(HKEY root, const std::wstring& subKey, REGSAM wowFlag) {
    static std::wstring sessionDir;
    static int counter = 0;
    if (sessionDir.empty()) {
        std::wstring base = ExpandEnvStrings(L"%APPDATA%");
        if (base.empty() || base.find(L'%') != std::wstring::npos) return false;
        SYSTEMTIME stNow = {};
        ::GetLocalTime(&stNow);
        wchar_t stamp[32] = {};
        swprintf_s(stamp, L"%04u%02u%02u-%02u%02u%02u", stNow.wYear, stNow.wMonth, stNow.wDay, stNow.wHour, stNow.wMinute, stNow.wSecond);
        std::wstring d1 = base + L"\\TNUninstaller";
        std::wstring d2 = d1 + L"\\Backups";
        std::wstring d3 = d2 + L"\\" + stamp;
        ::CreateDirectoryW(d1.c_str(), nullptr);
        ::CreateDirectoryW(d2.c_str(), nullptr);
        ::CreateDirectoryW(d3.c_str(), nullptr);
        DWORD a = ::GetFileAttributesW(d3.c_str());
        if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return false;
        sessionDir = d3;
    }
    std::wstring rootName = GetRootKeyShortName(root);
    if (rootName.empty() || subKey.empty() || subKey.find(L'"') != std::wstring::npos) return false;

    wchar_t num[16] = {};
    swprintf_s(num, L"%04d", ++counter);
    std::wstring file = sessionDir + L"\\" + num + L".reg";
    std::wstring regExe = SystemToolPath(L"reg.exe", true);
    std::wstring cmd = L"\"" + regExe + L"\" export \"" + rootName + L"\\" + subKey + L"\" \"" + file + L"\" /y " +
                       (wowFlag == KEY_WOW64_32KEY ? L"/reg:32" : L"/reg:64");

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    wchar_t sysDir[MAX_PATH] = {};
    UINT n = ::GetSystemDirectoryW(sysDir, MAX_PATH);
    if (!::CreateProcessW(regExe.c_str(), buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                          (n > 0 && n < MAX_PATH) ? sysDir : nullptr, &si, &pi)) {
        return false;
    }
    DWORD code = 1;
    if (::WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0) {
        ::GetExitCodeProcess(pi.hProcess, &code);
    } else {
        ::TerminateProcess(pi.hProcess, 1);
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return code == 0 && ::GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring StripVersionAndArchSuffix(const std::wstring& name) {
    std::wstring s = Trim(name);
    // Remove parenthetical suffixes like (x64), (64-bit), (remove only)
    size_t p = s.find(L'(');
    if (p != std::wstring::npos && p > 3) {
        s = Trim(s.substr(0, p));
    }
    // Remove trailing version numbers (e.g. "AppName 2.4.1")
    while (!s.empty() && (iswdigit(s.back()) || s.back() == L'.' || s.back() == L' ' || s.back() == L'-' || s.back() == L'v' || s.back() == L'V')) {
        if ((s.back() == L'v' || s.back() == L'V') && s.size() > 2 && s[s.size() - 2] != L' ') {
            break;
        }
        s.pop_back();
    }
    return Trim(s);
}

bool IsSafeDeleteTarget(const std::wstring& finalPath) {
    return !UninstallerEngine::IsSystemOrSharedFolder(finalPath);
}

bool IsSafeFileTarget(const std::wstring& finalPath) {
    std::wstring low = ToLower(finalPath);
    return low.size() > 3 && low.find(L":\\") == 1 && !UninstallerEngine::IsProtectedLowPath(low);
}

void AddStats(RemovalSummary& summary, const SafeDeleteStats& st) {
    summary.filesDeleted       += st.files;
    summary.dirsDeleted        += st.dirs;
    summary.errorsCount        += st.errors;
    summary.scheduledForReboot += st.rebootScheduled;
}

// Security (F-1): handle-based deletion. The real path of the opened folder is checked
// again, and nothing inside can be swapped for a link while it is being deleted.
bool DeleteDirectoryRecursive(const std::wstring& dirPath, RemovalSummary& summary) {
    SafeDeleteStats st;
    bool ok = SafeDeleteTree(dirPath, true, st, IsSafeDeleteTarget);
    AddStats(summary, st);
    if (!ok && st.rebootScheduled > 0) {
        // Locked files left inside: the (now nearly empty) folder goes at next reboot
        if (::MoveFileExW(dirPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) ++summary.scheduledForReboot;
    }
    return ok;
}

// Security (F-1 / F-2): a file trace is re-checked from its open handle and deleted through it.
void DeleteFileTrace(const std::wstring& path, RemovalSummary& summary) {
    SafeDeleteStats st;
    if (SafeDeleteSingleFile(path, st, IsSafeFileTarget)) {
        AddStats(summary, st);
        return;
    }
    DWORD err = ::GetLastError();
    // In use: plain files only, and only if the path still passes the check
    DWORD attr = ::GetFileAttributesW(path.c_str());
    if (st.errors > 0 && attr != INVALID_FILE_ATTRIBUTES &&
        (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
        IsSafeFileTarget(CanonicalizePath(path)) &&
        ::MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) {
        --st.errors;
        ++st.rebootScheduled;
    }
    (void)err;
    AddStats(summary, st);
}

} // anonymous namespace

std::vector<AppToken> WizardScanner::BuildSafeTokens(const UninstallItem& item) {
    std::vector<AppToken> tokens;
    auto addToken = [&](const std::wstring& text, bool strong) {
        std::wstring clean = Trim(text);
        if (clean.empty() || IsGenericStopWord(ToLower(clean))) return;
        if (!IsSafePathSegment(clean)) return; // not a single plain path segment (S-07)
        if (IsReservedRegistryName(ToLower(clean))) return; // folder/key shared by many programs (S-07)
        for (auto& t : tokens) {
            if (::_wcsicmp(t.text.c_str(), clean.c_str()) == 0) {
                t.strong = t.strong || strong;
                return;
            }
        }
        tokens.push_back({ clean, strong });
    };

    // Full display name (minus a trailing "(x64)"-style suffix) is specific -> strong
    std::wstring fullName = Trim(item.displayName);
    size_t paren = fullName.find(L'(');
    if (paren != std::wstring::npos && paren > 3) fullName = Trim(fullName.substr(0, paren));
    addToken(fullName, true);

    // Same name without its version number may be shared by other versions/products -> weak
    std::wstring stripped = StripVersionAndArchSuffix(item.displayName);
    if (::_wcsicmp(stripped.c_str(), fullName.c_str()) != 0) addToken(stripped, false);

    // Last segment of the app's own install folder -> strong
    if (!item.installLocation.empty() && !UninstallerEngine::IsSystemOrSharedFolder(item.installLocation)) {
        std::wstring norm = NormalizeDirPath(item.installLocation);
        size_t slash = norm.find_last_of(L"\\/");
        if (slash != std::wstring::npos && slash + 1 < norm.size()) {
            addToken(norm.substr(slash + 1), true);
        }
    }
    return tokens;
}

std::wstring WizardScanner::ResolveShortcutTarget(const std::wstring& lnkPath) {
    std::wstring target;
    IShellLinkW* psl = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl));
    if (SUCCEEDED(hr) && psl) {
        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
            if (SUCCEEDED(ppf->Load(lnkPath.c_str(), STGM_READ))) {
                wchar_t szGotPath[MAX_PATH * 2] = {};
                WIN32_FIND_DATAW wfd = {};
                if (SUCCEEDED(psl->GetPath(szGotPath, MAX_PATH * 2, &wfd, SLGP_RAWPATH))) {
                    target = ExpandEnvStrings(szGotPath);
                }
            }
            ppf->Release();
        }
        psl->Release();
    }
    return target;
}

void WizardScanner::ScanNormalFiles(
    const UninstallItem& item,
    const std::vector<AppToken>& appTokens,
    const std::atomic<bool>& cancelFlag,
    std::vector<LeftoverTraceItem>& outTraces,
    std::set<std::wstring>& seenPaths
) {
    auto addFileTrace = [&](const std::wstring& path, TraceKind kind, const std::wstring& detail, bool checked) {
        std::wstring norm = NormalizeDirPath(path);
        std::wstring low = ToLower(norm);
        if (low.size() <= 3 || seenPaths.count(low) != 0) return;

        bool isDir = false;
        if (!PathExistsAny(norm, isDir)) return;
        // Never offer a shared/system folder (Program Files, AppData, profile roots, Windows...) for deletion
        if (isDir && UninstallerEngine::IsSystemOrSharedFolder(norm)) return;

        seenPaths.insert(low);
        LeftoverTraceItem tr;
        tr.kind         = isDir ? TraceKind::Directory : kind;
        tr.scanner      = ScannerKind::NormalScanner;
        tr.scannerLabel = TR(L"Système de fichiers", L"File System");
        tr.displayPath  = norm;
        tr.subDetail    = detail;
        tr.checked      = checked;
        if (isDir) {
            tr.sizeBytes = UninstallerEngine::CalculateDirectorySize(norm, cancelFlag);
        } else {
            WIN32_FILE_ATTRIBUTE_DATA fad = {};
            if (::GetFileAttributesExW(norm.c_str(), GetFileExInfoStandard, &fad)) {
                tr.sizeBytes = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            }
        }
        outTraces.push_back(std::move(tr));
    };

    // 1. Check InstallLocation directly
    if (!item.installLocation.empty()) {
        std::wstring normLoc = NormalizeDirPath(item.installLocation);
        std::wstring lowLoc  = ToLower(normLoc);
        if (lowLoc.size() > 10 && !UninstallerEngine::IsSystemOrSharedFolder(normLoc)) {
            // Security (S-07): an install folder that is in fact the publisher's folder
            // ("C:\Program Files\NVIDIA Corporation") or a shared name is listed unchecked.
            std::wstring leaf = normLoc.substr(normLoc.find_last_of(L"\\/") + 1);
            std::wstring lowLeaf = ToLower(leaf);
            std::wstring lowPub  = ToLower(StripVersionAndArchSuffix(item.publisher));
            bool looksShared = (!lowPub.empty() && (lowLeaf == lowPub || lowLeaf == ToLower(Trim(item.publisher)))) ||
                               IsGenericStopWord(lowLeaf) || IsReservedRegistryName(lowLeaf);
            addFileTrace(normLoc, TraceKind::Directory, TR(L"Dossier d'installation résiduel", L"Leftover installation folder"), !looksShared);
        }
    }

    // 2. Scan AppData (Roaming, Local, LocalLow, Local\Programs), ProgramData, Program Files
    std::vector<std::pair<std::wstring, std::wstring>> roots = {
        { ExpandEnvStrings(L"%APPDATA%"),               L"AppData\\Roaming" },
        { ExpandEnvStrings(L"%LOCALAPPDATA%"),          L"AppData\\Local" },
        { ExpandEnvStrings(L"%LOCALAPPDATA%\\Programs"),L"AppData\\Local\\Programs" },
        { ExpandEnvStrings(L"%USERPROFILE%\\AppData\\LocalLow"), L"AppData\\LocalLow" },
        { ExpandEnvStrings(L"%PROGRAMDATA%"),           L"ProgramData" },
        { ExpandEnvStrings(L"%ProgramFiles%"),          L"Program Files" },
        { ExpandEnvStrings(L"%ProgramFiles(x86)%"),     L"Program Files (x86)" }
    };

    std::wstring cleanPub = StripVersionAndArchSuffix(item.publisher);
    bool validPub = !IsGenericStopWord(ToLower(cleanPub)) && IsSafePathSegment(cleanPub);  // S-07

    for (const auto& [rootDir, label] : roots) {
        if (cancelFlag.load() || rootDir.empty()) continue;
        for (const auto& token : appTokens) {
            addFileTrace(rootDir + L"\\" + token.text, TraceKind::Directory, TRS(L"Dossier de données (", L"Data folder (") + label + L")", token.strong);
            if (validPub) {
                addFileTrace(rootDir + L"\\" + cleanPub + L"\\" + token.text, TraceKind::Directory, TRS(L"Dossier Éditeur\\Produit (", L"Publisher\\Product folder (") + label + L")", token.strong);
            }
        }
    }

    // 3. Scan Start Menu and Desktop Shortcuts (.lnk / .url)
    std::vector<std::pair<std::wstring, std::wstring>> shortcutDirs = {
        { ExpandEnvStrings(L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs"), TR(L"Menu Démarrer (Utilisateur)", L"Start Menu (User)") },
        { ExpandEnvStrings(L"%PROGRAMDATA%\\Microsoft\\Windows\\Start Menu\\Programs"), TR(L"Menu Démarrer (Commun)", L"Start Menu (Common)") },
        { ExpandEnvStrings(L"%USERPROFILE%\\Desktop"), TR(L"Bureau (Utilisateur)", L"Desktop (User)") },
        { ExpandEnvStrings(L"%PUBLIC%\\Desktop"), TR(L"Bureau (Public)", L"Desktop (Public)") }
    };

    std::wstring lowInstallLoc = ToLower(NormalizeDirPath(item.installLocation));
    if (UninstallerEngine::IsSystemOrSharedFolder(lowInstallLoc)) lowInstallLoc.clear();

    for (const auto& [sDir, sLabel] : shortcutDirs) {
        if (cancelFlag.load() || sDir.empty()) continue;

        // Check direct subfolders in Start Menu matching appTokens
        for (const auto& token : appTokens) {
            addFileTrace(sDir + L"\\" + token.text, TraceKind::Directory, TRS(L"Dossier de raccourcis (", L"Shortcut folder (") + sLabel + L")", token.strong);
        }

        // Check .lnk files in root of Start Menu / Desktop
        std::wstring pattern = sDir + L"\\*.lnk";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                std::wstring fileName(fd.cFileName);
                std::wstring stem = fileName.substr(0, fileName.size() > 4 ? fileName.size() - 4 : fileName.size());
                std::wstring fullLnk = sDir + L"\\" + fileName;

                bool matched = false;
                bool strongMatch = false;
                for (const auto& token : appTokens) {
                    if (::_wcsicmp(stem.c_str(), token.text.c_str()) == 0) {
                        matched = true;
                        strongMatch = strongMatch || token.strong;
                    }
                }
                if (!strongMatch && !lowInstallLoc.empty() && lowInstallLoc.size() > 4) {
                    std::wstring target = ToLower(ResolveShortcutTarget(fullLnk));
                    if (!target.empty() && LowPathIsUnder(target, lowInstallLoc)) {
                        matched = true;
                        strongMatch = true;
                    }
                }
                if (matched) {
                    addFileTrace(fullLnk, TraceKind::Shortcut, TRS(L"Raccourci (", L"Shortcut (") + sLabel + L")", strongMatch);
                }
            } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());
            ::FindClose(hFind);
        }
    }
}

void WizardScanner::ScanNormalRegistry(
    const UninstallItem& item,
    const std::vector<AppToken>& appTokens,
    const std::atomic<bool>& cancelFlag,
    std::vector<LeftoverTraceItem>& outTraces,
    std::set<std::wstring>& seenPaths
) {
    auto addRegKeyTrace = [&](HKEY root, const std::wstring& subKey, REGSAM wowFlag, const std::wstring& detail, bool checked, ScannerKind scanner = ScannerKind::NormalScanner) {
        if (!RegKeyExists(root, subKey, wowFlag)) return;
        std::wstring disp = GetRootKeyShortName(root) + L"\\" + subKey;
        std::wstring low  = ToLower(disp) + (wowFlag == KEY_WOW64_32KEY ? L":32" : L":64");
        if (seenPaths.count(low) != 0) return;
        seenPaths.insert(low);

        LeftoverTraceItem tr;
        tr.kind         = (scanner == ScannerKind::MsiScanner) ? TraceKind::MsiTrace : TraceKind::RegistryKey;
        tr.scanner      = scanner;
        tr.scannerLabel = (scanner == ScannerKind::MsiScanner) ? L"Windows Installer" : TR(L"Registre Windows", L"Windows Registry");
        tr.displayPath  = disp;
        tr.subDetail    = detail;
        tr.regRoot      = root;
        tr.regSubKey    = subKey;
        tr.regWow64Flag = wowFlag;
        tr.checked      = checked;
        outTraces.push_back(std::move(tr));
    };

    auto addRegValTrace = [&](HKEY root, const std::wstring& subKey, const std::wstring& valName, REGSAM wowFlag, const std::wstring& detail) {
        std::wstring disp = GetRootKeyShortName(root) + L"\\" + subKey + L" :: " + valName;
        std::wstring low  = ToLower(disp);
        if (seenPaths.count(low) != 0) return;
        seenPaths.insert(low);

        LeftoverTraceItem tr;
        tr.kind         = TraceKind::RegistryValue;
        tr.scanner      = ScannerKind::NormalScanner;
        tr.scannerLabel = TR(L"Registre Windows", L"Windows Registry");
        tr.displayPath  = GetRootKeyShortName(root) + L"\\" + subKey;
        tr.subDetail    = detail + L" [" + valName + L"]";
        tr.regRoot      = root;
        tr.regSubKey    = subKey;
        tr.regValueName = valName;
        tr.regWow64Flag = wowFlag;
        tr.checked      = true;
        outTraces.push_back(std::move(tr));
    };

    // 1. Check original Uninstall key (still present during Force Removal or incomplete uninstall)
    if (!item.regSubKey.empty() && item.category == AppCategory::DesktopApp) {
        addRegKeyTrace(item.regRoot, item.regSubKey, item.regWow64Flag, TR(L"Entrée de désinstallation Windows", L"Windows uninstall entry"), true);
    }

    // 2. Check HKCU\Software & HKLM\SOFTWARE (64-bit & WOW6432Node)
    std::wstring cleanPub = StripVersionAndArchSuffix(item.publisher);
    bool validPub = !IsGenericStopWord(ToLower(cleanPub)) && IsSafePathSegment(cleanPub);  // S-07

    for (const auto& token : appTokens) {
        if (cancelFlag.load()) break;
        // Security (S-07): never offer shared keys (WOW6432Node, Classes, Microsoft, Policies...)
        if (IsReservedRegistryName(ToLower(token.text))) continue;
        // A key found only by its name directly under SOFTWARE is listed, but pre-checked
        // only on the user side: machine-wide keys (HKLM) are left for the user to tick.
        addRegKeyTrace(HKEY_CURRENT_USER,  L"Software\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé de configuration utilisateur (HKCU)", L"User configuration key (HKCU)"), token.strong);
        addRegKeyTrace(HKEY_LOCAL_MACHINE, L"SOFTWARE\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé de configuration machine (HKLM 64-bit)", L"Machine configuration key (HKLM 64-bit)"), false);
        addRegKeyTrace(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé de configuration machine (HKLM 32-bit)", L"Machine configuration key (HKLM 32-bit)"), false);

        if (validPub) {
            addRegKeyTrace(HKEY_CURRENT_USER,  L"Software\\" + cleanPub + L"\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé Éditeur\\Produit (HKCU)", L"Publisher\\Product key (HKCU)"), token.strong);
            addRegKeyTrace(HKEY_LOCAL_MACHINE, L"SOFTWARE\\" + cleanPub + L"\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé Éditeur\\Produit (HKLM 64-bit)", L"Publisher\\Product key (HKLM 64-bit)"), token.strong);
            addRegKeyTrace(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\" + cleanPub + L"\\" + token.text, KEY_WOW64_64KEY, TR(L"Clé Éditeur\\Produit (HKLM 32-bit)", L"Publisher\\Product key (HKLM 32-bit)"), token.strong);
        }
    }

    // 3. Check Startup Run keys, MuiCache, AppCompatFlags referencing InstallLocation
    std::wstring lowInstallLoc = ToLower(NormalizeDirPath(item.installLocation));
    if (UninstallerEngine::IsSystemOrSharedFolder(lowInstallLoc)) lowInstallLoc.clear();
    if (!lowInstallLoc.empty() && lowInstallLoc.size() > 5) {
        struct ValScanTarget {
            HKEY root;
            const wchar_t* subKey;
            const wchar_t* label;
            bool matchValueName;
        };
        const ValScanTarget targets[] = {
            { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", TR(L"Entrée de démarrage automatique (HKCU Run)", L"Startup entry (HKCU Run)"), false },
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", TR(L"Entrée de démarrage automatique (HKLM Run)", L"Startup entry (HKLM Run)"), false },
            { HKEY_CURRENT_USER,  L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache", TR(L"Cache d'icône/nom Shell (MuiCache)", L"Shell icon/name cache (MuiCache)"), true },
            { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store", TR(L"Cache de compatibilité (AppCompatFlags)", L"Compatibility cache (AppCompatFlags)"), true }
        };

        for (const auto& t : targets) {
            if (cancelFlag.load()) break;
            HKEY hKey = nullptr;
            if (::RegOpenKeyExW(t.root, t.subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) continue;

            DWORD idx = 0;
            wchar_t valName[1024] = {};
            DWORD valNameLen = 1024;
            DWORD type = 0;
            BYTE dataBuf[2048] = {};
            DWORD dataLen = sizeof(dataBuf);

            while (!cancelFlag.load()) {
                valNameLen = 1024;
                dataLen = sizeof(dataBuf);
                LSTATUS st = ::RegEnumValueW(hKey, idx, valName, &valNameLen, nullptr, &type, dataBuf, &dataLen);
                if (st == ERROR_NO_MORE_ITEMS) break;
                ++idx;
                if (st != ERROR_SUCCESS && st != ERROR_MORE_DATA) continue;

                std::wstring vName(valName, valNameLen);

                bool hit = false;
                if (t.matchValueName) {
                    if (LowTextReferencesDir(ToLower(vName), lowInstallLoc)) {
                        hit = true;
                    }
                } else if (st == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && dataLen >= sizeof(wchar_t)) {
                    std::wstring vData(reinterpret_cast<const wchar_t*>(dataBuf), dataLen / sizeof(wchar_t));
                    if (LowTextReferencesDir(ToLower(vData), lowInstallLoc)) {
                        hit = true;
                    }
                }

                if (hit) {
                    addRegValTrace(t.root, t.subKey, vName, KEY_WOW64_64KEY, t.label);
                }
            }
            ::RegCloseKey(hKey);
        }
    }
}

void WizardScanner::ScanMsiTraces(
    const UninstallItem& item,
    const std::atomic<bool>& cancelFlag,
    std::vector<LeftoverTraceItem>& outTraces,
    std::set<std::wstring>& seenPaths
) {
    if (cancelFlag.load()) return;

    auto addMsiKey = [&](HKEY root, const std::wstring& subKey, const std::wstring& detail) {
        if (!RegKeyExists(root, subKey, KEY_WOW64_64KEY)) return;
        std::wstring disp = GetRootKeyShortName(root) + L"\\" + subKey;
        std::wstring low  = ToLower(disp);
        if (seenPaths.count(low) != 0) return;
        seenPaths.insert(low);

        LeftoverTraceItem tr;
        tr.kind         = TraceKind::MsiTrace;
        tr.scanner      = ScannerKind::MsiScanner;
        tr.scannerLabel = L"Windows Installer";
        tr.displayPath  = disp;
        tr.subDetail    = detail;
        tr.regRoot      = root;
        tr.regSubKey    = subKey;
        tr.regWow64Flag = KEY_WOW64_64KEY;
        tr.checked      = true;
        outTraces.push_back(std::move(tr));
    };

    if (!item.msiPackedGuid.empty()) {
        const std::wstring& pk = item.msiPackedGuid;
        addMsiKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\UserData\\S-1-5-18\\Products\\" + pk,
                  TR(L"Base Windows Installer (UserData Products)", L"Windows Installer database (UserData Products)"));
        addMsiKey(HKEY_CLASSES_ROOT, L"Installer\\Products\\" + pk,
                  TR(L"Classe Windows Installer (HKCR Products)", L"Windows Installer class (HKCR Products)"));
        addMsiKey(HKEY_CLASSES_ROOT, L"Installer\\Features\\" + pk,
                  TR(L"Fonctionnalités Windows Installer (HKCR Features)", L"Windows Installer features (HKCR Features)"));
    }

    // Check HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\Folders for InstallLocation
    std::wstring lowLoc = ToLower(NormalizeDirPath(item.installLocation));
    if (UninstallerEngine::IsSystemOrSharedFolder(lowLoc)) lowLoc.clear();
    if (!lowLoc.empty() && lowLoc.size() > 5) {
        const wchar_t* foldersKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\Folders";
        HKEY hKey = nullptr;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, foldersKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
            DWORD idx = 0;
            wchar_t valName[1024] = {};
            DWORD valLen = 1024;
            while (!cancelFlag.load()) {
                valLen = 1024;
                LSTATUS st = ::RegEnumValueW(hKey, idx, valName, &valLen, nullptr, nullptr, nullptr, nullptr);
                if (st == ERROR_NO_MORE_ITEMS) break;
                ++idx;
                if (st != ERROR_SUCCESS) continue;
                std::wstring vName(valName, valLen);
                if (LowPathIsUnder(ToLower(NormalizeDirPath(vName)), lowLoc)) {
                    LeftoverTraceItem tr;
                    tr.kind         = TraceKind::MsiTrace;
                    tr.scanner      = ScannerKind::MsiScanner;
                    tr.scannerLabel = L"Windows Installer";
                    tr.displayPath  = L"HKLM\\" + std::wstring(foldersKey);
                    tr.subDetail    = TRS(L"Référence de dossier MSI [", L"MSI folder reference [") + vName + L"]";
                    tr.regRoot      = HKEY_LOCAL_MACHINE;
                    tr.regSubKey    = foldersKey;
                    tr.regValueName = vName;
                    tr.regWow64Flag = KEY_WOW64_64KEY;
                    tr.checked      = true;
                    outTraces.push_back(std::move(tr));
                }
            }
            ::RegCloseKey(hKey);
        }
    }
}

void WizardScanner::ScanMetroTraces(
    const UninstallItem& item,
    const std::atomic<bool>& cancelFlag,
    std::vector<LeftoverTraceItem>& outTraces,
    std::set<std::wstring>& seenPaths
) {
    if (cancelFlag.load() || item.category != AppCategory::StoreApp) return;

    if (!item.packageFamilyName.empty()) {
        std::wstring pkgDataDir = ExpandEnvStrings(L"%LOCALAPPDATA%\\Packages\\") + item.packageFamilyName;
        bool isDir = false;
        if (PathExistsAny(pkgDataDir, isDir) && isDir) {
            std::wstring low = ToLower(pkgDataDir);
            if (seenPaths.count(low) == 0) {
                seenPaths.insert(low);
                LeftoverTraceItem tr;
                tr.kind         = TraceKind::MetroTrace;
                tr.scanner      = ScannerKind::MetroScanner;
                tr.scannerLabel = L"Windows Store";
                tr.displayPath  = pkgDataDir;
                tr.subDetail    = TR(L"Conteneur de données locales UWP (LocalAppData\\Packages)", L"UWP local data container (LocalAppData\\Packages)");
                tr.sizeBytes    = UninstallerEngine::CalculateDirectorySize(pkgDataDir, cancelFlag);
                tr.checked      = true;
                outTraces.push_back(std::move(tr));
            }
        }
    }
}

void WizardScanner::ScanCustomRules(
    const UninstallItem& item,
    const std::atomic<bool>& cancelFlag,
    std::vector<LeftoverTraceItem>& outTraces,
    std::set<std::wstring>& seenPaths
) {
    if (cancelFlag.load() || item.installLocation.empty()) return;

    // Check HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths for any exe inside InstallLocation
    std::wstring lowLoc = ToLower(NormalizeDirPath(item.installLocation));
    if (lowLoc.size() <= 5 || UninstallerEngine::IsSystemOrSharedFolder(lowLoc)) return;

    const wchar_t* appPathsKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths";
    HKEY hAppPaths = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, appPathsKey, 0, KEY_READ | KEY_WOW64_64KEY, &hAppPaths) == ERROR_SUCCESS) {
        DWORD idx = 0;
        wchar_t subName[512] = {};
        DWORD subLen = 512;
        while (::RegEnumKeyExW(hAppPaths, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            ++idx;
            std::wstring exeKey(subName, subLen);
            subLen = 512;

            HKEY hSub = nullptr;
            if (::RegOpenKeyExW(hAppPaths, exeKey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hSub) == ERROR_SUCCESS) {
                DWORD type = 0;
                wchar_t defVal[MAX_PATH * 2] = {};
                DWORD cb = sizeof(defVal) - sizeof(wchar_t); // keep the last wchar_t as a guaranteed terminator
                if (::RegQueryValueExW(hSub, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(defVal), &cb) == ERROR_SUCCESS &&
                    (type == REG_SZ || type == REG_EXPAND_SZ)) {
                    std::wstring valStr = ToLower(TrimQuotes(ExpandEnvStrings(defVal)));
                    if (LowPathIsUnder(valStr, lowLoc)) {
                        std::wstring fullSub = std::wstring(appPathsKey) + L"\\" + exeKey;
                        std::wstring disp = L"HKLM\\" + fullSub;
                        if (seenPaths.count(ToLower(disp)) == 0) {
                            seenPaths.insert(ToLower(disp));
                            LeftoverTraceItem tr;
                            tr.kind         = TraceKind::RegistryKey;
                            tr.scanner      = ScannerKind::CustomRuleScanner;
                            tr.scannerLabel = TR(L"Registre Windows", L"Windows Registry");
                            tr.displayPath  = disp;
                            tr.subDetail    = TR(L"Chemin d'application enregistré (App Paths)", L"Registered application path (App Paths)");
                            tr.regRoot      = HKEY_LOCAL_MACHINE;
                            tr.regSubKey    = fullSub;
                            tr.regWow64Flag = KEY_WOW64_64KEY;
                            tr.checked      = true;
                            outTraces.push_back(std::move(tr));
                        }
                    }
                }
                ::RegCloseKey(hSub);
            }
        }
        ::RegCloseKey(hAppPaths);
    }
}

std::vector<LeftoverTraceItem> WizardScanner::ScanAllLeftovers(
    const UninstallItem& item,
    const std::atomic<bool>& cancelFlag
) {
    std::vector<LeftoverTraceItem> traces;
    std::set<std::wstring> seenPaths;

    auto tokens = BuildSafeTokens(item);

    // 1. CScannerNormal (Files & Registry)
    ScanNormalFiles(item, tokens, cancelFlag, traces, seenPaths);
    ScanNormalRegistry(item, tokens, cancelFlag, traces, seenPaths);

    // 2. CScannerMSI
    ScanMsiTraces(item, cancelFlag, traces, seenPaths);

    // 3. CScannerMetro
    ScanMetroTraces(item, cancelFlag, traces, seenPaths);

    // 4. CScannerCustomRules
    ScanCustomRules(item, cancelFlag, traces, seenPaths);

    return traces;
}

RemovalSummary WizardScanner::DeleteSelectedTraces(const std::vector<LeftoverTraceItem>& traces, bool forcePermanent) {
    RemovalSummary summary;
    const bool useRecycle = AppSettings::Instance().useRecycleBin && !forcePermanent;

    for (size_t idx = 0; idx < traces.size(); ++idx) {
        const auto& tr = traces[idx];
        if (!tr.checked) continue;

        if (tr.kind == TraceKind::Directory || tr.kind == TraceKind::MetroTrace) {
            // Re-check right before deleting: the folder may have been swapped since the scan
            if (UninstallerEngine::IsSystemOrSharedFolder(tr.displayPath)) {
                ++summary.errorsCount;
                continue;
            }
            DWORD dirAttr = ::GetFileAttributesW(tr.displayPath.c_str());
            bool isLink = dirAttr != INVALID_FILE_ATTRIBUTES && (dirAttr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (!isLink && useRecycle) {
                // Security (S-08): if the Recycle Bin refuses, keep the folder and let the user decide.
                if (MovePathToRecycleBin(tr.displayPath)) {
                    ++summary.dirsDeleted;
                } else if (::GetFileAttributesW(tr.displayPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    summary.recycleRefused.push_back(idx);
                }
            } else {
                DeleteDirectoryRecursive(tr.displayPath, summary);
            }
        } else if (tr.kind == TraceKind::File || tr.kind == TraceKind::Shortcut) {
            // Security (F-2): re-check a file trace right before deleting it, like folders
            if (!IsSafeFileTarget(CanonicalizePath(tr.displayPath))) {
                ++summary.errorsCount;
                continue;
            }
            if (useRecycle) {
                if (MovePathToRecycleBin(tr.displayPath)) {
                    ++summary.filesDeleted;
                } else if (::GetFileAttributesW(tr.displayPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    summary.recycleRefused.push_back(idx);
                }
            } else {
                DeleteFileTrace(tr.displayPath, summary);
            }
        } else if (tr.kind == TraceKind::RegistryValue || (!tr.regValueName.empty() && tr.kind == TraceKind::MsiTrace)) {
            if (!BackupRegistryKey(tr.regRoot, tr.regSubKey, tr.regWow64Flag)) {
                ++summary.errorsCount;  // no backup, no delete (S-07)
                continue;
            }
            HKEY hKey = nullptr;
            if (::RegOpenKeyExW(tr.regRoot, tr.regSubKey.c_str(), 0, KEY_SET_VALUE | tr.regWow64Flag, &hKey) == ERROR_SUCCESS) {
                if (::RegDeleteValueW(hKey, tr.regValueName.c_str()) == ERROR_SUCCESS) {
                    ++summary.regItemsDeleted;
                } else {
                    ++summary.errorsCount;
                }
                ::RegCloseKey(hKey);
            } else {
                ++summary.errorsCount;
            }
        } else if (tr.kind == TraceKind::RegistryKey || tr.kind == TraceKind::MsiTrace) {
            if (!BackupRegistryKey(tr.regRoot, tr.regSubKey, tr.regWow64Flag)) {
                ++summary.errorsCount;  // no backup, no delete (S-07)
                continue;
            }
            size_t slash = tr.regSubKey.find_last_of(L'\\');
            if (slash != std::wstring::npos) {
                std::wstring parentSub = tr.regSubKey.substr(0, slash);
                std::wstring childName = tr.regSubKey.substr(slash + 1);
                HKEY hParent = nullptr;
                if (::RegOpenKeyExW(tr.regRoot, parentSub.c_str(), 0, DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | tr.regWow64Flag, &hParent) == ERROR_SUCCESS) {
                    if (::RegDeleteTreeW(hParent, childName.c_str()) == ERROR_SUCCESS) {
                        ++summary.regItemsDeleted;
                    } else {
                        ++summary.errorsCount;
                    }
                    ::RegCloseKey(hParent);
                } else {
                    ++summary.errorsCount;
                }
            }
        }
    }

    return summary;
}

} // namespace TN
