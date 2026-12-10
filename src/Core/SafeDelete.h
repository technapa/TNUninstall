#pragma once
// Handle-based deletion (security fix F-1).
//
// Every file or folder is opened WITHOUT following links (FILE_FLAG_OPEN_REPARSE_POINT),
// its type is read from the open handle, and it is deleted through that same handle.
// Folders are kept open without FILE_SHARE_DELETE while their content is removed, so they
// cannot be renamed or swapped for a junction in the meantime: what was checked is exactly
// what gets deleted. A link met on the way is removed as a link, never followed.
#include "Types.h"
#include <functional>

namespace TN {

struct SafeDeleteStats {
    size_t   files = 0;
    size_t   dirs = 0;
    size_t   errors = 0;
    size_t   rebootScheduled = 0;
    uint64_t bytes = 0;
};

namespace safedel_detail {

#ifndef FILE_DISPOSITION_FLAG_DELETE
#define FILE_DISPOSITION_FLAG_DELETE                    0x00000001
#define FILE_DISPOSITION_FLAG_POSIX_SEMANTICS           0x00000002
#define FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE 0x00000010
#endif

struct DispositionInfoEx { ULONG Flags; };

inline HANDLE OpenNoFollow(const std::wstring& path) {
    return ::CreateFileW(path.c_str(), DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | SYNCHRONIZE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE,  // no FILE_SHARE_DELETE: nobody can rename/replace it
                         nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}

inline bool GetAttrs(HANDLE h, DWORD& attrs) {
    FILE_ATTRIBUTE_TAG_INFO tag = {};
    if (!::GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag, sizeof(tag))) return false;
    attrs = tag.FileAttributes;
    return true;
}

inline bool DeleteByHandle(HANDLE h) {
    // Windows 10 1809+: POSIX delete (name removed at once) and read-only ignored
    DispositionInfoEx ex = { FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                             FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE };
    if (::SetFileInformationByHandle(h, static_cast<FILE_INFO_BY_HANDLE_CLASS>(21) /*FileDispositionInfoEx*/, &ex, sizeof(ex))) {
        return true;
    }
    // Older systems: clear read-only on the handle, then classic delete-on-close
    FILE_BASIC_INFO bi = {};
    if (::GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof(bi)) && (bi.FileAttributes & FILE_ATTRIBUTE_READONLY)) {
        bi.FileAttributes &= ~FILE_ATTRIBUTE_READONLY;
        if (bi.FileAttributes == 0) bi.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        ::SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof(bi));
    }
    FILE_DISPOSITION_INFO di = { TRUE };
    return ::SetFileInformationByHandle(h, FileDispositionInfo, &di, sizeof(di)) != FALSE;
}

inline void DeleteChildren(HANDLE /*hDirHeld*/, const std::wstring& dirPath, SafeDeleteStats& st, int depth) {
    if (depth > 200) { ++st.errors; return; }
    std::wstring pattern = dirPath + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = ::FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
        std::wstring full = dirPath + L"\\" + fd.cFileName;
        HANDLE h = OpenNoFollow(full);
        if (h == INVALID_HANDLE_VALUE) {
            // In use: a plain file may be removed at next reboot; anything else is skipped
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0 &&
                ::MoveFileExW(full.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) {
                ++st.rebootScheduled;
            } else {
                ++st.errors;
            }
            continue;
        }
        DWORD attrs = 0;
        if (!GetAttrs(h, attrs)) { ::CloseHandle(h); ++st.errors; continue; }
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            // Junction / symbolic link: remove the link itself, never what it points to
            if (DeleteByHandle(h)) { (attrs & FILE_ATTRIBUTE_DIRECTORY) ? ++st.dirs : ++st.files; }
            else ++st.errors;
        } else if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            DeleteChildren(h, full, st, depth + 1);
            if (DeleteByHandle(h)) ++st.dirs;
            else ++st.errors;
        } else {
            LARGE_INTEGER sz = {};
            ::GetFileSizeEx(h, &sz);
            if (DeleteByHandle(h)) { ++st.files; st.bytes += static_cast<uint64_t>(sz.QuadPart); }
            else ++st.errors;
        }
        ::CloseHandle(h);
    } while (::FindNextFileW(hFind, &fd));
    ::FindClose(hFind);
}

} // namespace safedel_detail

// Deletes ONE file (or a link) through its handle. Refuses if the path now designates a real
// folder (it may have been swapped since the scan): a folder is never removed by this call.
inline bool SafeDeleteSingleFile(const std::wstring& path, SafeDeleteStats& st,
                                 const std::function<bool(const std::wstring&)>& validateFinal = nullptr) {
    using namespace safedel_detail;
    HANDLE h = OpenNoFollow(path);
    if (h == INVALID_HANDLE_VALUE) { ++st.errors; return false; }
    if (validateFinal) {
        wchar_t buf[2048] = {};
        DWORD n = ::GetFinalPathNameByHandleW(h, buf, 2047, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0 || n >= 2047 || !validateFinal(StripLongPathPrefix(buf))) {
            ::CloseHandle(h);
            ++st.errors;
            return false;
        }
    }
    DWORD attrs = 0;
    bool ok = false;
    if (GetAttrs(h, attrs) &&
        !((attrs & FILE_ATTRIBUTE_DIRECTORY) && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT))) {
        LARGE_INTEGER sz = {};
        if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) ::GetFileSizeEx(h, &sz);
        ok = DeleteByHandle(h);
        if (ok) { ++st.files; st.bytes += static_cast<uint64_t>(sz.QuadPart); }
    }
    if (!ok) ++st.errors;
    ::CloseHandle(h);
    return ok;
}

// Deletes `path` (a folder: its content, then itself if removeRoot; a file or a link: itself).
// `validateFinal`, if given, receives the real path of the opened root (links and 8.3 names
// resolved by Windows from the handle); returning false aborts without deleting anything.
inline bool SafeDeleteTree(const std::wstring& path, bool removeRoot, SafeDeleteStats& st,
                           const std::function<bool(const std::wstring&)>& validateFinal = nullptr) {
    using namespace safedel_detail;
    HANDLE h = OpenNoFollow(path);
    if (h == INVALID_HANDLE_VALUE) {
        if (::GetLastError() != ERROR_FILE_NOT_FOUND && ::GetLastError() != ERROR_PATH_NOT_FOUND) ++st.errors;
        return false;
    }
    if (validateFinal) {
        wchar_t buf[2048] = {};
        DWORD n = ::GetFinalPathNameByHandleW(h, buf, 2047, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0 || n >= 2047 || !validateFinal(StripLongPathPrefix(buf))) {
            ::CloseHandle(h);
            ++st.errors;
            return false;
        }
    }
    DWORD attrs = 0;
    if (!GetAttrs(h, attrs)) { ::CloseHandle(h); ++st.errors; return false; }
    bool ok = true;
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        // The starting point itself is a link: only the link may go
        if (removeRoot && DeleteByHandle(h)) { (attrs & FILE_ATTRIBUTE_DIRECTORY) ? ++st.dirs : ++st.files; }
        else { ++st.errors; ok = false; }
    } else if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        DeleteChildren(h, path, st, 0);
        if (removeRoot) {
            if (DeleteByHandle(h)) ++st.dirs;
            else { ok = false; }
        }
    } else if (removeRoot) {
        LARGE_INTEGER sz = {};
        ::GetFileSizeEx(h, &sz);
        if (DeleteByHandle(h)) { ++st.files; st.bytes += static_cast<uint64_t>(sz.QuadPart); }
        else { ++st.errors; ok = false; }
    }
    ::CloseHandle(h);
    return ok;
}

} // namespace TN
