#include "UninstallerEngine.h"
#include "../Resource.h"

namespace TN {

namespace {

std::wstring ReadRegString(HKEY hKey, const wchar_t* valueName) {
    DWORD type = 0;
    DWORD cbData = 0;
    if (::RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &cbData) != ERROR_SUCCESS) {
        return L"";
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) return L"";
    if (cbData == 0) return L"";

    std::wstring buf(cbData / sizeof(wchar_t) + 1, L'\0');
    if (::RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&buf[0]), &cbData) != ERROR_SUCCESS) {
        return L"";
    }
    size_t nulPos = buf.find(L'\0');
    if (nulPos != std::wstring::npos) buf.resize(nulPos);
    if (type == REG_EXPAND_SZ) {
        buf = ExpandEnvStrings(buf);
    }
    return Trim(buf);
}

bool ReadRegDword(HKEY hKey, const wchar_t* valueName, DWORD& outVal) {
    DWORD type = 0;
    DWORD data = 0;
    DWORD cbData = sizeof(DWORD);
    if (::RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&data), &cbData) == ERROR_SUCCESS) {
        if (type == REG_DWORD && cbData == sizeof(DWORD)) {
            outVal = data;
            return true;
        }
    }
    return false;
}

bool DirectoryExists(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = ::GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

bool FileExists(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = ::GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

std::wstring LowEnvDir(const wchar_t* env) {
    std::wstring e = ToLower(NormalizeDirPath(ExpandEnvStrings(env)));
    if (e.find(L'%') != std::wstring::npos) return L"";
    return e;
}

const std::vector<std::wstring>& ProtectedExactRoots() {
    static const std::vector<std::wstring> roots = [] {
        const wchar_t* envs[] = {
            L"%ProgramFiles%", L"%ProgramFiles(x86)%", L"%ProgramW6432%",
            L"%CommonProgramFiles%", L"%CommonProgramFiles(x86)%", L"%CommonProgramW6432%",
            L"%ProgramData%", L"%ProgramData%\\Microsoft", L"%ProgramData%\\Microsoft\\Windows\\Start Menu\\Programs",
            L"%SystemDrive%\\Users", L"%PUBLIC%", L"%PUBLIC%\\Desktop", L"%PUBLIC%\\Documents",
            L"%USERPROFILE%", L"%USERPROFILE%\\AppData", L"%USERPROFILE%\\AppData\\LocalLow",
            L"%USERPROFILE%\\Desktop", L"%USERPROFILE%\\Documents", L"%USERPROFILE%\\Downloads",
            L"%USERPROFILE%\\Pictures", L"%USERPROFILE%\\Videos", L"%USERPROFILE%\\Music",
            L"%APPDATA%", L"%APPDATA%\\Microsoft", L"%APPDATA%\\Microsoft\\Windows",
            L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs",
            L"%LOCALAPPDATA%", L"%LOCALAPPDATA%\\Programs", L"%LOCALAPPDATA%\\Microsoft",
            L"%LOCALAPPDATA%\\Packages", L"%LOCALAPPDATA%\\Temp", L"%TEMP%"
        };
        std::vector<std::wstring> v;
        for (const wchar_t* env : envs) {
            std::wstring e = LowEnvDir(env);
            if (e.empty()) continue;
            v.push_back(e);
            // Also keep the canonical spelling (e.g. %TEMP% may be stored as an 8.3 short path)
            std::wstring c = ToLower(CanonicalizePath(e));
            if (!c.empty() && c != e) v.push_back(c);
        }
        return v;
    }();
    return roots;
}

void FileTimeToIsoDate(const FILETIME& ft, std::wstring& isoOut, uint32_t& sortableOut) {
    if (ft.dwHighDateTime == 0 && ft.dwLowDateTime == 0) return;
    FILETIME localFt = {};
    SYSTEMTIME st = {};
    if (::FileTimeToLocalFileTime(&ft, &localFt) && ::FileTimeToSystemTime(&localFt, &st)) {
        if (st.wYear >= 1995 && st.wYear <= 2099 && st.wMonth >= 1 && st.wMonth <= 12 && st.wDay >= 1 && st.wDay <= 31) {
            wchar_t buf[32] = {};
            swprintf_s(buf, L"%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
            isoOut = buf;
            sortableOut = (uint32_t)st.wYear * 10000u + (uint32_t)st.wMonth * 100u + (uint32_t)st.wDay;
        }
    }
}

std::wstring XmlEscape(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        switch (c) {
            case L'&':  out += L"&amp;"; break;
            case L'<':  out += L"&lt;"; break;
            case L'>':  out += L"&gt;"; break;
            case L'"':  out += L"&quot;"; break;
            case L'\'': out += L"&apos;"; break;
            default:    out += c; break;
        }
    }
    return out;
}

std::wstring XmlUnescape(const std::wstring& s) {
    std::wstring out = s;
    auto repl = [&](const std::wstring& from, const std::wstring& to) {
        size_t pos = 0;
        while ((pos = out.find(from, pos)) != std::wstring::npos) {
            out.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    repl(L"&quot;", L"\"");
    repl(L"&apos;", L"'");
    repl(L"&lt;", L"<");
    repl(L"&gt;", L">");
    repl(L"&amp;", L"&");
    return out;
}

std::wstring ExtractXmlAttr(const std::wstring& line, const std::wstring& attrName) {
    std::wstring pat = attrName + L"=\"";
    size_t p1 = line.find(pat);
    if (p1 == std::wstring::npos) return L"";
    p1 += pat.size();
    size_t p2 = line.find(L'"', p1);
    if (p2 == std::wstring::npos) return L"";
    return XmlUnescape(line.substr(p1, p2 - p1));
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], len);
    return out;
}

} // anonymous namespace

namespace {

// "Microsoft\Windows" data trees (in AppData or ProgramData): protected, except the
// per-program folders of the Start Menu ("...\Start Menu\Programs\<App>"). F-2.
// `parts` starts right after the folder that holds "Microsoft".
bool IsProtectedMicrosoftRel(const std::vector<std::wstring>& parts, size_t at) {
    if (parts.size() <= at || parts[at] != L"microsoft") return false;
    if (parts.size() == at + 1) return true;  // the Microsoft folder itself
    // Windows' own data folders (keys, credentials, certificates...) with everything inside
    static const wchar_t* sysChildren[] = { L"crypto", L"credentials", L"protect", L"systemcertificates", L"vault",
                                            L"internet explorer", L"windowsapps", L"input", L"speech", L"spelling",
                                            L"wer", L"diagnosis", L"network", L"wfp", L"search", L"device stage",
                                            L"event viewer", L"ime", L"media player", L"windows defender",
                                            L"windows security health", L"clr_security_config", L"installer",
                                            L"windows nt", L"rac", L"grouppolicy", L"mmc", L"cryptnet" };
    for (const wchar_t* c : sysChildren) if (parts[at + 1] == c) return true;
    if (parts[at + 1] != L"windows") return false;  // Microsoft\<App>\... (Teams, OneDrive...) stays possible
    if (parts.size() == at + 2) return true;  // Microsoft\Windows itself
    // Microsoft\Windows\...: only Start Menu\Programs\<App> (not Startup and Windows' own groups)
    if (parts.size() >= at + 5 && parts[at + 2] == L"start menu" && parts[at + 3] == L"programs") {
        static const wchar_t* sysGroups[] = { L"startup", L"administrative tools", L"accessories", L"system tools",
                                              L"windows powershell", L"maintenance", L"windows accessories",
                                              L"windows administrative tools", L"windows system", L"windows ease of access" };
        for (const wchar_t* g : sysGroups) if (parts[at + 4] == g) return true;
        return false;
    }
    return true;
}

// parts = path segments relative to a profile root (C:\Users\<name>\...).
bool IsProtectedProfileRel(const std::vector<std::wstring>& parts) {
    if (parts.empty()) return true;
    static const wchar_t* known[] = { L"appdata", L"desktop", L"documents", L"downloads", L"pictures",
                                      L"videos", L"music", L"favorites", L"onedrive", L"saved games",
                                      L"contacts", L"links", L"searches", L"3d objects" };
    if (parts.size() == 1) {
        for (const wchar_t* k : known) if (parts[0] == k) return true;
        if (parts[0].compare(0, 8, L"onedrive") == 0) return true;  // "OneDrive - <Organisation>" (F-2)
    }
    if (parts[0] == L"appdata") {
        if (parts.size() == 2 && (parts[1] == L"local" || parts[1] == L"roaming" || parts[1] == L"locallow")) return true;
        if (parts.size() >= 3 && IsProtectedMicrosoftRel(parts, 2)) return true;  // AppData\<x>\Microsoft\...
        if (parts.size() >= 3 && parts[1] == L"local" && (parts[2] == L"temp" || parts[2] == L"packages")) {
            if (parts.size() == 3) return true;
        }
    }
    return false;
}

// Profiles of every user (not only the current one): C:\Users\<name>, its AppData and its known folders,
// and the whole Default / Default User / All Users templates.
bool IsUserProfileRootOrKnownFolder(const std::wstring& low) {
    static const std::wstring usersDir = LowEnvDir(L"%SystemDrive%\\Users");
    if (usersDir.empty() || !LowPathIsUnder(low, usersDir) || low.size() == usersDir.size()) return false;
    std::wstring rel = low.substr(usersDir.size() + 1);
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (start <= rel.size()) {
        size_t bs = rel.find(L'\\', start);
        if (bs == std::wstring::npos) bs = rel.size();
        if (bs > start) parts.push_back(rel.substr(start, bs - start));
        start = bs + 1;
    }
    if (parts.empty()) return true;
    if (parts[0] == L"default" || parts[0] == L"default user" || parts[0] == L"all users") return true;
    parts.erase(parts.begin());  // now relative to the profile root
    return IsProtectedProfileRel(parts);
}

// Profiles stored outside C:\Users (ProfileList in the registry): same protection.
bool IsOtherProfileProtected(const std::wstring& low) {
    static const std::vector<std::wstring> roots = [] {
        std::vector<std::wstring> r;
        const std::wstring usersDir = LowEnvDir(L"%SystemDrive%\\Users");
        HKEY hList = nullptr;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList",
                            0, KEY_READ | KEY_WOW64_64KEY, &hList) != ERROR_SUCCESS) return r;
        wchar_t name[256];
        for (DWORD i = 0;; ++i) {
            DWORD cch = 256;
            if (::RegEnumKeyExW(hList, i, name, &cch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            wchar_t val[MAX_PATH] = {};
            DWORD cb = sizeof(val) - sizeof(wchar_t);
            DWORD type = 0;
            if (::RegGetValueW(hList, name, L"ProfileImagePath", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                               &type, val, &cb) != ERROR_SUCCESS) continue;
            std::wstring p = ToLower(NormalizeDirPath(ExpandEnvStrings(val)));
            if (p.size() > 3 && !(!usersDir.empty() && LowPathIsUnder(p, usersDir))) r.push_back(p);
        }
        ::RegCloseKey(hList);
        return r;
    }();
    for (const auto& root : roots) {
        if (!LowPathIsUnder(low, root)) continue;
        if (low.size() == root.size()) return true;
        std::wstring rel = low.substr(root.size() + 1);
        std::vector<std::wstring> parts;
        size_t start = 0;
        while (start <= rel.size()) {
            size_t bs = rel.find(L'\\', start);
            if (bs == std::wstring::npos) bs = rel.size();
            if (bs > start) parts.push_back(rel.substr(start, bs - start));
            start = bs + 1;
        }
        if (IsProtectedProfileRel(parts)) return true;
    }
    return false;
}

} // anonymous namespace

bool UninstallerEngine::IsSystemOrSharedFolder(const std::wstring& dir) {
    std::wstring low = ToLower(NormalizeDirPath(dir));
    if (low.size() <= 3) return true; // Drive root (or empty / relative garbage)
    if (low.find(L":\\") == std::wstring::npos) return true; // Not an absolute drive path (UNC, device, relative)
    if (low.compare(0, 2, L"\\\\") == 0 && low.compare(0, 4, L"\\\\?\\") != 0) return true; // UNC / device path

    // Check the canonical form too: "..", 8.3 short names, trailing dots, "\\?\" prefixes and junctions
    // must not let a protected folder slip through a purely textual comparison.
    std::wstring canon = ToLower(CanonicalizePath(dir));
    if (canon.size() <= 3) return true;
    if (canon.compare(0, 2, L"\\\\") == 0 || canon.find(L":\\") != 1) return true;
    if (canon != low && IsProtectedLowPath(canon)) return true;
    if (low.compare(0, 4, L"\\\\?\\") == 0) return false; // Raw form not comparable; canonical form already checked
    return IsProtectedLowPath(low);
}

bool UninstallerEngine::IsStorePackageFolder(const std::wstring& dir) {
    // A direct child of %ProgramFiles%\WindowsApps, checked on the canonical path ("..", junctions...)
    static const std::wstring waRoot = LowEnvDir(L"%ProgramFiles%\\WindowsApps");
    if (waRoot.empty()) return false;
    std::wstring canon = ToLower(CanonicalizePath(dir));
    if (canon.size() <= waRoot.size() + 1 || !LowPathIsUnder(canon, waRoot)) return false;
    return canon.find(L'\\', waRoot.size() + 1) == std::wstring::npos;
}

bool UninstallerEngine::IsProtectedLowPath(const std::wstring& low) {
    if (IsUserProfileRootOrKnownFolder(low)) return true;
    if (IsOtherProfileProtected(low)) return true;

    // System folders at the root of ANY drive, with everything inside (F-2)
    if (low.size() > 3 && low[1] == L':' && low[2] == L'\\') {
        size_t bs = low.find(L'\\', 3);
        std::wstring top = low.substr(3, bs == std::wstring::npos ? std::wstring::npos : bs - 3);
        static const wchar_t* driveSys[] = { L"$recycle.bin", L"system volume information", L"recovery", L"boot",
                                             L"efi", L"config.msi", L"$windows.~bt", L"$windows.~ws", L"$winreagent",
                                             L"$sysreset", L"documents and settings", L"perflogs", L"msocache" };
        for (const wchar_t* s : driveSys) if (top == s) return true;
    }

    // ProgramData\Microsoft\... (F-2), except per-program Start Menu folders
    static const std::wstring progData = LowEnvDir(L"%ProgramData%");
    if (!progData.empty() && LowPathIsUnder(low, progData) && low.size() > progData.size()) {
        std::vector<std::wstring> parts;
        std::wstring rel = low.substr(progData.size() + 1);
        size_t start = 0;
        while (start <= rel.size()) {
            size_t bs = rel.find(L'\\', start);
            if (bs == std::wstring::npos) bs = rel.size();
            if (bs > start) parts.push_back(rel.substr(start, bs - start));
            start = bs + 1;
        }
        if (IsProtectedMicrosoftRel(parts, 0)) return true;
    }

    for (const auto& root : ProtectedExactRoots()) {
        if (low == root) return true;
    }

    // Anything inside the Windows directory
    static const std::wstring winDir = LowEnvDir(L"%SystemRoot%");
    if (!winDir.empty() && LowPathIsUnder(low, winDir)) return true;

    // OS components living directly in Program Files ("Windows Defender", "Windows NT", "WindowsPowerShell"...)
    static const std::vector<std::wstring> pfRoots = { LowEnvDir(L"%ProgramFiles%"), LowEnvDir(L"%ProgramFiles(x86)%") };
    for (const auto& pf : pfRoots) {
        if (!pf.empty() && LowPathIsUnder(low, pf + L"\\windows")) return true;
        if (!pf.empty() && low.size() > pf.size() + 8 && low.compare(0, pf.size() + 8, pf + L"\\windows") == 0) return true;
    }

    // Shared installer caches / shared component folders
    if (low.find(L"\\package cache") != std::wstring::npos) return true;
    if (low.find(L"\\installshield installation information") != std::wstring::npos) return true;
    if (low.find(L"\\common files\\microsoft shared") != std::wstring::npos) return true;
    if (low.find(L"\\windowsapps") != std::wstring::npos) return true;
    return false;
}

bool UninstallerEngine::IsStillRegistered(const UninstallItem& item) {
    if (item.regSubKey.empty()) return false;
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(item.regRoot, item.regSubKey.c_str(), 0, KEY_READ | item.regWow64Flag, &hKey) == ERROR_SUCCESS) {
        ::RegCloseKey(hKey);
        return true;
    }
    return false;
}

UninstallerEngine::UninstallerEngine() {
    LoadCacheFromFile();
}

UninstallerEngine::~UninstallerEngine() {
    StopBackgroundJobs();
}

void UninstallerEngine::StopBackgroundJobs() {
    m_cancelJobs.store(true);
    if (m_sizeThread.joinable()) m_sizeThread.join();
    if (m_iconThread.joinable()) m_iconThread.join();
}

void UninstallerEngine::ClearSizeCache() {
    StopBackgroundJobs();
    m_cache.clear();
    ::DeleteFileW(GetCacheFilePath().c_str());
}

std::wstring UninstallerEngine::GetCacheFilePath() {
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::wstring dir = std::wstring(appData) + L"\\TNUninstaller";
        ::CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\UninstallCache.xml";
    }
    return L"UninstallCache.xml";
}

void UninstallerEngine::LoadCacheFromFile() {
    m_cache.clear();
    std::ifstream ifs(GetCacheFilePath(), std::ios::binary);
    if (!ifs.is_open()) return;

    std::string lineUtf8;
    while (std::getline(ifs, lineUtf8)) {
        std::wstring line = Utf8ToWide(lineUtf8);
        if (line.find(L"<Item ") != std::wstring::npos) {
            std::wstring id = ExtractXmlAttr(line, L"id");
            std::wstring szStr = ExtractXmlAttr(line, L"size");
            std::wstring loc = ExtractXmlAttr(line, L"loc");
            std::wstring dateIso = ExtractXmlAttr(line, L"date");
            if (!id.empty()) {
                CacheEntry ce;
                ce.sizeBytes = _wcstoui64(szStr.c_str(), nullptr, 10);
                ce.installLocation = loc;
                ce.installDateIso = dateIso;
                if (dateIso.size() == 10 && dateIso[4] == L'-' && dateIso[7] == L'-') {
                    uint32_t y = (uint32_t)_wtoi(dateIso.substr(0, 4).c_str());
                    uint32_t m = (uint32_t)_wtoi(dateIso.substr(5, 2).c_str());
                    uint32_t d = (uint32_t)_wtoi(dateIso.substr(8, 2).c_str());
                    ce.installDateSortable = y * 10000u + m * 100u + d;
                }
                m_cache[id] = ce;
            }
        }
    }
}

void UninstallerEngine::SaveCacheToFile(const std::vector<UninstallItem>& items) {
    std::ofstream ofs(GetCacheFilePath(), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return;

    ofs << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    ofs << "<UninstallCache version=\"1\">\n";
    for (const auto& it : items) {
        if (it.sizeBytes == 0 && it.installLocation.empty()) continue;
        std::wstring line = L"  <Item id=\"" + XmlEscape(it.id) +
                            L"\" size=\"" + std::to_wstring(it.sizeBytes) +
                            L"\" loc=\"" + XmlEscape(it.installLocation) +
                            L"\" date=\"" + XmlEscape(it.installDateIso) + L"\"/>\n";
        ofs << WideToUtf8(line);
    }
    ofs << "</UninstallCache>\n";
}

std::wstring UninstallerEngine::ExtractExecutableFromCommand(const std::wstring& cmdLine) {
    std::wstring cmd = Trim(ExpandEnvStrings(cmdLine));
    if (cmd.empty()) return L"";

    if (cmd.front() == L'"') {
        size_t endQ = cmd.find(L'"', 1);
        if (endQ != std::wstring::npos) {
            return Trim(cmd.substr(1, endQ - 1));
        }
    }

    std::wstring low = ToLower(cmd);
    size_t exePos = low.find(L".exe");
    if (exePos != std::wstring::npos) {
        return Trim(cmd.substr(0, exePos + 4));
    }
    size_t icoPos = low.find(L".ico");
    if (icoPos != std::wstring::npos) {
        return Trim(cmd.substr(0, icoPos + 4));
    }

    size_t commaPos = cmd.find(L',');
    if (commaPos != std::wstring::npos) {
        return TrimQuotes(cmd.substr(0, commaPos));
    }
    return TrimQuotes(cmd);
}

void UninstallerEngine::FindInstallLocation(UninstallItem& item) {
    if (!item.installLocation.empty()) {
        std::wstring norm = NormalizeDirPath(item.installLocation);
        if (IsSystemOrSharedFolder(norm)) {
            // Never keep a shared/system folder (e.g. "C:\Program Files\") as the app's own folder:
            // the leftover wizard would offer it for deletion.
            item.installLocation.clear();
        } else if (DirectoryExists(norm)) {
            item.installLocation = norm;
            return;
        }
    }

    // Strategy 1: FindByUninstallString
    if (!item.uninstallString.empty()) {
        std::wstring exePath = ExtractExecutableFromCommand(item.uninstallString);
        if (!exePath.empty() && FileExists(exePath)) {
            size_t slash = exePath.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                std::wstring parentDir = exePath.substr(0, slash);
                if (!IsSystemOrSharedFolder(parentDir) && DirectoryExists(parentDir)) {
                    item.installLocation = parentDir;
                    return;
                }
            }
        }
    }

    // Strategy 2: FindByDisplayIcon
    if (!item.displayIconPath.empty()) {
        std::wstring iconFile = ExtractExecutableFromCommand(item.displayIconPath);
        if (!iconFile.empty() && FileExists(iconFile)) {
            size_t slash = iconFile.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                std::wstring parentDir = iconFile.substr(0, slash);
                if (!IsSystemOrSharedFolder(parentDir) && DirectoryExists(parentDir)) {
                    item.installLocation = parentDir;
                    return;
                }
            }
        }
    }

    // Strategy 3: FindByDisplayName in Program Files / LocalAppData\Programs
    if (!item.displayName.empty()) {
        std::vector<std::wstring> baseDirs = {
            ExpandEnvStrings(L"%ProgramFiles%"),
            ExpandEnvStrings(L"%ProgramFiles(x86)%"),
            ExpandEnvStrings(L"%LOCALAPPDATA%\\Programs")
        };
        std::wstring cleanName = item.displayName;
        // Strip version suffix if present
        for (const auto& base : baseDirs) {
            if (base.empty()) continue;
            std::wstring candidate = base + L"\\" + cleanName;
            if (DirectoryExists(candidate) && !IsSystemOrSharedFolder(candidate)) {
                item.installLocation = candidate;
                return;
            }
            if (!item.publisher.empty()) {
                std::wstring pubCandidate = base + L"\\" + item.publisher + L"\\" + cleanName;
                if (DirectoryExists(pubCandidate) && !IsSystemOrSharedFolder(pubCandidate)) {
                    item.installLocation = pubCandidate;
                    return;
                }
            }
        }
    }
}

void UninstallerEngine::ResolveInstallDate(UninstallItem& item, const FILETIME& regKeyWriteTime) {
    // 1. Try registry InstallDate ("YYYYMMDD")
    if (item.installDateIso.size() == 8) {
        bool allDigits = true;
        for (wchar_t c : item.installDateIso) {
            if (c < L'0' || c > L'9') { allDigits = false; break; }
        }
        if (allDigits) {
            uint32_t y = (uint32_t)_wtoi(item.installDateIso.substr(0, 4).c_str());
            uint32_t m = (uint32_t)_wtoi(item.installDateIso.substr(4, 2).c_str());
            uint32_t d = (uint32_t)_wtoi(item.installDateIso.substr(6, 2).c_str());
            if (y >= 1995 && y <= 2099 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
                wchar_t buf[32] = {};
                swprintf_s(buf, L"%04u-%02u-%02u", y, m, d);
                item.installDateIso = buf;
                item.installDateSortable = y * 10000u + m * 100u + d;
                return;
            }
        }
    }
    item.installDateIso.clear();
    item.installDateSortable = 0;

    // 2. Try InstallLocation folder creation/write time (tryToGetBetterInstallDateForItem)
    if (!item.installLocation.empty() && DirectoryExists(item.installLocation)) {
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        if (::GetFileAttributesExW(item.installLocation.c_str(), GetFileExInfoStandard, &fad)) {
            FileTimeToIsoDate(fad.ftCreationTime, item.installDateIso, item.installDateSortable);
            if (item.installDateSortable > 0) return;
        }
    }

    // 3. Fallback to Registry key LastWriteTime
    FileTimeToIsoDate(regKeyWriteTime, item.installDateIso, item.installDateSortable);
}

void UninstallerEngine::DetectTracedStatus(UninstallItem& item) {
    item.isTracedOnly = false;
    if (item.category == AppCategory::StoreApp) return;
    if (item.isMsi) return;

    bool hasValidLoc = false;
    if (!item.installLocation.empty()) {
        hasValidLoc = DirectoryExists(item.installLocation);
    }

    bool hasValidUninstExe = false;
    if (!item.uninstallString.empty()) {
        std::wstring exe = ExtractExecutableFromCommand(item.uninstallString);
        std::wstring lowExe = ToLower(exe);
        if (lowExe.find(L"msiexec") != std::wstring::npos ||
            lowExe.find(L"rundll32") != std::wstring::npos ||
            lowExe.find(L"cmd.exe") != std::wstring::npos ||
            lowExe.find(L"powershell") != std::wstring::npos) {
            hasValidUninstExe = true;
        } else if (!exe.empty() && FileExists(exe)) {
            hasValidUninstExe = true;
        }
    }

    if (!item.installLocation.empty() && !hasValidLoc && !hasValidUninstExe) {
        item.isTracedOnly = true;
    } else if (item.installLocation.empty() && !item.uninstallString.empty() && !hasValidUninstExe) {
        item.isTracedOnly = true;
    }
}

void UninstallerEngine::ScanUninstallHive(
    HKEY root,
    const std::wstring& baseSubKey,
    REGSAM wow64Flag,
    bool is64BitView,
    std::vector<UninstallItem>& outItems
) {
    HKEY hUninstall = nullptr;
    if (::RegOpenKeyExW(root, baseSubKey.c_str(), 0, KEY_READ | wow64Flag, &hUninstall) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    wchar_t subKeyName[512] = {};
    DWORD subKeyLen = (DWORD)(sizeof(subKeyName) / sizeof(wchar_t));
    FILETIME ftWrite = {};

    while (::RegEnumKeyExW(hUninstall, index, subKeyName, &subKeyLen, nullptr, nullptr, nullptr, &ftWrite) == ERROR_SUCCESS) {
        ++index;
        std::wstring keyName(subKeyName, subKeyLen);
        subKeyLen = (DWORD)(sizeof(subKeyName) / sizeof(wchar_t));

        HKEY hAppKey = nullptr;
        if (::RegOpenKeyExW(hUninstall, keyName.c_str(), 0, KEY_READ | wow64Flag, &hAppKey) != ERROR_SUCCESS) {
            continue;
        }

        // Skip SystemComponent == 1 and Windows KB Updates / ParentKeyName
        DWORD sysComp = 0;
        if (!AppSettings::Instance().showSystemComps && ReadRegDword(hAppKey, L"SystemComponent", sysComp) && sysComp == 1) {
            ::RegCloseKey(hAppKey);
            continue;
        }
        std::wstring parentKey = ReadRegString(hAppKey, L"ParentKeyName");
        std::wstring releaseType = ReadRegString(hAppKey, L"ReleaseType");
        if (!parentKey.empty() || releaseType == L"Security Update" || releaseType == L"Update Rollup" || releaseType == L"Hotfix") {
            ::RegCloseKey(hAppKey);
            continue;
        }

        std::wstring displayName = ReadRegString(hAppKey, L"DisplayName");
        std::wstring uninstallStr = ReadRegString(hAppKey, L"UninstallString");
        std::wstring quietUninstallStr = ReadRegString(hAppKey, L"QuietUninstallString");
        if (displayName.empty() || (uninstallStr.empty() && quietUninstallStr.empty())) {
            ::RegCloseKey(hAppKey);
            continue;
        }

        UninstallItem item;
        item.category             = AppCategory::DesktopApp;
        item.regRoot              = root;
        item.regKeyName           = keyName;
        item.regSubKey            = baseSubKey + L"\\" + keyName;
        item.regWow64Flag         = wow64Flag;
        item.is64Bit              = is64BitView;
        item.id                   = GetRootKeyShortName(root) + (is64BitView ? L"64\\" : L"32\\") + keyName;

        item.displayName          = displayName;
        item.publisher            = ReadRegString(hAppKey, L"Publisher");
        item.displayVersion       = ReadRegString(hAppKey, L"DisplayVersion");
        item.installDateIso       = ReadRegString(hAppKey, L"InstallDate");
        item.installLocation      = NormalizeDirPath(ReadRegString(hAppKey, L"InstallLocation"));
        item.installSource        = NormalizeDirPath(ReadRegString(hAppKey, L"InstallSource"));
        item.uninstallString      = uninstallStr.empty() ? quietUninstallStr : uninstallStr;
        item.quietUninstallString = quietUninstallStr;
        item.modifyPath           = ReadRegString(hAppKey, L"ModifyPath");
        item.displayIconPath      = ReadRegString(hAppKey, L"DisplayIcon");
        item.helpLink             = ReadRegString(hAppKey, L"HelpLink");
        item.urlInfoAbout         = ReadRegString(hAppKey, L"URLInfoAbout");

        DWORD winInstaller = 0;
        if (ReadRegDword(hAppKey, L"WindowsInstaller", winInstaller) && winInstaller == 1) {
            item.isMsi = true;
        }
        if (keyName.size() == 38 && keyName.front() == L'{' && keyName.back() == L'}') {
            item.msiProductCode = keyName;
            item.msiPackedGuid  = ConvertMsiGuidToPacked(keyName);
            if (!item.msiPackedGuid.empty()) item.isMsi = true;
        }

        DWORD noMod = 0, noRem = 0;
        if (ReadRegDword(hAppKey, L"NoModify", noMod) && noMod == 1) item.noModify = true;
        if (ReadRegDword(hAppKey, L"NoRemove", noRem) && noRem == 1) item.noRemove = true;

        DWORD estSizeKb = 0;
        if (ReadRegDword(hAppKey, L"EstimatedSize", estSizeKb) && estSizeKb > 0 && estSizeKb < 100000000u) {
            item.sizeBytes = static_cast<uint64_t>(estSizeKb) * 1024ULL;
            item.sizeCalculated = true;
        }

        FILETIME keyFt = ftWrite;
        ::RegQueryInfoKeyW(hAppKey, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &keyFt);
        ::RegCloseKey(hAppKey);

        // Apply CInstallLocationFinder & Date Resolver & FindTraced
        FindInstallLocation(item);
        ResolveInstallDate(item, keyFt);
        DetectTracedStatus(item);

        // Check XML Cache for pre-calculated folder size
        auto cacheIt = m_cache.find(item.id);
        if (cacheIt != m_cache.end()) {
            if (item.sizeBytes == 0 && cacheIt->second.sizeBytes > 0) {
                item.sizeBytes = cacheIt->second.sizeBytes;
                item.sizeCalculated = true;
            }
            if (item.installDateSortable == 0 && cacheIt->second.installDateSortable > 0) {
                item.installDateIso = cacheIt->second.installDateIso;
                item.installDateSortable = cacheIt->second.installDateSortable;
            }
        }

        outItems.push_back(std::move(item));
    }

    ::RegCloseKey(hUninstall);
}

void UninstallerEngine::EnrichFromMsiUserData(std::vector<UninstallItem>& items) {
    // Map packed GUID -> index in items
    std::unordered_map<std::wstring, size_t> packedMap;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].msiPackedGuid.empty()) {
            packedMap[items[i].msiPackedGuid] = i;
        }
    }

    const wchar_t* userDataPath = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\UserData\\S-1-5-18\\Products";
    HKEY hProducts = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, userDataPath, 0, KEY_READ | KEY_WOW64_64KEY, &hProducts) != ERROR_SUCCESS) {
        return;
    }

    DWORD idx = 0;
    wchar_t prodPacked[128] = {};
    DWORD len = 128;
    while (::RegEnumKeyExW(hProducts, idx, prodPacked, &len, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        ++idx;
        std::wstring packed(prodPacked, len);
        len = 128;

        std::wstring propPath = packed + L"\\InstallProperties";
        HKEY hProp = nullptr;
        if (::RegOpenKeyExW(hProducts, propPath.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hProp) == ERROR_SUCCESS) {
            auto it = packedMap.find(packed);
            if (it != packedMap.end()) {
                UninstallItem& app = items[it->second];
                if (app.installLocation.empty()) {
                    std::wstring loc = NormalizeDirPath(ReadRegString(hProp, L"InstallLocation"));
                    if (DirectoryExists(loc) && !IsSystemOrSharedFolder(loc)) {
                        app.installLocation = loc;
                    }
                }
                if (app.sizeBytes == 0) {
                    DWORD estKb = 0;
                    if (ReadRegDword(hProp, L"EstimatedSize", estKb) && estKb > 0) {
                        app.sizeBytes = (uint64_t)estKb * 1024ULL;
                        app.sizeCalculated = true;
                    }
                }
            }
            ::RegCloseKey(hProp);
        }
    }
    ::RegCloseKey(hProducts);
}

void UninstallerEngine::DeduplicateItems(std::vector<UninstallItem>& items) {
    // CUninstaller::WhichItemBetter - merge entries with identical DisplayName + Version (or same MSI ProductCode)
    std::vector<UninstallItem> result;
    result.reserve(items.size());

    std::unordered_map<std::wstring, size_t> seenByKey;
    for (auto& item : items) {
        std::wstring dedupKey;
        if (!item.msiProductCode.empty()) {
            dedupKey = L"MSI:" + ToLower(item.msiProductCode);
        } else {
            dedupKey = L"NAME:" + ToLower(item.displayName) + L"|" + ToLower(item.displayVersion);
        }

        auto it = seenByKey.find(dedupKey);
        if (it == seenByKey.end()) {
            seenByKey[dedupKey] = result.size();
            result.push_back(std::move(item));
        } else {
            UninstallItem& existing = result[it->second];
            // Security (S-03): an entry from a user-writable hive (HKCU) must never
            // supply the command, folder or registry key of a machine-wide (HKLM) entry.
            // If the machine entry comes second, it becomes the base and the user
            // entry may only fill cosmetic fields.
            if (existing.regRoot != HKEY_LOCAL_MACHINE && item.regRoot == HKEY_LOCAL_MACHINE) {
                std::swap(existing, item);
            }
            const bool sameTrust = (existing.regRoot == item.regRoot);
            // Merge missing fields into existing (prefer 64-bit view and non-MSI-stub UninstallString)
            if (sameTrust && existing.installLocation.empty() && !item.installLocation.empty())
                existing.installLocation = item.installLocation;
            if (existing.displayIconPath.empty() && !item.displayIconPath.empty())
                existing.displayIconPath = item.displayIconPath;
            if (existing.publisher.empty() && !item.publisher.empty())
                existing.publisher = item.publisher;
            if (existing.sizeBytes == 0 && item.sizeBytes > 0) {
                existing.sizeBytes = item.sizeBytes;
                existing.sizeCalculated = item.sizeCalculated;
            }
            if (existing.installDateSortable == 0 && item.installDateSortable > 0) {
                existing.installDateIso = item.installDateIso;
                existing.installDateSortable = item.installDateSortable;
            }
            if (!existing.is64Bit && item.is64Bit) {
                existing.is64Bit = true;
            }
            // Prefer non-msiexec custom bootstrapper uninstall string if available
            if (sameTrust &&
                ToLower(existing.uninstallString).find(L"msiexec") != std::wstring::npos &&
                ToLower(item.uninstallString).find(L"msiexec") == std::wstring::npos &&
                !item.uninstallString.empty()) {
                existing.uninstallString = item.uninstallString;
                existing.regRoot = item.regRoot;
                existing.regSubKey = item.regSubKey;
                existing.regKeyName = item.regKeyName;
                existing.regWow64Flag = item.regWow64Flag;
            }
        }
    }
    items = std::move(result);
}

void UninstallerEngine::ParseAppxManifest(const std::wstring& rootFolder, UninstallItem& item, std::wstring& logoRelPathOut) {
    std::wstring manifestPath = rootFolder + L"\\AppxManifest.xml";
    std::ifstream ifs(manifestPath, std::ios::binary);
    if (!ifs.is_open()) return;

    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    std::wstring xml = Utf8ToWide(content);

    auto extractTag = [&](const std::wstring& tag) -> std::wstring {
        std::wstring open = L"<" + tag + L">";
        std::wstring close = L"</" + tag + L">";
        size_t p1 = xml.find(open);
        if (p1 == std::wstring::npos) return L"";
        p1 += open.size();
        size_t p2 = xml.find(close, p1);
        if (p2 == std::wstring::npos) return L"";
        return Trim(XmlUnescape(xml.substr(p1, p2 - p1)));
    };

    std::wstring dispName = extractTag(L"DisplayName");
    if (!dispName.empty() && dispName.find(L"ms-resource:") == std::wstring::npos) {
        item.displayName = dispName;
    }
    std::wstring pubName = extractTag(L"PublisherDisplayName");
    if (!pubName.empty() && pubName.find(L"ms-resource:") == std::wstring::npos) {
        item.publisher = pubName;
    }
    logoRelPathOut = extractTag(L"Logo");
    if (logoRelPathOut.empty()) {
        // Check Square44x44Logo attribute
        size_t pos = xml.find(L"Square44x44Logo=\"");
        if (pos != std::wstring::npos) {
            pos += 17;
            size_t end = xml.find(L'"', pos);
            if (end != std::wstring::npos) {
                logoRelPathOut = xml.substr(pos, end - pos);
            }
        }
    }
}

std::wstring UninstallerEngine::ResolveScaledLogoFile(const std::wstring& rootFolder, const std::wstring& logoRelPath) {
    if (rootFolder.empty() || logoRelPath.empty()) return L"";
    std::wstring full = rootFolder + L"\\" + logoRelPath;
    if (FileExists(full)) return full;

    size_t dot = full.find_last_of(L'.');
    if (dot == std::wstring::npos) return L"";
    std::wstring stem = full.substr(0, dot);
    std::wstring ext  = full.substr(dot);

    const wchar_t* suffixes[] = {
        L".scale-100", L".scale-125", L".scale-150", L".scale-200", L".scale-400",
        L".targetsize-24", L".targetsize-32", L".targetsize-48", L".targetsize-256",
        L".targetsize-24_altform-unplated", L".targetsize-32_altform-unplated"
    };
    for (const wchar_t* sfx : suffixes) {
        std::wstring cand = stem + sfx + ext;
        if (FileExists(cand)) return cand;
    }
    return L"";
}

void UninstallerEngine::LoadMetroApps(std::vector<UninstallItem>& outItems) {
    const wchar_t* repoPath = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";
    HKEY hRepo = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, repoPath, 0, KEY_READ | KEY_WOW64_64KEY, &hRepo) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    wchar_t pkgKeyName[512] = {};
    DWORD pkgLen = 512;
    FILETIME ftWrite = {};

    while (::RegEnumKeyExW(hRepo, index, pkgKeyName, &pkgLen, nullptr, nullptr, nullptr, &ftWrite) == ERROR_SUCCESS) {
        ++index;
        std::wstring pkgFull(pkgKeyName, pkgLen);
        pkgLen = 512;

        HKEY hPkg = nullptr;
        if (::RegOpenKeyExW(hRepo, pkgFull.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hPkg) != ERROR_SUCCESS) {
            continue;
        }

        std::wstring rootFolder = NormalizeDirPath(ReadRegString(hPkg, L"PackageRootFolder"));
        std::wstring rawDisplayName = ReadRegString(hPkg, L"DisplayName");
        FILETIME keyFt = ftWrite;
        ::RegQueryInfoKeyW(hPkg, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &keyFt);
        ::RegCloseKey(hPkg);

        // Skip internal OS shell components in C:\Windows\SystemApps or framework packages
        std::wstring lowRoot = ToLower(rootFolder);
        if (lowRoot.find(L"\\windows\\systemapps\\") != std::wstring::npos ||
            lowRoot.find(L"\\windows\\immersivecontrolpanel") != std::wstring::npos ||
            lowRoot.find(L"\\windows\\printdialog") != std::wstring::npos ||
            lowRoot.find(L"\\windows\\miracastview") != std::wstring::npos) {
            continue;
        }
        std::wstring lowFull = ToLower(pkgFull);
        if (lowFull.find(L"microsoft.vclibs") != std::wstring::npos ||
            lowFull.find(L"microsoft.net.native") != std::wstring::npos ||
            lowFull.find(L"microsoft.ui.xaml") != std::wstring::npos ||
            lowFull.find(L"microsoft.windowsappruntime") != std::wstring::npos ||
            lowFull.find(L"microsoft.directxruntime") != std::wstring::npos ||
            lowFull.find(L"microsoft.services.store.engagement") != std::wstring::npos ||
            lowFull.find(L"microsoft.win32webviewhost") != std::wstring::npos) {
            continue;
        }

        // Parse PackageFullName: Name_Version_Arch_ResourceId_PublisherId
        std::vector<std::wstring> parts;
        size_t start = 0;
        while (start <= pkgFull.size()) {
            size_t u = pkgFull.find(L'_', start);
            if (u == std::wstring::npos) {
                parts.push_back(pkgFull.substr(start));
                break;
            }
            parts.push_back(pkgFull.substr(start, u - start));
            start = u + 1;
        }
        if (parts.size() < 2) continue;

        UninstallItem item;
        item.category          = AppCategory::StoreApp;
        item.id                = L"UWP\\" + pkgFull;
        item.packageFullName   = pkgFull;
        item.packageFamilyName = parts.front() + L"_" + parts.back();
        item.displayName       = parts[0];
        item.displayVersion    = parts[1];
        item.is64Bit           = (parts.size() >= 3 && ToLower(parts[2]) == L"x64");
        item.installLocation   = rootFolder;
        item.regRoot           = HKEY_CURRENT_USER;
        item.regSubKey         = std::wstring(repoPath) + L"\\" + pkgFull;
        item.regKeyName        = pkgFull;
        // Package names never contain quotes; reject any key name that would break the PowerShell literal
        if (pkgFull.find_first_of(L"'\"`$;&|") != std::wstring::npos) continue;
        item.uninstallString   = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Remove-AppxPackage -Package '" + pkgFull + L"'\"";

        if (!rawDisplayName.empty() && rawDisplayName.front() != L'@') {
            item.displayName = rawDisplayName;
        }

        std::wstring logoRel;
        if (!rootFolder.empty() && DirectoryExists(rootFolder)) {
            ParseAppxManifest(rootFolder, item, logoRel);
            std::wstring logoPath = ResolveScaledLogoFile(rootFolder, logoRel);
            if (!logoPath.empty()) {
                item.displayIconPath = logoPath;
            }
        }

        // Clean up technical package name if displayName is still dotted
        if (item.displayName.find(L"Microsoft.") == 0) {
            item.displayName = item.displayName.substr(10);
        }
        if (item.publisher.empty()) {
            item.publisher = (lowFull.find(L"microsoft.") == 0) ? L"Microsoft Corporation" : L"Windows Store";
        }

        ResolveInstallDate(item, keyFt);

        auto cacheIt = m_cache.find(item.id);
        if (cacheIt != m_cache.end() && cacheIt->second.sizeBytes > 0) {
            item.sizeBytes = cacheIt->second.sizeBytes;
            item.sizeCalculated = true;
        }

        outItems.push_back(std::move(item));
    }

    ::RegCloseKey(hRepo);
}

std::vector<UninstallItem> UninstallerEngine::LoadAllApplications() {
    StopBackgroundJobs();
    m_cancelJobs.store(false);

    std::vector<UninstallItem> desktopItems;
    desktopItems.reserve(512);

    const std::wstring uninstPath = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    // 1. HKLM 64-bit
    ScanUninstallHive(HKEY_LOCAL_MACHINE, uninstPath, KEY_WOW64_64KEY, true, desktopItems);
    // 2. HKLM 32-bit (WOW6432Node)
    ScanUninstallHive(HKEY_LOCAL_MACHINE, uninstPath, KEY_WOW64_32KEY, false, desktopItems);
    // 3. HKCU (Current User)
    ScanUninstallHive(HKEY_CURRENT_USER, uninstPath, KEY_WOW64_64KEY, true, desktopItems);

    // 4. Enrich from MSI internal UserData & Deduplicate
    EnrichFromMsiUserData(desktopItems);
    DeduplicateItems(desktopItems);

    // 5. Load Windows Store / Metro apps
    std::vector<UninstallItem> storeItems;
    LoadMetroApps(storeItems);

    desktopItems.insert(desktopItems.end(),
        std::make_move_iterator(storeItems.begin()),
        std::make_move_iterator(storeItems.end()));

    // Sort alphabetically by DisplayName by default
    std::sort(desktopItems.begin(), desktopItems.end(), [](const UninstallItem& a, const UninstallItem& b) {
        return ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str()) < 0;
    });

    return desktopItems;
}

uint64_t UninstallerEngine::CalculateDirectorySize(const std::wstring& dirPath, const std::atomic<bool>& cancelFlag) {
    if (dirPath.empty()) return 0;
    {
        // Store packages live in Program Files\WindowsApps\<pkg>: measuring them is safe (read-only walk)
        std::wstring low = ToLower(NormalizeDirPath(dirPath));
        size_t wa = low.find(L"\\windowsapps\\");
        bool insideStorePackage = (wa != std::wstring::npos && low.size() > wa + 13);
        if (!insideStorePackage && IsSystemOrSharedFolder(dirPath)) return 0;
    }

    uint64_t total = 0;
    std::vector<std::wstring> stack;
    stack.push_back(NormalizeDirPath(dirPath));

    size_t maxDirs = 4000; // Safety bound per app so huge SDKs don't stall
    size_t visitedDirs = 0;

    while (!stack.empty() && !cancelFlag.load() && visitedDirs < maxDirs) {
        std::wstring current = std::move(stack.back());
        stack.pop_back();
        ++visitedDirs;

        std::wstring pattern = current + L"\\*";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileExW(
            pattern.c_str(),
            FindExInfoBasic,
            &fd,
            FindExSearchNameMatch,
            nullptr,
            FIND_FIRST_EX_LARGE_FETCH
        );
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) {
                continue;
            }
            // Skip reparse points / junctions to avoid loops
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                continue;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                stack.push_back(current + L"\\" + fd.cFileName);
            } else {
                uint64_t fsize = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                total += fsize;
            }
        } while (::FindNextFileW(hFind, &fd) && !cancelFlag.load());

        ::FindClose(hFind);
    }
    return total;
}

HICON UninstallerEngine::ResolveApplicationIcon(const UninstallItem& item, int desiredPx) {
    auto tryLoadIconFromSpec = [&](const std::wstring& spec) -> HICON {
        if (spec.empty()) return nullptr;
        std::wstring expanded = Trim(ExpandEnvStrings(spec));

        // Check if PNG file (common for Windows Store / Metro apps)
        std::wstring low = ToLower(expanded);
        if (low.size() > 4 && low.substr(low.size() - 4) == L".png" && FileExists(expanded)) {
            Gdiplus::Bitmap bmp(expanded.c_str());
            if (bmp.GetLastStatus() == Gdiplus::Ok) {
                Gdiplus::Bitmap scaled(desiredPx, desiredPx, PixelFormat32bppARGB);
                Gdiplus::Graphics g(&scaled);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.DrawImage(&bmp, 0, 0, desiredPx, desiredPx);
                HICON hPngIcon = nullptr;
                if (scaled.GetHICON(&hPngIcon) == Gdiplus::Ok && hPngIcon != nullptr) {
                    return hPngIcon;
                }
            }
        }

        // Parse "path,index"
        std::wstring filePart = expanded;
        int iconIndex = 0;
        size_t comma = expanded.find_last_of(L',');
        if (comma != std::wstring::npos && comma > 3) {
            std::wstring idxPart = Trim(expanded.substr(comma + 1));
            if (!idxPart.empty() && (iswdigit(idxPart[0]) || idxPart[0] == L'-')) {
                iconIndex = _wtoi(idxPart.c_str());
                filePart = TrimQuotes(expanded.substr(0, comma));
            }
        } else {
            filePart = ExtractExecutableFromCommand(expanded);
        }

        if (filePart.empty() || !FileExists(filePart)) return nullptr;

        HICON hIcon = nullptr;
        UINT extracted = ::PrivateExtractIconsW(
            filePart.c_str(),
            iconIndex,
            desiredPx,
            desiredPx,
            &hIcon,
            nullptr,
            1,
            LR_DEFAULTCOLOR
        );
        if (extracted > 0 && hIcon != nullptr) {
            return hIcon;
        }
        if (iconIndex != 0) {
            extracted = ::PrivateExtractIconsW(
                filePart.c_str(),
                0,
                desiredPx,
                desiredPx,
                &hIcon,
                nullptr,
                1,
                LR_DEFAULTCOLOR
            );
            if (extracted > 0 && hIcon != nullptr) {
                return hIcon;
            }
        }
        return nullptr;
    };

    // 1. Try DisplayIcon
    if (HICON h = tryLoadIconFromSpec(item.displayIconPath)) return h;

    // 2. Try UninstallString executable (if not msiexec/powershell)
    if (!item.uninstallString.empty()) {
        std::wstring exe = ExtractExecutableFromCommand(item.uninstallString);
        std::wstring low = ToLower(exe);
        if (low.find(L"msiexec") == std::wstring::npos &&
            low.find(L"powershell") == std::wstring::npos &&
            low.find(L"cmd.exe") == std::wstring::npos &&
            low.find(L"rundll32") == std::wstring::npos) {
            if (HICON h = tryLoadIconFromSpec(exe)) return h;
        }
    }

    // 3. Try scanning InstallLocation for primary .exe
    if (!item.installLocation.empty() && DirectoryExists(item.installLocation)) {
        std::wstring pattern = item.installLocation + L"\\*.exe";
        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            std::wstring bestExe;
            do {
                std::wstring fnLow = ToLower(fd.cFileName);
                if (fnLow.find(L"unins") == std::wstring::npos &&
                    fnLow.find(L"crash") == std::wstring::npos &&
                    fnLow.find(L"update") == std::wstring::npos &&
                    fnLow.find(L"helper") == std::wstring::npos) {
                    bestExe = item.installLocation + L"\\" + fd.cFileName;
                    break;
                }
            } while (::FindNextFileW(hFind, &fd));
            ::FindClose(hFind);
            if (!bestExe.empty()) {
                if (HICON h = tryLoadIconFromSpec(bestExe)) return h;
            }
        }
    }

    return nullptr;
}

void UninstallerEngine::StartBackgroundEnrichment(
    HWND hNotifyWnd,
    std::vector<UninstallItem>& items,
    std::recursive_mutex& itemsMutex,
    int smallIconPx,
    int largeIconPx
) {
    StopBackgroundJobs();
    m_cancelJobs.store(false);

    // 1. Icon resolution job (CFindIconJob)
    m_iconThread = std::thread([this, hNotifyWnd, &items, &itemsMutex, smallIconPx, largeIconPx]() {
        try {
            size_t count = 0;
            {
                std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                count = items.size();
            }
            for (size_t i = 0; i < count && !m_cancelJobs.load(); ++i) {
                UninstallItem copyItem;
                {
                    std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                    if (i >= items.size()) break;
                    copyItem = items[i];
                }

                HICON hSmall = ResolveApplicationIcon(copyItem, smallIconPx);
                HICON hLarge = ResolveApplicationIcon(copyItem, largeIconPx);
                if (hSmall && !m_cancelJobs.load()) {
                    {
                        std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                        if (i < items.size() && items[i].id == copyItem.id) {
                            if (items[i].hLargeIcon) ::DestroyIcon(items[i].hLargeIcon);
                            items[i].hLargeIcon = hLarge;
                            hLarge = nullptr;
                        }
                    }
                    if (hLarge) ::DestroyIcon(hLarge);

                    if (::IsWindow(hNotifyWnd)) {
                        // Transfer ownership of hSmall to UI thread via lParam
                        if (!::PostMessageW(hNotifyWnd, WM_APP_ICON_READY, (WPARAM)i, (LPARAM)hSmall)) {
                            ::DestroyIcon(hSmall);
                        }
                    } else {
                        ::DestroyIcon(hSmall);
                    }
                } else {
                    if (hSmall) ::DestroyIcon(hSmall);
                    if (hLarge) ::DestroyIcon(hLarge);
                }
            }
        } catch (...) {
        }
    });

    // 2. Folder size calculation job (CFindSizeJob)
    m_sizeThread = std::thread([this, hNotifyWnd, &items, &itemsMutex]() {
        try {
            size_t count = 0;
            {
                std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                count = items.size();
            }
            bool anyUpdated = false;
            for (size_t i = 0; i < count && !m_cancelJobs.load(); ++i) {
                std::wstring id;
                std::wstring loc;
                bool needCalc = false;
                {
                    std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                    if (i >= items.size()) break;
                    id = items[i].id;
                    loc = items[i].installLocation;
                    needCalc = (items[i].sizeBytes == 0 && !loc.empty());
                }

                if (needCalc && !m_cancelJobs.load()) {
                    uint64_t calcBytes = CalculateDirectorySize(loc, m_cancelJobs);
                    if (!m_cancelJobs.load() && calcBytes > 0) {
                        {
                            std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                            if (i < items.size() && items[i].id == id) {
                                items[i].sizeBytes = calcBytes;
                                items[i].sizeCalculated = true;
                                anyUpdated = true;
                            }
                        }
                        if (::IsWindow(hNotifyWnd)) {
                            ::PostMessageW(hNotifyWnd, WM_APP_SIZE_READY, (WPARAM)i, 0);
                        }
                    }
                }
            }

            if (!m_cancelJobs.load() && anyUpdated) {
                std::vector<UninstallItem> snapshot;
                {
                    std::lock_guard<std::recursive_mutex> lk(itemsMutex);
                    snapshot = items;
                }
                SaveCacheToFile(snapshot);
            }
            if (!m_cancelJobs.load() && ::IsWindow(hNotifyWnd)) {
                ::PostMessageW(hNotifyWnd, WM_APP_SIZE_READY, (WPARAM)-1, 1);
            }
        } catch (...) {
        }
    });
}

bool UninstallerEngine::ExportToHtml(const std::wstring& filePath, const std::vector<UninstallItem>& items) {
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    uint64_t totalBytes = 0;
    for (const auto& it : items) totalBytes += it.sizeBytes;

    std::wstringstream ss;
    ss << L"<!DOCTYPE html>\n<html lang=\"" << TR(L"fr", L"en") << L"\">\n<head>\n<meta charset=\"UTF-8\">\n"
       << L"<title>" << TR(L"TNUninstaller - Liste des applications installées", L"TNUninstaller - Installed Applications Report") << L"</title>\n"
       << L"<style>\n"
       << L"body { font-family: 'Segoe UI', -apple-system, sans-serif; font-size: 13px; background: #eef1f5; color: #1c2430; margin: 24px; }\n"
       << L".card { background: #ffffff; border: 1px solid #d4dce6; border-radius: 6px; padding: 20px; box-shadow: 0 1px 3px rgba(0,0,0,0.04); }\n"
       << L"h1 { margin: 0 0 6px 0; font-size: 18px; color: #1c2430; }\n"
       << L".meta { color: #5c6878; margin-bottom: 16px; }\n"
       << L"table { width: 100%; border-collapse: collapse; }\n"
       << L"th { text-align: left; background: #f5f7fa; color: #5c6878; font-weight: 600; padding: 8px 10px; border-bottom: 2px solid #d4dce6; }\n"
       << L"td { padding: 7px 10px; border-bottom: 1px solid #eef1f5; }\n"
       << L"tr:hover td { background: #eaeef4; }\n"
       << L".right { text-align: right; }\n"
       << L"</style>\n</head>\n<body>\n<div class=\"card\">\n"
       << L"<h1>" << TR(L"TNUninstaller \u2014 Rapport des Applications Installées", L"TNUninstaller \u2014 Installed Applications Report") << L"</h1>\n"
       << L"<div class=\"meta\">Total : <strong>" << items.size() << L"</strong> " << TR(L"programmes | Espace occupé : ", L"programs | Total disk space: ") << L"<strong>"
       << FormatBytes(totalBytes) << L"</strong></div>\n"
       << L"<table>\n<thead><tr><th>" << TR(L"Nom du programme", L"Program Name") << L"</th><th>"
       << TR(L"Éditeur", L"Publisher") << L"</th><th>Version</th><th class=\"right\">"
       << TR(L"Taille", L"Size") << L"</th><th>" << TR(L"Installé le", L"Installed On") << L"</th><th>"
       << TR(L"Emplacement", L"Location") << L"</th></tr></thead>\n<tbody>\n";

    for (const auto& it : items) {
        ss << L"<tr><td><strong>" << XmlEscape(it.displayName) << L"</strong></td>"
           << L"<td>" << XmlEscape(it.publisher) << L"</td>"
           << L"<td>" << XmlEscape(it.displayVersion) << L"</td>"
           << L"<td class=\"right\">" << XmlEscape(FormatBytes(it.sizeBytes)) << L"</td>"
           << L"<td>" << XmlEscape(it.installDateIso) << L"</td>"
           << L"<td>" << XmlEscape(it.installLocation) << L"</td></tr>\n";
    }
    ss << L"</tbody>\n</table>\n</div>\n</body>\n</html>\n";

    std::string utf8 = WideToUtf8(ss.str());
    ofs.write(utf8.data(), utf8.size());
    return true;
}

bool UninstallerEngine::OpenRegistryKeyInRegEdit(HKEY root, const std::wstring& subKey) {
    std::wstring fullRegPath = L"Computer\\" + GetRootKeyFullName(root) + L"\\" + subKey;
    HKEY hRegeditApplet = nullptr;
    if (::RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit",
            0, nullptr, 0, KEY_WRITE, nullptr, &hRegeditApplet, nullptr) == ERROR_SUCCESS) {
        ::RegSetValueExW(
            hRegeditApplet,
            L"LastKey",
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(fullRegPath.c_str()),
            static_cast<DWORD>((fullRegPath.size() + 1) * sizeof(wchar_t))
        );
        ::RegCloseKey(hRegeditApplet);
    }

    static const std::wstring regeditPath = SystemToolPath(L"regedit.exe", false);
    HINSTANCE res = ::ShellExecuteW(nullptr, L"open", regeditPath.c_str(), L"/m", nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

bool UninstallerEngine::RemoveUninstallRegistryEntry(const UninstallItem& item, std::wstring& errOut) {
    if (item.regSubKey.empty()) {
        errOut = TR(L"Chemin de clé de registre vide.", L"Empty registry key path.");
        return false;
    }

    size_t lastSlash = item.regSubKey.find_last_of(L'\\');
    if (lastSlash == std::wstring::npos) return false;
    std::wstring parentSubKey = item.regSubKey.substr(0, lastSlash);
    std::wstring childKeyName = item.regSubKey.substr(lastSlash + 1);

    HKEY hParent = nullptr;
    LSTATUS st = ::RegOpenKeyExW(item.regRoot, parentSubKey.c_str(), 0, DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | item.regWow64Flag, &hParent);
    if (st != ERROR_SUCCESS) {
        errOut = TRS(L"Impossible d'ouvrir la clé parente (Code ", L"Failed to open parent key (Code ") +
                 std::to_wstring(st) + TR(L" - Droits Administrateur requis).", L" - Administrator privileges required).");
        return false;
    }

    st = ::RegDeleteTreeW(hParent, childKeyName.c_str());
    ::RegCloseKey(hParent);
    if (st != ERROR_SUCCESS) {
        errOut = TRS(L"Échec de suppression de la clé (Code ", L"Failed to delete registry key (Code ") +
                 std::to_wstring(st) + L").";
        return false;
    }
    return true;
}

} // namespace TN
