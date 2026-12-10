#pragma once
#include "../Core/Types.h"

namespace TN {

class UninstallProcess {
public:
    // Enumerate all running processes whose executable lies inside `installLocation`
    static std::vector<RunningProcessInfo> GetRunningProcessesInFolder(const std::wstring& installLocation);

    // Enumerate all running processes created strictly after `afterTime`
    static std::vector<RunningProcessInfo> GetRunningProcessesStartedAfter(const FILETIME& afterTime);

    // Terminate a running process by PID
    static bool TerminateProcessById(DWORD pid);

    // Terminate a process only if its PID still designates the same process (start time + image path)
    static bool TerminateProcessIfSame(const RunningProcessInfo& info);

    // Split a command line ("C:\path\uninst.exe" /arg1 /arg2) into executable + parameters
    static void SplitCommandLine(const std::wstring& cmdLine, std::wstring& exeOut, std::wstring& paramsOut);

    // Execute the uninstaller (or Modify command) and recursively wait for the process AND any spawned child/temp processes
    static bool ExecuteAndWaitForChildren(
        const UninstallItem& item,
        bool useModifyCommand,
        const std::atomic<bool>& cancelFlag,
        std::wstring& statusErrorOut
    );

private:
    static void WaitForProcessAndChildren(
        DWORD pid,
        HANDLE hProcess,
        const FILETIME& startTime,
        const std::wstring& installLocation,
        const std::atomic<bool>& cancelFlag,
        std::set<DWORD>& visitedPids
    );
};

} // namespace TN
