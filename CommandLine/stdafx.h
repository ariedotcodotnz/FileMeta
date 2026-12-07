// stdafx.h : include file for standard system include files,
// or project specific include files that are used frequently, but
// are changed infrequently
//

#pragma once

#include "targetver.h"
#define WIN32_LEAN_AND_MEAN             // Exclude rarely-used stuff from Windows headers
// Windows Header Files:
#include <windows.h>

#include <stdio.h>
#include <tchar.h>      // __T(), used by the wide character version of TCLAP

// COM smart pointers come from the Windows SDK (WRL) rather than ATL, so that only the
// "Desktop development with C++" workload of Visual Studio is needed to build FileMeta.
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
