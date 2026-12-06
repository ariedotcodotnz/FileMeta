// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Loading the property handler that FileMeta extends for a file type (the "chained" handler).
//
// FileMeta's own handler has to run inside the calling process (DisableProcessIsolation), because it opens files
// by path. FileMeta 1.6 then loaded the chained handler into the same process, typically Explorer, although most
// third-party property handlers, such as Adobe's for PDF, expect Windows to run them in a separate, isolated
// process. When one of them crashed or misbehaved, it took Explorer with it (upstream issues #44, #69, #76, #78,
// #85, #90, #101 and #129).
//
// Now, unless the chained handler declares that it is safe in-process, it is loaded into a COM surrogate process
// (dllhost.exe) by CChainedHandlerHost, a small class in this same DLL. If that handler crashes, the surrogate
// goes, Explorer stays, and FileMeta's own properties are still shown. See the ChainedHandlerIsolation setting.

#pragma once

#include <windows.h>
#include <propsys.h>
#include <string>

#ifdef _WIN64
class DECLSPEC_UUID("1D453596-E36A-46EB-9225-B0F0844463C6") CChainedHandlerHost;
#define FILEMETA_CHAINED_HOST_APPID L"{3CAE7EE6-E1F1-4436-A503-E10EF6412041}"
#else
class DECLSPEC_UUID("27422467-5C0B-418E-BBE7-7573FDA1EACC") CChainedHandlerHost;
#define FILEMETA_CHAINED_HOST_APPID L"{B8289101-A4F4-4EA9-AA8B-52B3DE362005}"
#endif

HRESULT CChainedHandlerHost_CreateInstance(REFIID riid, void **ppv);
HRESULT RegisterChainedHandlerHost();
HRESULT UnregisterChainedHandlerHost();

// Finds the chained property handler configured for the file's extension, if there is one, and creates and
// initializes it read-only, in a separate process where the ChainedHandlerIsolation setting calls for it.
// Returns S_FALSE and no store when there is no chained handler.
HRESULT CreateChainedStore(const std::wstring& path, IPropertyStore** ppStore);
