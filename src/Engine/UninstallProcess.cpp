#include "UninstallProcess.h"
#include "UninstallerEngine.h"

namespace TN {

namespace {

bool QueryProcessImageAndTime(DWORD pid, std::wstring& fullPathOut, FILETIME& creationTimeOut) {
    HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t pathBuf[MAX_PATH * 2] = {};
    DWORD cch = (DWORD)(sizeof(pathBuf) / sizeof(wchar_t));
    if (::QueryFullProcessImageNameW(hProc, 0, pathBuf, &cch)) {
        fullPathOut.assign(pathBuf, cch);
    }

    FILETIME ftCreate = {}, ftExit = {}, ftKernel = {}, ftUser = {};
    if (::GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKernel, &ftUser)) {
        creationTimeOut = ftCreate;
    }

    ::CloseHandle(hProc);
    return !fullPathOut.empty();
}

bool PathStartsWithDir(const std::wstring& filePath, const std::wstring& dirPath) {
    if (filePath.empty() || dirPath.empty()) return false;
    std::wstring lowFile = ToLower(NormalizeDirPath(filePath));
    std::wstring lowDir  = ToLower(NormalizeDirPath(dirPath));
    if (lowDir.size() <= 3) return false;
    if (lowFile.size() <= lowDir.size()) return false;
    if (lowFile.compare(0, lowDir.size(), lowDir) == 0 && lowFile[lowDir.size()] == L'\\') {
        return true;
    }
    return false;
}

std::wstring TranslateEnglishUninstallerText(const std::wstring& src) {
    if (src.empty()) return src;
    std::wstring low = ToLower(src);

    // Exact button translations
    if (low == L"ok") return L"Valider";
    if (low == L"cancel" || low == L"&cancel") return L"Annuler";
    if (low == L"&yes" || low == L"yes") return L"&Oui";
    if (low == L"&no" || low == L"no") return L"&Non";
    if (low == L"&next >" || low == L"next >" || low == L"&next") return L"&Suivant >";
    if (low == L"< &back" || low == L"< back" || low == L"&back") return L"< &Précédent";
    if (low == L"&uninstall" || low == L"uninstall") return L"&Désinstaller";
    if (low == L"&remove" || low == L"remove") return L"&Supprimer";
    if (low == L"&finish" || low == L"finish" || low == L"&close" || low == L"close") return L"&Terminer";

    // Common Inno Setup / NSIS / InstallShield English sentences
    size_t posSure = low.find(L"are you sure you want to completely remove ");
    if (posSure != std::wstring::npos) {
        size_t posAnd = low.find(L" and all of its components");
        if (posAnd != std::wstring::npos && posAnd > posSure + 43) {
            std::wstring appName = src.substr(posSure + 43, posAnd - (posSure + 43));
            return L"Voulez-vous vraiment désinstaller complètement « " + appName + L" » et tous ses composants ?";
        }
        return L"Voulez-vous vraiment désinstaller complètement ce programme et tous ses composants ?";
    }

    size_t posRemoved = low.find(L" was successfully removed from your computer");
    if (posRemoved != std::wstring::npos) {
        std::wstring appName = src.substr(0, posRemoved);
        return L"« " + appName + L" » a été désinstallé avec succès de votre ordinateur.";
    }

    if (low.find(L"some elements could not be removed") != std::wstring::npos) {
        return L"Certains éléments n'ont pas pu être supprimés automatiquement (ils seront nettoyés par TNUninstaller à l'étape suivante).";
    }

    if (low.size() > 10 && low.substr(low.size() - 10) == L" uninstall") {
        std::wstring appName = src.substr(0, src.size() - 10);
        return L"Désinstallation \u2014 " + appName;
    }
    if (low.size() > 12 && low.substr(0, 10) == L"uninstall ") {
        std::wstring appName = src.substr(10);
        return L"Désinstallation \u2014 " + appName;
    }

    return src;
}

BOOL CALLBACK TranslateChildWndProc(HWND hChild, LPARAM) {
    wchar_t buf[1024] = {};
    if (::GetWindowTextW(hChild, buf, 1024) > 0) {
        std::wstring orig(buf);
        std::wstring tr = TranslateEnglishUninstallerText(orig);
        if (tr != orig) {
            ::SetWindowTextW(hChild, tr.c_str());
        }
    }
    return TRUE;
}

struct EnumUninstWndCtx {
    const std::set<DWORD>* pPids = nullptr;
};

BOOL CALLBACK TranslateTopWndProc(HWND hWnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumUninstWndCtx*>(lParam);
    if (!ctx || !ctx->pPids) return TRUE;

    DWORD wndPid = 0;
    ::GetWindowThreadProcessId(hWnd, &wndPid);
    if (ctx->pPids->count(wndPid) == 0) return TRUE;

    wchar_t titleBuf[512] = {};
    if (::GetWindowTextW(hWnd, titleBuf, 512) > 0) {
        std::wstring orig(titleBuf);
        std::wstring tr = TranslateEnglishUninstallerText(orig);
        if (tr != orig) {
            ::SetWindowTextW(hWnd, tr.c_str());
        }
    }
    ::EnumChildWindows(hWnd, TranslateChildWndProc, 0);
    return TRUE;
}

void TranslateExternalUninstallerWindows(const std::set<DWORD>& activePids) {
    if (activePids.empty()) return;
    EnumUninstWndCtx ctx{ &activePids };
    ::EnumWindows(TranslateTopWndProc, reinterpret_cast<LPARAM>(&ctx));
}

} // anonymous namespace

std::vector<RunningProcessInfo> UninstallProcess::GetRunningProcessesInFolder(const std::wstring& installLocation) {
    std::vector<RunningProcessInfo> result;
    if (installLocation.empty()) return result;
    // Never offer to close every process of a system or shared folder (C:\Program Files, a profile root...)
    // (Store package folders under WindowsApps are the exception: their running processes must be found.)
    if (UninstallerEngine::IsSystemOrSharedFolder(installLocation) &&
        !UninstallerEngine::IsStorePackageFolder(installLocation)) return result;

    HANDLE hSnap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return result;

    DWORD selfPid = ::GetCurrentProcessId();
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);

    if (::Process32FirstW(hSnap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == selfPid) continue;
            std::wstring fullPath;
            FILETIME ftCreate = {};
            if (QueryProcessImageAndTime(pe.th32ProcessID, fullPath, ftCreate)) {
                if (PathStartsWithDir(fullPath, installLocation)) {
                    RunningProcessInfo info;
                    info.pid          = pe.th32ProcessID;
                    info.parentPid    = pe.th32ParentProcessID;
                    info.exeName      = pe.szExeFile;
                    info.fullPath     = fullPath;
                    info.creationTime = ftCreate;
                    result.push_back(std::move(info));
                }
            }
        } while (::Process32NextW(hSnap, &pe));
    }

    ::CloseHandle(hSnap);
    return result;
}

std::vector<RunningProcessInfo> UninstallProcess::GetRunningProcessesStartedAfter(const FILETIME& afterTime) {
    std::vector<RunningProcessInfo> result;
    HANDLE hSnap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return result;

    DWORD selfPid = ::GetCurrentProcessId();
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);

    if (::Process32FirstW(hSnap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == selfPid) continue;
            std::wstring fullPath;
            FILETIME ftCreate = {};
            if (QueryProcessImageAndTime(pe.th32ProcessID, fullPath, ftCreate)) {
                if (::CompareFileTime(&ftCreate, &afterTime) >= 0) {
                    RunningProcessInfo info;
                    info.pid          = pe.th32ProcessID;
                    info.parentPid    = pe.th32ParentProcessID;
                    info.exeName      = pe.szExeFile;
                    info.fullPath     = fullPath;
                    info.creationTime = ftCreate;
                    result.push_back(std::move(info));
                }
            }
        } while (::Process32NextW(hSnap, &pe));
    }

    ::CloseHandle(hSnap);
    return result;
}

bool UninstallProcess::TerminateProcessById(DWORD pid) {
    HANDLE hProc = ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (!hProc) return false;
    BOOL ok = ::TerminateProcess(hProc, 1);
    ::WaitForSingleObject(hProc, 1500);
    ::CloseHandle(hProc);
    return ok != FALSE;
}

void UninstallProcess::SplitCommandLine(const std::wstring& cmdLine, std::wstring& exeOut, std::wstring& paramsOut) {
    std::wstring cmd = Trim(ExpandEnvStrings(cmdLine));
    exeOut.clear();
    paramsOut.clear();
    if (cmd.empty()) return;

    if (cmd.front() == L'"') {
        size_t qEnd = cmd.find(L'"', 1);
        if (qEnd != std::wstring::npos) {
            exeOut = Trim(cmd.substr(1, qEnd - 1));
            paramsOut = Trim(cmd.substr(qEnd + 1));
            return;
        }
    }

    std::wstring low = ToLower(cmd);
    size_t exePos = low.find(L".exe");
    if (exePos != std::wstring::npos) {
        size_t splitAt = exePos + 4;
        exeOut = Trim(cmd.substr(0, splitAt));
        if (splitAt < cmd.size()) {
            paramsOut = Trim(cmd.substr(splitAt));
        }
        return;
    }

    size_t sp = cmd.find(L' ');
    if (sp != std::wstring::npos) {
        exeOut = Trim(cmd.substr(0, sp));
        paramsOut = Trim(cmd.substr(sp + 1));
    } else {
        exeOut = cmd;
    }
}

void UninstallProcess::WaitForProcessAndChildren(
    DWORD pid,
    HANDLE hProcess,
    const FILETIME& startTime,
    const std::wstring& installLocation,
    const std::atomic<bool>& cancelFlag,
    std::set<DWORD>& visitedPids
) {
    if (pid == 0 || visitedPids.count(pid) != 0) {
        if (hProcess) ::CloseHandle(hProcess);
        return;
    }
    visitedPids.insert(pid);

    HANDLE hWait = hProcess;
    bool openedHere = false;
    if (!hWait) {
        hWait = ::OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
        openedHere = (hWait != nullptr);
    }

    if (hWait) {
        while (!cancelFlag.load()) {
            if (AppSettings::Instance().lang == AppLanguage::French) {
                TranslateExternalUninstallerWindows(visitedPids);
            }
            MSG msg = {};
            while (::PeekMessageW(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            DWORD waitRes = ::WaitForSingleObject(hWait, 100);
            if (waitRes == WAIT_OBJECT_0 || waitRes == WAIT_FAILED) {
                break;
            }
        }
        if (cancelFlag.load()) {
            ::TerminateProcess(hWait, 1);
        }
        if (openedHere || hProcess) {
            ::CloseHandle(hWait);
        }
    }

    if (cancelFlag.load()) return;

    // Brief pause to allow any stub child process in %TEMP% to initialize
    ::Sleep(250);

    std::wstring tempDir = ExpandEnvStrings(L"%TEMP%");
    auto recentProcs = GetRunningProcessesStartedAfter(startTime);

    for (const auto& proc : recentProcs) {
        if (cancelFlag.load()) break;
        if (visitedPids.count(proc.pid) != 0) continue;

        bool isChild = (proc.parentPid == pid);
        if (!isChild && !installLocation.empty()) {
            if (PathStartsWithDir(proc.fullPath, installLocation)) {
                isChild = true;
            }
        }
        if (!isChild && !tempDir.empty()) {
            // Check if it is an uninstaller helper spawned inside %TEMP% (e.g., _iu14D2N.tmp, Au_.exe, uninst.exe)
            if (PathStartsWithDir(proc.fullPath, tempDir)) {
                std::wstring lowName = ToLower(proc.exeName);
                if (lowName.find(L"unins") != std::wstring::npos ||
                    lowName.find(L"setup") != std::wstring::npos ||
                    lowName.find(L"_iu") != std::wstring::npos ||
                    lowName.find(L"au_") != std::wstring::npos ||
                    lowName.find(L".tmp") != std::wstring::npos) {
                    isChild = true;
                }
            }
        }

        if (isChild) {
            WaitForProcessAndChildren(proc.pid, nullptr, startTime, installLocation, cancelFlag, visitedPids);
        }
    }
}

bool UninstallProcess::ExecuteAndWaitForChildren(
    const UninstallItem& item,
    bool useModifyCommand,
    const std::atomic<bool>& cancelFlag,
    std::wstring& statusErrorOut
) {
    bool preferSilent = (!useModifyCommand && AppSettings::Instance().silentUninstall);

    std::wstring rawCmd;
    if (useModifyCommand && !item.modifyPath.empty()) {
        rawCmd = item.modifyPath;
    } else if (preferSilent && !item.quietUninstallString.empty()) {
        rawCmd = item.quietUninstallString;
    } else {
        rawCmd = item.uninstallString;
    }

    if (rawCmd.empty() && !item.msiProductCode.empty()) {
        rawCmd = L"msiexec.exe " + std::wstring(useModifyCommand ? L"/i " : L"/x ") + item.msiProductCode;
    }
    if (rawCmd.empty()) {
        statusErrorOut = TR(L"Aucune commande de désinstallation n'est définie pour ce programme.",
                            L"No uninstall command is defined for this program.");
        return false;
    }

    if (!useModifyCommand && item.isMsi && !item.msiProductCode.empty()) {
        std::wstring low = ToLower(rawCmd);
        if (low.find(L"msiexec") != std::wstring::npos) {
            rawCmd = L"msiexec.exe /x " + item.msiProductCode + (preferSilent ? L" /qb-! REBOOT=ReallySuppress" : L"");
        }
    }

    FILETIME startTime = {};
    ::GetSystemTimeAsFileTime(&startTime);

    std::wstring exePath, params;
    SplitCommandLine(rawCmd, exePath, params);

    if (preferSilent) {
        std::wstring lowExe = ToLower(exePath);
        std::wstring lowParams = ToLower(params);
        if (lowExe.find(L"unins") != std::wstring::npos &&
            lowExe.find(L".exe") != std::wstring::npos &&
            lowParams.find(L"silent") == std::wstring::npos) {
            if (!params.empty()) params += L" ";
            params += L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
        }
    }

    // Windows Installer: always the System32 copy, run from System32 (never from the install folder)
    bool isMsiexec = false;
    {
        std::wstring lowExe = ToLower(exePath);
        if (lowExe == L"msiexec" || lowExe == L"msiexec.exe") {
            exePath = SystemToolPath(L"msiexec.exe", true);
            isMsiexec = true;
        }
    }
    wchar_t sysDirBuf[MAX_PATH] = {};
    UINT sysLen = ::GetSystemDirectoryW(sysDirBuf, MAX_PATH);
    std::wstring sysDir = (sysLen > 0 && sysLen < MAX_PATH) ? std::wstring(sysDirBuf) : std::wstring();

    int showMode = (item.category == AppCategory::StoreApp) ? SW_HIDE : SW_SHOWNORMAL;

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb       = L"open";
    sei.lpFile       = exePath.c_str();
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.lpDirectory  = (isMsiexec && !sysDir.empty()) ? sysDir.c_str() : (item.installLocation.empty() ? nullptr : item.installLocation.c_str());
    sei.nShow        = showMode;

    if (!::ShellExecuteExW(&sei)) {
        DWORD err = ::GetLastError();
        statusErrorOut = TRS(L"Impossible de lancer le désinstalleur (Code Win32 : ",
                             L"Failed to launch uninstaller (Win32 Code: ") + std::to_wstring(err) + L").";
        return false;
    }

    DWORD pid = 0;
    if (sei.hProcess) {
        pid = ::GetProcessId(sei.hProcess);
    }

    std::set<DWORD> visitedPids;
    WaitForProcessAndChildren(pid, sei.hProcess, startTime, item.installLocation, cancelFlag, visitedPids);
    return true;
}

} // namespace TN
