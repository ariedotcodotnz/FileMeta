// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Diagnostic logging for the property handler.
//
// Logging is off unless the LogLevel setting is turned on (see Common\FileMetaSettings.h), because the handler
// is called for every file that Explorer or the search indexer looks at, and FileMeta 1.6.0.4 wrote an
// unbounded log to C:\FilemetaLogs on every call (issue #147).
//
// The LOG_ macros evaluate their arguments only when logging at that level is on, so it is fine to pass
// expressions such as PropName(key).c_str() to them.

#pragma once

#include <windows.h>
#include <propsys.h>
#include <string>

enum class LogLevel : DWORD
{
    Off = 0,
    Errors = 1,
    Verbose = 2,
};

bool LogEnabled(LogLevel level);
void LogWrite(PCWSTR format, ...);

#define LOG_ERROR(...)   do { if (LogEnabled(LogLevel::Errors))  LogWrite(__VA_ARGS__); } while (0)
#define LOG_VERBOSE(...) do { if (LogEnabled(LogLevel::Verbose)) LogWrite(__VA_ARGS__); } while (0)

// Helpers for building log messages
std::wstring FormatGuid(REFGUID guid);
std::wstring FormatVariant(REFPROPVARIANT propvar);
std::wstring PropName(REFPROPERTYKEY key);
