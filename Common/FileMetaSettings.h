// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Settings shared by the property handler, the context menu handler and the command line.
//
// They live in HKEY_LOCAL_MACHINE\SOFTWARE\FileMeta, where the Association Manager's Settings window writes them,
// and can be overridden for one user in HKEY_CURRENT_USER\Software\FileMeta. A missing value means the default.
// The 64-bit view of HKLM is always used, so that 32-bit and 64-bit programs see the same settings.

#pragma once

#include <windows.h>
#include <string>

namespace FileMetaSettings
{
    static const WCHAR KeyPath[] = L"Software\\FileMeta";

    // DWORD: 0 = no logging (default), 1 = log errors, 2 = log every call made to the property handler.
    // Logs are written to %LOCALAPPDATA%\FileMeta\Logs of the account that loads the handler.
    static const WCHAR LogLevel[] = L"LogLevel";

    // DWORD: the size in KB at which a log file is renamed to .old and a new one started (default 1024).
    // Only the current and one old file are kept, so the logs never use more than twice this.
    static const WCHAR LogMaxSizeKB[] = L"LogMaxSizeKB";

    // DWORD: how to load the property handler that FileMeta extends for a file type (the "chained" handler):
    //   0 = inside the calling program, as FileMeta 1.6 did;
    //   1 = automatic (default): in a separate COM surrogate process (dllhost.exe), unless the handler declares
    //       that it is safe in-process, or the surrogate cannot be started from the calling program;
    //   2 = always in a separate process; if that cannot be done, show only FileMeta's own properties.
    static const WCHAR ChainedHandlerIsolation[] = L"ChainedHandlerIsolation";

    // DWORD: 1 = put a file's Date Modified back after FileMeta has written its metadata (default 0).
    // Backup and sync programs that go by Date Modified will then not notice that the metadata has changed.
    static const WCHAR PreserveDateModified[] = L"PreserveDateModified";

    // DWORD: 1 = make the XML files that metadata is exported to hidden (default 0), so that they can be kept
    // beside the files they belong to, as a backup, without cluttering the folder (upstream issue #132).
    // The command line's --hidden switch does the same for one export.
    static const WCHAR HideExportedXml[] = L"HideExportedXml";

    inline bool ReadDword(HKEY root, REGSAM view, PCWSTR name, DWORD& value)
    {
        HKEY key;
        if (RegOpenKeyExW(root, KeyPath, 0, KEY_QUERY_VALUE | view, &key) != ERROR_SUCCESS)
            return false;
        DWORD type = 0, data = 0, cb = sizeof(data);
        LSTATUS status = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&data), &cb);
        RegCloseKey(key);
        if (status != ERROR_SUCCESS || type != REG_DWORD || cb != sizeof(data))
            return false;
        value = data;
        return true;
    }

    inline DWORD GetDword(PCWSTR name, DWORD defaultValue)
    {
        DWORD value;
        if (ReadDword(HKEY_CURRENT_USER, 0, name, value))
            return value;
        if (ReadDword(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, name, value))
            return value;
        return defaultValue;
    }
}

namespace FileMetaPaths
{
    inline bool IsExtended(const std::wstring& path)
    {
        return path.compare(0, 4, L"\\\\?\\") == 0 || path.compare(0, 4, L"\\\\.\\") == 0;
    }

    // Makes the path absolute and tidies it up, as Windows does for any path not in the \\?\ form
    inline std::wstring ToFullPath(const std::wstring& path)
    {
        if (IsExtended(path))
            return path;
        DWORD cch = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
        if (cch > 0)
        {
            std::wstring buffer(cch, L'\0');
            DWORD written = GetFullPathNameW(path.c_str(), cch, &buffer[0], nullptr);
            if (written > 0 && written < cch)
            {
                buffer.resize(written);
                return buffer;
            }
        }
        return path;
    }

    // Returns the path in the \\?\ form if it needs it, so that file system APIs accept it even when it is
    // longer than MAX_PATH. Some APIs add to the path, such as a stream name, so the form is used early.
    inline std::wstring ToExtendedPath(const std::wstring& path)
    {
        std::wstring full = ToFullPath(path);
        if (IsExtended(full) || full.size() < 200)
            return full;
        if (full.compare(0, 2, L"\\\\") == 0)
            return L"\\\\?\\UNC\\" + full.substr(2);
        return L"\\\\?\\" + full;
    }

    // Undoes ToExtendedPath
    inline std::wstring FromExtendedPath(const std::wstring& path)
    {
        if (path.compare(0, 8, L"\\\\?\\UNC\\") == 0)
            return L"\\\\" + path.substr(8);
        if (IsExtended(path))
            return path.substr(4);
        return path;
    }

    // Returns a path that StgOpenStorageEx can open. It accepts neither the \\?\ form nor a path of MAX_PATH
    // characters or more, so a long path is replaced by its short (8.3) form when the volume has short names.
    // If it cannot be made short enough, the long path is returned and opening it fails cleanly.
    inline std::wstring ToStoragePath(const std::wstring& path)
    {
        std::wstring full = FromExtendedPath(ToFullPath(path));
        if (full.size() < MAX_PATH)
            return full;

        std::wstring extended = ToExtendedPath(full);
        DWORD cch = GetShortPathNameW(extended.c_str(), nullptr, 0);
        if (cch > 0)
        {
            std::wstring buffer(cch, L'\0');
            DWORD written = GetShortPathNameW(extended.c_str(), &buffer[0], cch);
            if (written > 0 && written < cch)
            {
                buffer.resize(written);
                std::wstring shortPath = FromExtendedPath(buffer);
                if (shortPath.size() < MAX_PATH)
                    return shortPath;
            }
        }
        return full;
    }

    // The extension of the last component of the path, including the dot, or an empty string if it has none
    inline std::wstring GetExtension(const std::wstring& path)
    {
        size_t slash = path.find_last_of(L"\\/");
        size_t dot = path.find_last_of(L'.');
        if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash))
            return std::wstring();
        // Like PathFindExtension, treat a last component such as "Version 1.5 draft" as having no extension
        std::wstring ext = path.substr(dot);
        if (ext.find(L' ') != std::wstring::npos)
            return std::wstring();
        return ext;
    }
}

// Writing metadata to a file's alternate data streams updates its Date Modified. If the user has asked for that
// not to happen (setting PreserveDateModified, upstream issue #105), this remembers Date Modified before the write
// and puts it back afterwards. Restore must be called, or the object destroyed, after the metadata is closed.
class CPreserveDateModified
{
public:
    explicit CPreserveDateModified(const std::wstring& path) : _active(false)
    {
        if (FileMetaSettings::GetDword(FileMetaSettings::PreserveDateModified, 0) == 0)
            return;
        _path = FileMetaPaths::ToExtendedPath(path);
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExW(_path.c_str(), GetFileExInfoStandard, &data))
        {
            _lastWrite = data.ftLastWriteTime;
            _active = true;
        }
    }

    ~CPreserveDateModified()
    {
        Restore();
    }

    void Restore()
    {
        if (!_active)
            return;
        _active = false;
        HANDLE h = CreateFileW(_path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            SetFileTime(h, nullptr, nullptr, &_lastWrite);
            CloseHandle(h);
        }
    }

private:
    CPreserveDateModified(const CPreserveDateModified&) = delete;
    CPreserveDateModified& operator=(const CPreserveDateModified&) = delete;

    std::wstring _path;
    FILETIME _lastWrite;
    bool _active;
};
