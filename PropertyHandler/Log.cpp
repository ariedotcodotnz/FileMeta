// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include "Log.h"
#include "..\Common\FileMetaSettings.h"
#include <shlobj.h>
#include <propvarutil.h>
#include <strsafe.h>
#include <cstdarg>
#include <vector>

namespace
{
    // How often the settings are looked at again, so that logging can be turned on or off without restarting Explorer
    const ULONGLONG SettingsRefreshMs = 10 * 1000;

    volatile LONG     s_level = 0;
    volatile LONG     s_maxSizeKB = 1024;
    volatile LONG64   s_settingsReadAt = 0;   // GetTickCount64() + 1 when last read, 0 if never

    SRWLOCK           s_writeLock = SRWLOCK_INIT;

    void RefreshSettings()
    {
        ULONGLONG now = GetTickCount64();
        LONG64 readAt = s_settingsReadAt;
        if (readAt != 0 && now + 1 - static_cast<ULONGLONG>(readAt) < SettingsRefreshMs)
            return;

        DWORD level = FileMetaSettings::GetDword(FileMetaSettings::LogLevel, 0);
        DWORD maxSizeKB = FileMetaSettings::GetDword(FileMetaSettings::LogMaxSizeKB, 1024);
        if (maxSizeKB < 16)
            maxSizeKB = 16;
        if (maxSizeKB > 1024 * 1024)
            maxSizeKB = 1024 * 1024;

        InterlockedExchange(&s_level, static_cast<LONG>(level));
        InterlockedExchange(&s_maxSizeKB, static_cast<LONG>(maxSizeKB));
        InterlockedExchange64(&s_settingsReadAt, static_cast<LONG64>(now + 1));
    }

    std::wstring LogDirectory()
    {
        std::wstring dir;
        PWSTR pszLocalAppData = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &pszLocalAppData)))
        {
            dir = pszLocalAppData;
            CoTaskMemFree(pszLocalAppData);
            dir += L"\\FileMeta";
            CreateDirectoryW(dir.c_str(), nullptr);
            dir += L"\\Logs";
            CreateDirectoryW(dir.c_str(), nullptr);
        }
        return dir;
    }

    std::wstring ProcessName()
    {
        WCHAR path[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
        PCWSTR name = wcsrchr(path, L'\\');
        return name ? name + 1 : path;
    }

    std::string ToUtf8(const std::wstring& text)
    {
        if (text.empty())
            return std::string();
        int cb = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string result(cb > 0 ? cb : 0, '\0');
        if (cb > 0)
            WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &result[0], cb, nullptr, nullptr);
        return result;
    }
}

bool LogEnabled(LogLevel level)
{
    RefreshSettings();
    return static_cast<LONG>(level) <= s_level && level != LogLevel::Off;
}

void LogWrite(PCWSTR format, ...)
{
    // Logging must never be the thing that breaks the calling program
    try
    {
        WCHAR message[1024];
        va_list args;
        va_start(args, format);
        _vsnwprintf_s(message, ARRAYSIZE(message), _TRUNCATE, format, args);
        va_end(args);

        SYSTEMTIME st;
        GetLocalTime(&st);
        WCHAR prefix[128];
        StringCchPrintfW(prefix, ARRAYSIZE(prefix), L"%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu:%lu] ",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            GetCurrentProcessId(), GetCurrentThreadId());

        static const std::wstring processName = ProcessName();
        std::string line = ToUtf8(std::wstring(prefix) + processName + L" " + message + L"\r\n");

        static const std::wstring directory = LogDirectory();
        if (directory.empty())
            return;
        std::wstring logPath = directory + L"\\PropertyHandler.log";

        AcquireSRWLockExclusive(&s_writeLock);

        // Start a new file when this one is too big, keeping just the one before it.
        // Several processes can be logging at once; if two roll the file over together, a few lines may be lost.
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExW(logPath.c_str(), GetFileExInfoStandard, &data))
        {
            ULONGLONG size = (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            if (size >= static_cast<ULONGLONG>(s_maxSizeKB) * 1024)
                MoveFileExW(logPath.c_str(), (logPath + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        }

        HANDLE h = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            DWORD written;
            WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
            CloseHandle(h);
        }

        ReleaseSRWLockExclusive(&s_writeLock);
    }
    catch (...)
    {
    }
}

std::wstring FormatGuid(REFGUID guid)
{
    WCHAR buffer[40];
    if (StringFromGUID2(guid, buffer, ARRAYSIZE(buffer)) == 0)
        return L"{?}";
    return buffer;
}

std::wstring FormatVariant(REFPROPVARIANT propvar)
{
    PWSTR psz = nullptr;
    if (SUCCEEDED(PropVariantToStringAlloc(propvar, &psz)))
    {
        std::wstring result(psz);
        CoTaskMemFree(psz);
        if (result.size() > 200)
            result = result.substr(0, 200) + L"...";
        return result;
    }
    return L"???";
}

std::wstring PropName(REFPROPERTYKEY key)
{
    std::wstring result;
    IPropertyDescription *pPropDesc = nullptr;
    if (SUCCEEDED(PSGetPropertyDescription(key, IID_PPV_ARGS(&pPropDesc))))
    {
        PWSTR pszName = nullptr;
        if (SUCCEEDED(pPropDesc->GetCanonicalName(&pszName)))
        {
            result = pszName;
            CoTaskMemFree(pszName);
        }
        pPropDesc->Release();
    }
    if (result.empty())
    {
        WCHAR buffer[80];
        StringCchPrintfW(buffer, ARRAYSIZE(buffer), L"%s %lu", FormatGuid(key.fmtid).c_str(), key.pid);
        result = buffer;
    }
    return result;
}
