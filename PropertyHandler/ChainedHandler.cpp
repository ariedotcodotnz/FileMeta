// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include <windows.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include "dll.h"
#include "ChainedHandler.h"
#include "RegisterExtension.h"
#include "Log.h"
#include "..\Common\FileMetaSettings.h"

static const WCHAR* ChainedHandlerHostDescription = L"File Metadata Chained Property Handler Host";

// Used to initialize the host through IPropertyStore alone, should IInitializeWithFile not be marshallable
static const PROPERTYKEY PKEY_FileMeta_ChainedHostInitialize =
    { { 0x08BB5511, 0xE468, 0x4DDE, { 0xBB, 0x07, 0xAB, 0x1C, 0xA6, 0xD3, 0x1E, 0x1F } }, 2 };

namespace
{
    // The property handler and host classes of both the 64-bit and 32-bit FileMeta
    bool IsFileMetaClsid(REFCLSID clsid)
    {
        static const CLSID fileMetaClasses[] =
        {
            { 0xD06391EE, 0x2FEB, 0x419B, { 0x96, 0x67, 0xAD, 0x16, 0x0D, 0x08, 0x49, 0xF3 } },
            { 0x60211757, 0xEF87, 0x465E, { 0xB6, 0xC1, 0xB3, 0x7C, 0xF9, 0x82, 0x95, 0xF9 } },
            { 0x1D453596, 0xE36A, 0x46EB, { 0x92, 0x25, 0xB0, 0xF0, 0x84, 0x44, 0x63, 0xC6 } },
            { 0x27422467, 0x5C0B, 0x418E, { 0xBB, 0xE7, 0x75, 0x73, 0xFD, 0xA1, 0xEA, 0xCC } },
        };
        for (const CLSID& c : fileMetaClasses)
            if (c == clsid)
                return true;
        return false;
    }

    // Reads the CLSID of the chained handler for the extension, which the Association Manager saves
    // in a Chained value when it puts FileMeta's handler in place of the original one
    bool GetChainedHandlerClsid(const std::wstring& path, CLSID* pclsid)
    {
        std::wstring ext = FileMetaPaths::GetExtension(path);
        if (ext.empty())
            return false;

        WCHAR szBuf[64];
        DWORD cb = sizeof(szBuf);
        std::wstring keyName = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PropertySystem\\PropertyHandlers\\" + ext;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, keyName.c_str(), L"Chained", RRF_RT_REG_SZ, NULL, szBuf, &cb) != ERROR_SUCCESS)
            return false;
        if (FAILED(CLSIDFromString(szBuf, pclsid)))
            return false;

        // Chaining to ourselves would recurse until the stack ran out
        if (IsFileMetaClsid(*pclsid))
        {
            LOG_ERROR(L"Ignoring chained handler for %s, which is FileMeta itself", ext.c_str());
            return false;
        }
        return true;
    }

    // A handler that sets DisableProcessIsolation says that it is designed to run inside the calling process
    bool HandlerAllowsInProcess(REFCLSID clsid)
    {
        WCHAR szClsid[40];
        StringFromGUID2(clsid, szClsid, ARRAYSIZE(szClsid));
        std::wstring keyName = std::wstring(L"CLSID\\") + szClsid;
        DWORD value = 0, cb = sizeof(value);
        return RegGetValueW(HKEY_CLASSES_ROOT, keyName.c_str(), L"DisableProcessIsolation", RRF_RT_REG_DWORD, NULL, &value, &cb) == ERROR_SUCCESS
            && value != 0;
    }

    // Initializes a handler read-only, by path if it supports that, otherwise with a stream
    HRESULT InitializeHandler(IPropertyStore* pStore, const std::wstring& path)
    {
        IInitializeWithFile *pInitWithFile;
        HRESULT hr = pStore->QueryInterface(IID_PPV_ARGS(&pInitWithFile));
        if (SUCCEEDED(hr))
        {
            hr = pInitWithFile->Initialize(path.c_str(), STGM_READ);
            pInitWithFile->Release();
            return hr;
        }

        IInitializeWithStream *pInitWithStream;
        hr = pStore->QueryInterface(IID_PPV_ARGS(&pInitWithStream));
        if (SUCCEEDED(hr))
        {
            IStream *pStream;
            hr = SHCreateStreamOnFileEx(FileMetaPaths::ToExtendedPath(path).c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, NULL, &pStream);
            if (SUCCEEDED(hr))
            {
                hr = pInitWithStream->Initialize(pStream, STGM_READ);
                pStream->Release();
            }
            pInitWithStream->Release();
        }
        return hr;
    }

    // Creates the chained handler in the current process
    HRESULT CreateInProcess(REFCLSID clsid, const std::wstring& path, IPropertyStore** ppStore)
    {
        IPropertyStore* pStore = NULL;
        HRESULT hr = CoCreateInstance(clsid, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pStore));
        if (SUCCEEDED(hr))
        {
            hr = InitializeHandler(pStore, path);
            if (SUCCEEDED(hr))
                *ppStore = pStore;
            else
                pStore->Release();
        }
        return hr;
    }

    // Creates the chained handler in a COM surrogate process, through CChainedHandlerHost.
    // *pfActivated says whether the surrogate could be started at all.
    HRESULT CreateOutOfProcess(const std::wstring& path, IPropertyStore** ppStore, bool* pfActivated)
    {
        *pfActivated = false;
        IPropertyStore* pHost = NULL;
        HRESULT hr = CoCreateInstance(__uuidof(CChainedHandlerHost), NULL, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&pHost));
        if (FAILED(hr))
            return hr;
        *pfActivated = true;

        IInitializeWithFile* pInit = NULL;
        if (SUCCEEDED(pHost->QueryInterface(IID_PPV_ARGS(&pInit))))
        {
            hr = pInit->Initialize(path.c_str(), STGM_READ);
            pInit->Release();
        }
        else
        {
            PROPVARIANT pv;
            hr = InitPropVariantFromString(path.c_str(), &pv);
            if (SUCCEEDED(hr))
            {
                hr = pHost->SetValue(PKEY_FileMeta_ChainedHostInitialize, pv);
                PropVariantClear(&pv);
            }
        }

        if (SUCCEEDED(hr))
            *ppStore = pHost;
        else
            pHost->Release();
        return hr;
    }
}

HRESULT CreateChainedStore(const std::wstring& path, IPropertyStore** ppStore)
{
    *ppStore = NULL;
    CLSID clsid;
    if (!GetChainedHandlerClsid(path, &clsid))
        return S_FALSE;

    DWORD isolation = FileMetaSettings::GetDword(FileMetaSettings::ChainedHandlerIsolation, 1);
    bool inProcess = isolation == 0 || (isolation == 1 && HandlerAllowsInProcess(clsid));
    HRESULT hr;

    if (!inProcess)
    {
        LOG_VERBOSE(L"Loading chained property handler %s for '%s' in a separate process", FormatGuid(clsid).c_str(), path.c_str());
        bool activated;
        hr = CreateOutOfProcess(path, ppStore, &activated);
        if (SUCCEEDED(hr))
            return hr;

        if (activated || isolation == 2)
        {
            // The chained handler itself failed, or might have crashed, so do not try it in this process
            LOG_ERROR(L"Chained property handler %s for '%s' failed in a separate process with 0x%08X", FormatGuid(clsid).c_str(), path.c_str(), hr);
            return hr;
        }

        // The surrogate could not be started, for example from a restricted process such as the search
        // indexer's filter host. Do what FileMeta 1.6 did rather than lose the chained properties.
        LOG_ERROR(L"Could not start the chained handler host (0x%08X), so loading %s in-process", hr, FormatGuid(clsid).c_str());
    }

    LOG_VERBOSE(L"Loading chained property handler %s for '%s' in-process", FormatGuid(clsid).c_str(), path.c_str());
    hr = CreateInProcess(clsid, path, ppStore);
    if (FAILED(hr))
        LOG_ERROR(L"Initializing chained property handler %s for '%s' failed with 0x%08X", FormatGuid(clsid).c_str(), path.c_str(), hr);
    return hr;
}

// Runs in the COM surrogate, and forwards read-only property store calls to the chained handler that it loads there
class CChainedHandlerHost : public IPropertyStore, public IInitializeWithFile
{
public:
    CChainedHandlerHost() : _cRef(1), _pChained(NULL)
    {
        DllAddRef();
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void ** ppv)
    {
        static const QITAB qit[] =
        {
            QITABENT(CChainedHandlerHost, IPropertyStore),
            QITABENT(CChainedHandlerHost, IInitializeWithFile),
            {0, 0 },
        };
        return QISearch(this, qit, riid, ppv);
    }

    IFACEMETHODIMP_(ULONG) AddRef()
    {
        return InterlockedIncrement(&_cRef);
    }

    IFACEMETHODIMP_(ULONG) Release()
    {
        long cRef = InterlockedDecrement(&_cRef);
        if (cRef == 0)
            delete this;
        return cRef;
    }

    // IPropertyStore
    IFACEMETHODIMP GetCount(DWORD *pcProps)
    {
        if (pcProps == NULL)
            return E_POINTER;
        *pcProps = 0;
        return _pChained ? _pChained->GetCount(pcProps) : E_UNEXPECTED;
    }

    IFACEMETHODIMP GetAt(DWORD iProp, PROPERTYKEY *pkey)
    {
        if (pkey == NULL)
            return E_POINTER;
        *pkey = PKEY_Null;
        return _pChained ? _pChained->GetAt(iProp, pkey) : E_UNEXPECTED;
    }

    IFACEMETHODIMP GetValue(REFPROPERTYKEY key, PROPVARIANT *pPropVar)
    {
        if (pPropVar == NULL)
            return E_POINTER;
        PropVariantInit(pPropVar);
        return _pChained ? _pChained->GetValue(key, pPropVar) : E_UNEXPECTED;
    }

    IFACEMETHODIMP SetValue(REFPROPERTYKEY key, REFPROPVARIANT propVar)
    {
        // The only value that can be set is the one that initializes the host
        if (key == PKEY_FileMeta_ChainedHostInitialize && propVar.vt == VT_LPWSTR && propVar.pwszVal != NULL)
            return Initialize(propVar.pwszVal, STGM_READ);
        return STG_E_ACCESSDENIED;
    }

    IFACEMETHODIMP Commit()
    {
        return STG_E_ACCESSDENIED;
    }

    // IInitializeWithFile
    IFACEMETHODIMP Initialize(LPCWSTR pszFilePath, DWORD grfMode)
    {
        if (pszFilePath == NULL)
            return E_INVALIDARG;
        if (_pChained)
            return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        if (grfMode & (STGM_WRITE | STGM_READWRITE))
            return STG_E_ACCESSDENIED;

        try
        {
            std::wstring path(pszFilePath);
            CLSID clsid;
            if (!GetChainedHandlerClsid(path, &clsid))
                return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
            return CreateInProcess(clsid, path, &_pChained);
        }
        catch (...)
        {
            return E_OUTOFMEMORY;
        }
    }

private:
    ~CChainedHandlerHost()
    {
        SafeRelease(&_pChained);
        DllRelease();
    }

    long _cRef;
    IPropertyStore* _pChained;
};

HRESULT CChainedHandlerHost_CreateInstance(REFIID riid, void **ppv)
{
    HRESULT hr = E_OUTOFMEMORY;
    CChainedHandlerHost *pHost = new (std::nothrow) CChainedHandlerHost();
    if (pHost)
    {
        hr = pHost->QueryInterface(riid, ppv);
        pHost->Release();
    }
    return hr;
}

// The host is an in-process server like the property handler, but with an AppID that names the default
// DLL surrogate (an empty DllSurrogate value), so that COM can run it in dllhost.exe
HRESULT RegisterChainedHandlerHost()
{
    CRegisterExtension re(__uuidof(CChainedHandlerHost), HKEY_LOCAL_MACHINE);
    HRESULT hr = re.RegisterInProcServer(ChainedHandlerHostDescription, L"Both");
    if (SUCCEEDED(hr))
        hr = re.RegSetKeyValuePrintf(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\%s", L"AppID", FILEMETA_CHAINED_HOST_APPID, re.GetCLSIDString());
    if (SUCCEEDED(hr))
        hr = re.RegSetKeyValuePrintf(HKEY_LOCAL_MACHINE, L"Software\\Classes\\AppID\\%s", L"", ChainedHandlerHostDescription, FILEMETA_CHAINED_HOST_APPID);
    if (SUCCEEDED(hr))
        hr = re.RegSetKeyValuePrintf(HKEY_LOCAL_MACHINE, L"Software\\Classes\\AppID\\%s", L"DllSurrogate", L"", FILEMETA_CHAINED_HOST_APPID);
    return hr;
}

HRESULT UnregisterChainedHandlerHost()
{
    CRegisterExtension re(__uuidof(CChainedHandlerHost), HKEY_LOCAL_MACHINE);
    HRESULT hr = re.UnRegisterObject();
    HRESULT hr2 = re.RegDeleteKeyPrintf(HKEY_LOCAL_MACHINE, L"Software\\Classes\\AppID\\%s", FILEMETA_CHAINED_HOST_APPID);
    return FAILED(hr) ? hr : hr2;
}
