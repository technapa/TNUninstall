#pragma once

#define IDI_MAIN_ICON 101

// Control IDs
#define IDC_SEARCH_EDIT      1001
#define IDC_APP_LISTVIEW     1002
#define IDC_STATUS_BAR       1003

// Topbar Mode Tabs & Zoom
#define IDM_MODE_UNINSTALLER 1901
#define IDM_MODE_CLEANER     1902
#define IDM_ZOOM_OUT         1903
#define IDM_ZOOM_RESET       1904
#define IDM_ZOOM_IN          1905
#define IDM_OPEN_OPTIONS     1906

// Uninstaller Ribbon Commands
#define IDM_VIEW_DESKTOP     2001
#define IDM_VIEW_STORE       2002
#define IDM_VIEW_ORPHANS     2003
#define IDM_VIEW_REFRESH     2004
#define IDM_VIEW_THEME       2005

#define IDM_ACT_UNINSTALL    2010
#define IDM_ACT_FORCE_REMOVE 2011
#define IDM_ACT_MODIFY       2012
#define IDM_ACT_REMOVE_ENTRY 2013

#define IDM_EXP_INSTALL_DIR  2020
#define IDM_EXP_REG_KEY      2021
#define IDM_EXP_GOOGLE       2022
#define IDM_EXP_EXPORT_HTML  2023
#define IDM_EXP_COPY_INFO    2024
#define IDM_EXP_ABOUT        2025

// System Cleaner Ribbon Commands
#define IDM_CLEAN_DISK        2101
#define IDM_CLEAN_DUPLICATES  2102
#define IDM_CLEAN_LARGE_FILES 2103
#define IDM_CLEAN_BROKEN      2104

#define IDM_CLEAN_SCAN        2110
#define IDM_CLEAN_PICK_DIR    2111
#define IDM_CLEAN_SEL_ALL     2112
#define IDM_CLEAN_SEL_NONE    2113
#define IDM_CLEAN_EXECUTE     2114
#define IDM_CLEAN_OPEN_DIR    2115

// Custom Window Messages
#define WM_APP_ICON_READY     (WM_APP + 10)
#define WM_APP_SIZE_READY     (WM_APP + 11)
#define WM_APP_UNINSTALL_DONE (WM_APP + 12)
#define WM_APP_SCAN_DONE      (WM_APP + 13)
#define WM_APP_CLEANER_DONE   (WM_APP + 14)
