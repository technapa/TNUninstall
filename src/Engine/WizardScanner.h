#pragma once
#include "../Core/Types.h"

namespace TN {

struct RemovalSummary {
    size_t filesDeleted = 0;
    size_t dirsDeleted = 0;
    size_t regItemsDeleted = 0;
    size_t scheduledForReboot = 0;
    size_t errorsCount = 0;
};

// Search token derived from the app name / install folder.
// strong = specific enough to pre-check matches; weak (e.g. name with its version stripped,
// "Python 3.11" -> "Python") may be shared by other products, so matches are listed unchecked.
struct AppToken {
    std::wstring text;
    bool         strong = true;
};

class WizardScanner {
public:
    // Run all 4 scanners (CScannerNormal, CScannerMSI, CScannerMetro, CScannerCustomRules)
    static std::vector<LeftoverTraceItem> ScanAllLeftovers(
        const UninstallItem& item,
        const std::atomic<bool>& cancelFlag
    );

    // Delete all traces where trace.checked == true
    static RemovalSummary DeleteSelectedTraces(const std::vector<LeftoverTraceItem>& traces);

private:
    static std::vector<AppToken> BuildSafeTokens(const UninstallItem& item);
    static std::wstring ResolveShortcutTarget(const std::wstring& lnkPath);

    // 1. CScannerNormal
    static void ScanNormalFiles(
        const UninstallItem& item,
        const std::vector<AppToken>& appTokens,
        const std::atomic<bool>& cancelFlag,
        std::vector<LeftoverTraceItem>& outTraces,
        std::set<std::wstring>& seenPaths
    );
    static void ScanNormalRegistry(
        const UninstallItem& item,
        const std::vector<AppToken>& appTokens,
        const std::atomic<bool>& cancelFlag,
        std::vector<LeftoverTraceItem>& outTraces,
        std::set<std::wstring>& seenPaths
    );

    // 2. CScannerMSI
    static void ScanMsiTraces(
        const UninstallItem& item,
        const std::atomic<bool>& cancelFlag,
        std::vector<LeftoverTraceItem>& outTraces,
        std::set<std::wstring>& seenPaths
    );

    // 3. CScannerMetro
    static void ScanMetroTraces(
        const UninstallItem& item,
        const std::atomic<bool>& cancelFlag,
        std::vector<LeftoverTraceItem>& outTraces,
        std::set<std::wstring>& seenPaths
    );

    // 4. CScannerCustomRules
    static void ScanCustomRules(
        const UninstallItem& item,
        const std::atomic<bool>& cancelFlag,
        std::vector<LeftoverTraceItem>& outTraces,
        std::set<std::wstring>& seenPaths
    );
};

} // namespace TN
