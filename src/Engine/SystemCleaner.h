#pragma once
#include "../Core/Types.h"

namespace TN {

enum class AppMode {
    Uninstaller = 0,
    SystemCleaner = 1
};

enum class CleanerTool {
    DiskCleanup     = 0,
    DuplicateFinder = 1,
    LargeFiles      = 2,
    BrokenItems     = 3
};

struct CleanerItem {
    CleanerTool  tool = CleanerTool::DiskCleanup;
    std::wstring title;             // File name or Cleanup Rule Name
    std::wstring category;          // Category or Duplicate Group label
    std::wstring fullPath;          // Target directory or file path
    std::wstring detail;            // File count, hash, date, or status
    uint64_t     sizeBytes = 0;
    uint32_t     fileCount = 0;
    bool         checked = true;
    bool         isRecycleBin = false;
    bool         isDirectoryContents = false; // Clean contents of directory, keeping folder itself
    bool         isEmptyDirectory = false;
};

struct CleanerExecutionResult {
    size_t   itemsCleaned = 0;
    uint64_t bytesFreed = 0;
    size_t   errorsCount = 0;
    std::vector<size_t> recycleRefused;  // indexes kept because the Recycle Bin refused them
};

struct DiskSpaceInfo {
    std::wstring driveRoot = L"C:\\";
    uint64_t     totalBytes = 0;
    uint64_t     freeBytes = 0;
    uint64_t     usedBytes = 0;
    double       usedPercent = 0.0;
};

class SystemCleaner {
public:
    static DiskSpaceInfo QuerySystemDiskSpace();

    // Run scan for the requested CleanerTool
    static std::vector<CleanerItem> RunScan(
        CleanerTool tool,
        const std::wstring& customTargetDir,
        const std::atomic<bool>& cancelFlag
    );

    // Execute cleanup of checked items
    // True for Windows, Program Files, ProgramData, a whole drive, or anything containing them (S-14)
    static bool IsOsOrProgramsFolder(const std::wstring& dir);

    static CleanerExecutionResult ExecuteCleanup(
        const std::vector<CleanerItem>& items,
        bool forcePermanent = false
    );

private:
    static void ScanDiskCleanup(
        const std::atomic<bool>& cancelFlag,
        std::vector<CleanerItem>& outItems
    );

    static void ScanDuplicateFiles(
        const std::wstring& customTargetDir,
        const std::atomic<bool>& cancelFlag,
        std::vector<CleanerItem>& outItems
    );

    static void ScanLargeFiles(
        const std::wstring& customTargetDir,
        const std::atomic<bool>& cancelFlag,
        std::vector<CleanerItem>& outItems
    );

    static void ScanBrokenAndEmpty(
        const std::atomic<bool>& cancelFlag,
        std::vector<CleanerItem>& outItems
    );
};

} // namespace TN
