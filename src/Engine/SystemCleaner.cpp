#include "SystemCleaner.h"

namespace TN {

namespace {

bool DirExists(const std::wstring& p) {
    if (p.empty()) return false;
    DWORD attr = ::GetFileAttributesW(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

bool FileExistsSimple(const std::wstring& p) {
    if (p.empty()) return false;
    DWORD attr = ::GetFileAttributesW(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

void MeasureDirectory(const std::wstring& dirPath, const std::atomic<bool>& cancelFlag, uint64_t& outBytes, uint32_t& outFiles) {
    outBytes = 0;
    outFiles = 0;
    if (!DirExists(dirPath)) return;
    DWORD rootAttr = ::GetFileAttributesW(dirPath.c_str());
    if (rootAttr != INVALID_FILE_ATTRIBUTES && (rootAttr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return; // see DeleteDirectoryContents

    std::vector<std::wstring> stack;
    stack.push_back(NormalizeDirPath(dirPath));
    size_t visited = 0;

    while (!stack.empty() && !cancelFlag.load() && visited < 5000) {
        std::wstring cur = std::move(stack.back());
        stack.pop_back();
        ++visited;

        std::wstring pattern = cur + L"\\*";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) {
                continue;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;

            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                stack.push_back(cur + L"\\" + fd.cFileName);
            } else {
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                outBytes += sz;
                ++outFiles;
            }
        } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());

        ::FindClose(hFind);
    }
}

void DeleteDirectoryContents(const std::wstring& dirPath, bool removeSelf, CleanerExecutionResult& res) {
    // Never walk into a junction / symbolic link given as the starting folder: its target may be anywhere
    // (System32, an antivirus folder...). Only the link itself may be removed.
    DWORD rootAttr = ::GetFileAttributesW(dirPath.c_str());
    if (rootAttr == INVALID_FILE_ATTRIBUTES) return;
    if ((rootAttr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        if (removeSelf && ::RemoveDirectoryW(dirPath.c_str())) ++res.itemsCleaned;
        else if (!removeSelf) ++res.errorsCount;
        return;
    }
    std::wstring pattern = dirPath + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) {
                continue;
            }
            std::wstring full = dirPath + L"\\" + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                ::SetFileAttributesW(full.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
                    DeleteDirectoryContents(full, true, res);
                }
            } else {
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                if (::DeleteFileW(full.c_str())) {
                    ++res.itemsCleaned;
                    res.bytesFreed += sz;
                } else {
                    ++res.errorsCount;
                }
            }
        } while (::FindNextFileW(hFind, &fd));
        ::FindClose(hFind);
    }
    if (removeSelf) {
        ::RemoveDirectoryW(dirPath.c_str());
    }
}

uint64_t ComputeFnv1aPartial(const std::wstring& filePath, uint64_t fileSize) {
    HANDLE hFile = ::CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return 0;

    constexpr DWORD CHUNK = 16384;
    BYTE buf[CHUNK];
    DWORD bytesRead = 0;
    uint64_t hash = 14695981039346656037ULL ^ fileSize;

    if (::ReadFile(hFile, buf, CHUNK, &bytesRead, nullptr) && bytesRead > 0) {
        for (DWORD i = 0; i < bytesRead; ++i) {
            hash ^= static_cast<uint64_t>(buf[i]);
            hash *= 1099511628211ULL;
        }
    }

    if (fileSize > CHUNK * 2) {
        LARGE_INTEGER li = {};
        li.QuadPart = static_cast<LONGLONG>(fileSize - CHUNK);
        if (::SetFilePointerEx(hFile, li, nullptr, FILE_BEGIN)) {
            bytesRead = 0;
            if (::ReadFile(hFile, buf, CHUNK, &bytesRead, nullptr) && bytesRead > 0) {
                for (DWORD i = 0; i < bytesRead; ++i) {
                    hash ^= static_cast<uint64_t>(buf[i]);
                    hash *= 1099511628211ULL;
                }
            }
        }
    }

    ::CloseHandle(hFile);
    return hash == 0 ? 1 : hash;
}

uint64_t ComputeFnv1aFull(const std::wstring& filePath, const std::atomic<bool>& cancelFlag) {
    HANDLE hFile = ::CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return 0;

    constexpr DWORD BUF_SZ = 65536;
    std::vector<BYTE> buf(BUF_SZ);
    DWORD bytesRead = 0;
    uint64_t hash = 14695981039346656037ULL;

    while (!cancelFlag.load() && ::ReadFile(hFile, buf.data(), BUF_SZ, &bytesRead, nullptr) && bytesRead > 0) {
        for (DWORD i = 0; i < bytesRead; ++i) {
            hash ^= static_cast<uint64_t>(buf[i]);
            hash *= 1099511628211ULL;
        }
    }

    ::CloseHandle(hFile);
    return hash == 0 ? 1 : hash;
}

std::vector<std::wstring> GetDefaultUserScanFolders(const std::wstring& customTargetDir) {
    if (!customTargetDir.empty() && DirExists(customTargetDir)) {
        return { NormalizeDirPath(customTargetDir) };
    }
    std::vector<std::wstring> dirs;
    std::wstring userProfile = ExpandEnvStrings(L"%USERPROFILE%");
    if (!userProfile.empty()) {
        const wchar_t* subs[] = { L"Downloads", L"Documents", L"Pictures", L"Videos", L"Music", L"Desktop" };
        for (const wchar_t* s : subs) {
            std::wstring p = userProfile + L"\\" + s;
            if (DirExists(p)) dirs.push_back(p);
        }
    }
    return dirs;
}

std::wstring ResolveLnkTargetQuick(const std::wstring& lnkPath) {
    std::wstring target;
    IShellLinkW* psl = nullptr;
    if (SUCCEEDED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl))) && psl) {
        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
            if (SUCCEEDED(ppf->Load(lnkPath.c_str(), STGM_READ))) {
                wchar_t szPath[MAX_PATH * 2] = {};
                WIN32_FIND_DATAW wfd = {};
                if (SUCCEEDED(psl->GetPath(szPath, MAX_PATH * 2, &wfd, SLGP_RAWPATH))) {
                    target = TrimQuotes(ExpandEnvStrings(szPath));
                }
            }
            ppf->Release();
        }
        psl->Release();
    }
    return target;
}

} // anonymous namespace

DiskSpaceInfo SystemCleaner::QuerySystemDiskSpace() {
    DiskSpaceInfo info;
    wchar_t sysDir[MAX_PATH] = {};
    if (::GetSystemDirectoryW(sysDir, MAX_PATH) >= 3) {
        info.driveRoot = std::wstring(sysDir, 3);
    }
    ULARGE_INTEGER freeAvail = {}, totalBytes = {}, totalFree = {};
    if (::GetDiskFreeSpaceExW(info.driveRoot.c_str(), &freeAvail, &totalBytes, &totalFree)) {
        info.totalBytes = totalBytes.QuadPart;
        info.freeBytes  = totalFree.QuadPart;
        info.usedBytes  = (info.totalBytes > info.freeBytes) ? (info.totalBytes - info.freeBytes) : 0;
        if (info.totalBytes > 0) {
            info.usedPercent = (static_cast<double>(info.usedBytes) * 100.0) / static_cast<double>(info.totalBytes);
        }
    }
    return info;
}

void SystemCleaner::ScanDiskCleanup(
    const std::atomic<bool>& cancelFlag,
    std::vector<CleanerItem>& outItems
) {
    // 1. Windows Recycle Bin
    SHQUERYRBINFO rbInfo = {};
    rbInfo.cbSize = sizeof(rbInfo);
    if (SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rbInfo)) && rbInfo.i64Size > 0) {
        CleanerItem rb;
        rb.tool         = CleanerTool::DiskCleanup;
        rb.title        = TR(L"Corbeille Windows", L"Windows Recycle Bin");
        rb.category     = TR(L"Système Windows", L"Windows System");
        rb.fullPath     = TR(L"Corbeille (Tous les lecteurs)", L"Recycle Bin (All drives)");
        rb.sizeBytes    = static_cast<uint64_t>(rbInfo.i64Size);
        rb.fileCount    = static_cast<uint32_t>(rbInfo.i64NumItems);
        rb.detail       = std::to_wstring(rb.fileCount) + TR(L" élément(s) dans la Corbeille", L" item(s) in Recycle Bin");
        rb.checked      = true;
        rb.isRecycleBin = true;
        outItems.push_back(std::move(rb));
    }

    struct CleanupRule {
        const wchar_t* titleFr;
        const wchar_t* titleEn;
        const wchar_t* catFr;
        const wchar_t* catEn;
        const wchar_t* envPath;
        bool           defaultChecked;
    };

    const CleanupRule rules[] = {
        { L"Fichiers temporaires Utilisateur",       L"User Temporary Files",            L"Fichiers Temporaires",   L"Temporary Files",   L"%TEMP%",                                                          true  },
        { L"Fichiers temporaires Windows",           L"Windows Temporary Files",         L"Système Windows",        L"Windows System",    L"C:\\Windows\\Temp",                                               true  },
        { L"Cache de téléchargement Windows Update", L"Windows Update Download Cache",   L"Système Windows",        L"Windows System",    L"C:\\Windows\\SoftwareDistribution\\Download",                     true  },
        { L"Rapports d'erreurs Windows (Archives)",  L"Windows Error Reports (Archive)", L"Diagnostic & Crashs",    L"Diagnostics & Dumps",L"%PROGRAMDATA%\\Microsoft\\Windows\\WER\\ReportArchive",           true  },
        { L"Rapports d'erreurs Windows (File)",      L"Windows Error Reports (Queue)",   L"Diagnostic & Crashs",    L"Diagnostics & Dumps",L"%PROGRAMDATA%\\Microsoft\\Windows\\WER\\ReportQueue",             true  },
        { L"Mini-dumps de crash d'applications",     L"Application Crash Dumps",         L"Diagnostic & Crashs",    L"Diagnostics & Dumps",L"%LOCALAPPDATA%\\CrashDumps",                                      true  },
        { L"Cache Shaders DirectX (D3DSCache)",      L"DirectX Shader Cache (D3DSCache)",L"Caches Graphiques GPU",  L"GPU Shader Caches", L"%LOCALAPPDATA%\\D3DSCache",                                       true  },
        { L"Cache Shaders NVIDIA (DXCache)",         L"NVIDIA Shader Cache (DXCache)",   L"Caches Graphiques GPU",  L"GPU Shader Caches", L"%LOCALAPPDATA%\\NVIDIA\\DXCache",                                 true  },
        { L"Cache Shaders AMD (DxCache)",            L"AMD Shader Cache (DxCache)",      L"Caches Graphiques GPU",  L"GPU Shader Caches", L"%LOCALAPPDATA%\\AMD\\DxCache",                                    true  },
        { L"Cache Web Google Chrome",                L"Google Chrome Web Cache",         L"Caches Navigateurs",     L"Browser Caches",    L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\Default\\Cache",       true  },
        { L"Code Cache Google Chrome",               L"Google Chrome Code Cache",        L"Caches Navigateurs",     L"Browser Caches",    L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\Default\\Code Cache",  true  },
        { L"Cache Web Microsoft Edge",               L"Microsoft Edge Web Cache",        L"Caches Navigateurs",     L"Browser Caches",    L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data\\Default\\Cache",      true  },
        { L"Code Cache Microsoft Edge",              L"Microsoft Edge Code Cache",       L"Caches Navigateurs",     L"Browser Caches",    L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data\\Default\\Code Cache", true  },
        { L"Cache Web Brave Browser",                L"Brave Browser Web Cache",         L"Caches Navigateurs",     L"Browser Caches",    L"%LOCALAPPDATA%\\BraveSoftware\\Brave-Browser\\User Data\\Default\\Cache", true },
        { L"Journaux système CBS (Logs)",            L"Windows CBS System Logs",         L"Système Windows",        L"Windows System",    L"C:\\Windows\\Logs\\CBS",                                          false }
    };

    std::set<std::wstring> seenDirs;
    for (const auto& rule : rules) {
        if (cancelFlag.load()) break;
        std::wstring path = NormalizeDirPath(ExpandEnvStrings(rule.envPath));
        std::wstring low  = ToLower(path);
        if (path.empty() || seenDirs.count(low) != 0) continue;
        seenDirs.insert(low);

        uint64_t bytes = 0;
        uint32_t files = 0;
        MeasureDirectory(path, cancelFlag, bytes, files);
        if (bytes > 0 && files > 0) {
            CleanerItem item;
            item.tool                = CleanerTool::DiskCleanup;
            item.title               = TR(rule.titleFr, rule.titleEn);
            item.category            = TR(rule.catFr, rule.catEn);
            item.fullPath            = path;
            item.sizeBytes           = bytes;
            item.fileCount           = files;
            item.detail              = std::to_wstring(files) + TR(L" fichier(s) temporaire(s)", L" temporary file(s)");
            item.checked             = rule.defaultChecked;
            item.isDirectoryContents = true;
            outItems.push_back(std::move(item));
        }
    }

    // Sort descending by sizeBytes
    std::sort(outItems.begin(), outItems.end(), [](const CleanerItem& a, const CleanerItem& b) {
        return a.sizeBytes > b.sizeBytes;
    });
}

void SystemCleaner::ScanDuplicateFiles(
    const std::wstring& customTargetDir,
    const std::atomic<bool>& cancelFlag,
    std::vector<CleanerItem>& outItems
) {
    auto rootDirs = GetDefaultUserScanFolders(customTargetDir);
    uint64_t minDupBytes = static_cast<uint64_t>(AppSettings::Instance().duplicateMinKB) * 1024ULL;
    if (minDupBytes < 1024ULL) minDupBytes = 1024ULL;

    // Pass 1: Group files by exact size
    std::unordered_map<uint64_t, std::vector<std::wstring>> bySize;
    std::vector<std::wstring> dirStack = rootDirs;
    size_t visitedDirs = 0;

    while (!dirStack.empty() && !cancelFlag.load() && visitedDirs < 6000) {
        std::wstring cur = std::move(dirStack.back());
        dirStack.pop_back();
        ++visitedDirs;

        std::wstring pattern = cur + L"\\*";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.cFileName[0] == L'.') continue;
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) != 0) continue;

            std::wstring full = cur + L"\\" + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                std::wstring lowName = ToLower(fd.cFileName);
                if (lowName != L"node_modules" && lowName != L".git" && lowName != L"appdata" && lowName != L"target" && lowName != L".venv") {
                    dirStack.push_back(std::move(full));
                }
            } else {
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                if (sz >= minDupBytes) {
                    bySize[sz].push_back(std::move(full));
                }
            }
        } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());

        ::FindClose(hFind);
    }

    // Pass 2 & Pass 3: Partial hash then Full hash for size collisions
    struct DupGroup {
        uint64_t                 fileSize = 0;
        uint64_t                 fullHash = 0;
        std::vector<std::wstring> paths;
    };
    std::vector<DupGroup> confirmedGroups;

    for (auto& [sz, files] : bySize) {
        if (cancelFlag.load()) break;
        if (files.size() < 2) continue;

        std::unordered_map<uint64_t, std::vector<std::wstring>> byPartial;
        for (const auto& f : files) {
            uint64_t ph = ComputeFnv1aPartial(f, sz);
            if (ph != 0) byPartial[ph].push_back(f);
        }

        for (auto& [ph, pFiles] : byPartial) {
            if (cancelFlag.load()) break;
            if (pFiles.size() < 2) continue;

            std::unordered_map<uint64_t, std::vector<std::wstring>> byFull;
            for (const auto& f : pFiles) {
                uint64_t fh = ComputeFnv1aFull(f, cancelFlag);
                if (fh != 0) byFull[fh].push_back(f);
            }

            for (auto& [fh, exactFiles] : byFull) {
                if (exactFiles.size() >= 2) {
                    DupGroup g;
                    g.fileSize = sz;
                    g.fullHash = fh;
                    g.paths    = std::move(exactFiles);
                    confirmedGroups.push_back(std::move(g));
                }
            }
        }
    }

    // Sort groups by total wasted space descending
    std::sort(confirmedGroups.begin(), confirmedGroups.end(), [](const DupGroup& a, const DupGroup& b) {
        return (a.fileSize * (a.paths.size() - 1)) > (b.fileSize * (b.paths.size() - 1));
    });

    size_t groupNum = 0;
    for (const auto& grp : confirmedGroups) {
        ++groupNum;
        if (groupNum > 250) break;

        wchar_t hashHex[32] = {};
        swprintf_s(hashHex, L"%016llX", (unsigned long long)grp.fullHash);
        std::wstring grpLabel = TRS(L"Groupe #", L"Group #") + std::to_wstring(groupNum) +
                                L" (" + std::to_wstring(grp.paths.size()) + TR(L" identiques)", L" identical)");

        for (size_t i = 0; i < grp.paths.size(); ++i) {
            const std::wstring& p = grp.paths[i];
            size_t slash = p.find_last_of(L"\\/");
            std::wstring fileName = (slash != std::wstring::npos) ? p.substr(slash + 1) : p;

            CleanerItem item;
            item.tool      = CleanerTool::DuplicateFinder;
            item.title     = fileName;
            item.category  = grpLabel;
            item.fullPath  = p;
            item.sizeBytes = grp.fileSize;
            item.fileCount = 1;
            if (i == 0) {
                item.checked = false;
                item.detail  = TRS(L"Original conservé \u2022 Empreinte ", L"Original kept \u2022 Hash ") + std::wstring(hashHex).substr(0, 10);
            } else {
                item.checked = true;
                item.detail  = TRS(L"Copie doublon \u2022 Empreinte ", L"Duplicate copy \u2022 Hash ") + std::wstring(hashHex).substr(0, 10);
            }
            outItems.push_back(std::move(item));
        }
    }
}

void SystemCleaner::ScanLargeFiles(
    const std::wstring& customTargetDir,
    const std::atomic<bool>& cancelFlag,
    std::vector<CleanerItem>& outItems
) {
    auto rootDirs = GetDefaultUserScanFolders(customTargetDir);
    std::vector<std::wstring> dirStack = rootDirs;
    size_t visitedDirs = 0;
    uint32_t minMB = AppSettings::Instance().largeFileMinMB;
    uint64_t minLargeBytes = static_cast<uint64_t>(minMB) * 1024ULL * 1024ULL;

    while (!dirStack.empty() && !cancelFlag.load() && visitedDirs < 6000) {
        std::wstring cur = std::move(dirStack.back());
        dirStack.pop_back();
        ++visitedDirs;

        std::wstring pattern = cur + L"\\*";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.cFileName[0] == L'.') continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;

            std::wstring full = cur + L"\\" + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                dirStack.push_back(std::move(full));
            } else {
                uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                if (sz >= minLargeBytes) {
                    std::wstring fn(fd.cFileName);
                    size_t dot = fn.find_last_of(L'.');
                    std::wstring ext = (dot != std::wstring::npos) ? ToLower(fn.substr(dot)) : TR(L"Fichier", L"File");

                    CleanerItem item;
                    item.tool      = CleanerTool::LargeFiles;
                    item.title     = fn;
                    item.category  = TRS(L"Fichier volumineux (", L"Large file (") + ext + L")";
                    item.fullPath  = full;
                    item.sizeBytes = sz;
                    item.fileCount = 1;
                    item.detail    = TRS(L"Taille > ", L"Size > ") + std::to_wstring(minMB) + TR(L" Mo", L" MB");
                    item.checked   = false;
                    outItems.push_back(std::move(item));
                }
            }
        } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());

        ::FindClose(hFind);
    }

    std::sort(outItems.begin(), outItems.end(), [](const CleanerItem& a, const CleanerItem& b) {
        return a.sizeBytes > b.sizeBytes;
    });
    if (outItems.size() > 250) outItems.resize(250);
}

void SystemCleaner::ScanBrokenAndEmpty(
    const std::atomic<bool>& cancelFlag,
    std::vector<CleanerItem>& outItems
) {
    // 1. Scan broken .lnk shortcuts in Start Menu & Desktop
    std::vector<std::pair<std::wstring, std::wstring>> shortcutDirs = {
        { ExpandEnvStrings(L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs"), TR(L"Menu Démarrer (Utilisateur)", L"Start Menu (User)") },
        { ExpandEnvStrings(L"%PROGRAMDATA%\\Microsoft\\Windows\\Start Menu\\Programs"), TR(L"Menu Démarrer (Commun)", L"Start Menu (Common)") },
        { ExpandEnvStrings(L"%USERPROFILE%\\Desktop"), TR(L"Bureau (Utilisateur)", L"Desktop (User)") },
        { ExpandEnvStrings(L"%PUBLIC%\\Desktop"), TR(L"Bureau (Public)", L"Desktop (Public)") }
    };

    for (const auto& [baseDir, label] : shortcutDirs) {
        if (cancelFlag.load() || !DirExists(baseDir)) continue;
        std::vector<std::wstring> stack = { baseDir };
        while (!stack.empty() && !cancelFlag.load()) {
            std::wstring cur = std::move(stack.back());
            stack.pop_back();

            std::wstring pattern = cur + L"\\*";
            WIN32_FIND_DATAW fd = {};
            HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
            if (hFind == INVALID_HANDLE_VALUE) continue;

            do {
                if (fd.cFileName[0] == L'.') continue;
                std::wstring full = cur + L"\\" + fd.cFileName;
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    stack.push_back(full);
                } else {
                    std::wstring fn(fd.cFileName);
                    if (fn.size() > 4 && ToLower(fn.substr(fn.size() - 4)) == L".lnk") {
                        std::wstring target = ResolveLnkTargetQuick(full);
                        if (!target.empty() && target.find(L":\\") != std::wstring::npos) {
                            if (::GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) {
                                CleanerItem item;
                                item.tool      = CleanerTool::BrokenItems;
                                item.title     = fn;
                                item.category  = TRS(L"Raccourci brisé (", L"Broken shortcut (") + label + L")";
                                item.fullPath  = full;
                                item.sizeBytes = fd.nFileSizeLow;
                                item.fileCount = 1;
                                item.detail    = TRS(L"Cible introuvable : ", L"Missing target: ") + target;
                                item.checked   = true;
                                outItems.push_back(std::move(item));
                            }
                        }
                    }
                }
            } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());
            ::FindClose(hFind);
        }
    }

    // 2. Scan completely empty top-level folders in %APPDATA%, %LOCALAPPDATA%, Program Files
    // Empty folders under Program Files may be placeholders Windows/apps rely on (e.g. ModifiableWindowsApps):
    // they are listed but left unchecked.
    const std::wstring lowPf   = ToLower(ExpandEnvStrings(L"%ProgramFiles%"));
    const std::wstring lowPf86 = ToLower(ExpandEnvStrings(L"%ProgramFiles(x86)%"));
    std::vector<std::pair<std::wstring, std::wstring>> appRoots = {
        { ExpandEnvStrings(L"%APPDATA%"),           TR(L"Dossier vide (AppData\\Roaming)", L"Empty folder (AppData\\Roaming)") },
        { ExpandEnvStrings(L"%LOCALAPPDATA%"),      TR(L"Dossier vide (AppData\\Local)",   L"Empty folder (AppData\\Local)") },
        { ExpandEnvStrings(L"%ProgramFiles%"),      TR(L"Dossier vide (Program Files)",    L"Empty folder (Program Files)") },
        { ExpandEnvStrings(L"%ProgramFiles(x86)%"), TR(L"Dossier vide (Program Files x86)",L"Empty folder (Program Files x86)") }
    };

    for (const auto& [rootDir, catLabel] : appRoots) {
        if (cancelFlag.load() || !DirExists(rootDir)) continue;
        std::wstring pattern = rootDir + L"\\*";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.cFileName[0] == L'.') continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) != 0) continue;

            std::wstring subDir = rootDir + L"\\" + fd.cFileName;
            std::wstring subPat = subDir + L"\\*";
            WIN32_FIND_DATAW sfd = {};
            HANDLE hSub = ::FindFirstFileW(subPat.c_str(), &sfd);
            bool hasAnyChild = false;
            if (hSub != INVALID_HANDLE_VALUE) {
                do {
                    if (sfd.cFileName[0] == L'.' &&
                        (sfd.cFileName[1] == L'\0' || (sfd.cFileName[1] == L'.' && sfd.cFileName[2] == L'\0'))) {
                        continue;
                    }
                    hasAnyChild = true;
                    break;
                } while (::FindNextFileW(hSub, &sfd));
                ::FindClose(hSub);
            }
            if (!hasAnyChild) {
                CleanerItem item;
                item.tool             = CleanerTool::BrokenItems;
                item.title            = fd.cFileName;
                item.category         = catLabel;
                item.fullPath         = subDir;
                item.sizeBytes        = 0;
                item.fileCount        = 0;
                item.detail           = TR(L"Dossier d'application résiduel vide", L"Empty residual application folder");
                std::wstring lowRoot  = ToLower(rootDir);
                item.checked          = (lowRoot != lowPf && lowRoot != lowPf86);
                item.isEmptyDirectory = true;
                outItems.push_back(std::move(item));
            }
        } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());
        ::FindClose(hFind);
    }
}

std::vector<CleanerItem> SystemCleaner::RunScan(
    CleanerTool tool,
    const std::wstring& customTargetDir,
    const std::atomic<bool>& cancelFlag
) {
    std::vector<CleanerItem> items;
    switch (tool) {
    case CleanerTool::DiskCleanup:
        ScanDiskCleanup(cancelFlag, items);
        break;
    case CleanerTool::DuplicateFinder:
        ScanDuplicateFiles(customTargetDir, cancelFlag, items);
        break;
    case CleanerTool::LargeFiles:
        ScanLargeFiles(customTargetDir, cancelFlag, items);
        break;
    case CleanerTool::BrokenItems:
        ScanBrokenAndEmpty(cancelFlag, items);
        break;
    }
    return items;
}

CleanerExecutionResult SystemCleaner::ExecuteCleanup(const std::vector<CleanerItem>& items) {
    CleanerExecutionResult res;
    bool useRecycle = AppSettings::Instance().useRecycleBin;
    for (const auto& item : items) {
        if (!item.checked) continue;

        if (item.isRecycleBin) {
            if (SUCCEEDED(::SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND))) {
                ++res.itemsCleaned;
                res.bytesFreed += item.sizeBytes;
            } else {
                ++res.errorsCount;
            }
        } else if (item.isDirectoryContents) {
            DeleteDirectoryContents(item.fullPath, false, res);
        } else if (item.isEmptyDirectory) {
            if (::RemoveDirectoryW(item.fullPath.c_str())) {
                ++res.itemsCleaned;
            } else {
                ++res.errorsCount;
            }
        } else {
            if (useRecycle && MovePathToRecycleBin(item.fullPath)) {
                ++res.itemsCleaned;
                res.bytesFreed += item.sizeBytes;
            } else {
                DWORD attr = ::GetFileAttributesW(item.fullPath.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY) != 0) {
                    ::SetFileAttributesW(item.fullPath.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
                }
                if (::DeleteFileW(item.fullPath.c_str())) {
                    ++res.itemsCleaned;
                    res.bytesFreed += item.sizeBytes;
                } else {
                    ++res.errorsCount;
                }
            }
        }
    }
    return res;
}

} // namespace TN
