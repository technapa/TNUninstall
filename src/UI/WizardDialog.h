#pragma once
#include "../Core/Types.h"
#include "Theme.h"
#include "../Engine/WizardScanner.h"

namespace TN {

struct CustomMenuEntry {
    int          cmdId       = 0;
    std::wstring label;
    std::wstring shortcut;
    bool         isSeparator = false;
    bool         isDanger    = false;
    bool         isPrimary   = false;
    bool         isDisabled  = false;
};

struct OptionsResult {
    bool changed                = false;
    bool clearCacheRequested    = false;
    bool relaunchAdminRequested = false;
};

class WizardDialog {
public:
    static bool ShowModal(
        HWND hParent,
        const UninstallItem& item,
        bool isForceRemovalMode,
        const ThemePalette& theme,
        float scale = 1.5f
    );

    static bool ShowConfirmModal(
        HWND hParent,
        const std::wstring& title,
        const std::wstring& subtitle,
        const std::wstring& message,
        const std::wstring& confirmBtnLabel,
        const std::wstring& cancelBtnLabel,
        bool isDanger,
        const ThemePalette& theme,
        float scale = 1.5f
    );

    static void ShowMessageModal(
        HWND hParent,
        const std::wstring& title,
        const std::wstring& subtitle,
        const std::wstring& message,
        const ThemePalette& theme,
        float scale = 1.5f
    );

    static int ShowContextMenuModal(
        HWND hParent,
        POINT ptScreen,
        const std::vector<CustomMenuEntry>& entries,
        const ThemePalette& theme,
        float scale = 1.5f
    );

    static OptionsResult ShowOptionsModal(
        HWND hParent,
        bool isAdmin,
        float scale = 1.5f
    );
};

} // namespace TN
