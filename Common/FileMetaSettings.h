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
