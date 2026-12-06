// Copyright (c) 2013, 2020 Dijji, 2026 FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// The FileMeta property handler.
//
// FileMeta keeps the metadata that it adds to a file in NTFS property sets, which are alternate data streams of
// the file. When a file type also has a property handler of its own, for example Adobe's for .pdf, FileMeta is
// registered in its place and the original is "chained": its properties are shown alongside FileMeta's.
//
// How the handler uses the file:
// - When opened for reading, it reads all of FileMeta's metadata and closes the file straight away. Explorer keeps
//   property handlers for a while after it has used them, and FileMeta 1.6 held the file open, so other programs
//   and other property handler users could not write it (STG_E_LOCKVIOLATION) until Explorer let go.
// - When opened for writing, it checks that the metadata can be opened for writing, keeps the values in memory,
//   and writes the changed ones in Commit.
// - If the metadata cannot be read at all, for example on a FAT or exFAT drive or a cloud drive with no alternate
//   data streams, the handler still works for reading, showing only the chained handler's properties.

#include <windows.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <string>
#include <vector>
#include <algorithm>
#include "dll.h"
#include "RegisterExtension.h"
#include "Log.h"
#include "..\Common\FileMetaSettings.h"

extern PFN_STGOPENSTGEX v_pfnStgOpenStorageEx;

static const WCHAR* PropertyHandlerDescription = L"File Metadata Property Handler";

namespace
{
    // Opens the metadata that FileMeta keeps in the file's NTFS property sets as a property store.
    // Another program reading or writing the metadata holds it only for a moment, so a sharing or lock
    // violation is retried a few times before giving up.
    HRESULT OpenMetadataStore(const std::wstring& path, bool readWrite, IPropertyStore** ppStore)
    {
        *ppStore = NULL;
        if (!v_pfnStgOpenStorageEx)
        {
            // StgOpenStorageEx is present on every version of Windows NT, so no version check is needed
            v_pfnStgOpenStorageEx = (PFN_STGOPENSTGEX)GetProcAddress(GetModuleHandle(L"OLE32"), "StgOpenStorageEx");
            if (!v_pfnStgOpenStorageEx)
                return E_UNEXPECTED;
        }

        std::wstring storagePath = FileMetaPaths::ToStoragePath(path);

        // Readers share the metadata with each other; a writer needs it to itself
        DWORD grfMode = readWrite ? (STGM_READWRITE | STGM_SHARE_EXCLUSIVE) : (STGM_READ | STGM_SHARE_DENY_WRITE);

        HRESULT hr = E_FAIL;
        for (int attempt = 1; ; attempt++)
        {
            IPropertySetStorage* pPropSetStg = NULL;
            hr = (v_pfnStgOpenStorageEx)(storagePath.c_str(), grfMode, STGFMT_FILE, 0, NULL, 0,
                IID_IPropertySetStorage, (void**)&pPropSetStg);

            if (SUCCEEDED(hr))
            {
                // To make IPropertyStore work for Write, it is necessary to use STGM_READWRITE, which the MS documentation says
                // explicitly will not work.  The recommended STGM_READ fails with E_ACCESSDENIED on Write and Commit, which
                // is what you would expect. The only bug appears to be in the documentation.
                hr = PSCreatePropertyStoreFromPropertySetStorage(pPropSetStg, readWrite ? STGM_READWRITE : STGM_READ,
                    IID_IPropertyStore, (void**)ppStore);
                pPropSetStg->Release();
            }

            if ((hr != STG_E_SHAREVIOLATION && hr != STG_E_LOCKVIOLATION) || attempt == 5)
                break;
            LOG_VERBOSE(L"Metadata of '%s' is in use (0x%08X), trying again", path.c_str(), hr);
            Sleep(20 * attempt);
        }
        return hr;
    }

    // Copies every value from one property store to another
    HRESULT CopyValues(IPropertyStore* pFrom, IPropertyStore* pTo)
    {
        DWORD count = 0;
        HRESULT hr = pFrom->GetCount(&count);
        for (DWORD i = 0; SUCCEEDED(hr) && i < count; i++)
        {
            PROPERTYKEY key;
            hr = pFrom->GetAt(i, &key);
            if (SUCCEEDED(hr))
            {
                PROPVARIANT value;
                hr = pFrom->GetValue(key, &value);
                if (SUCCEEDED(hr))
                {
                    if (value.vt != VT_EMPTY)
                        hr = pTo->SetValue(key, value);
                    PropVariantClear(&value);
                }
            }
        }
        return hr;
    }

    // Explorer reports a failure to open the metadata for writing as, for example, "0x80030002 %1 could not
    // be found", which tells the user nothing (upstream issues #75, #97). When the reason is that the file is
    // on a volume that cannot hold alternate data streams, such as FAT, exFAT or some cloud drives, say so.
    HRESULT ExplainOpenFailure(const std::wstring& path, HRESULT hr)
    {
        if (hr == STG_E_ACCESSDENIED || hr == STG_E_SHAREVIOLATION || hr == STG_E_LOCKVIOLATION)
            return hr;

        std::wstring extended = FileMetaPaths::ToExtendedPath(path);
        std::vector<WCHAR> volume(extended.size() + 2);
        DWORD flags = 0;
        if (GetVolumePathNameW(extended.c_str(), &volume[0], static_cast<DWORD>(volume.size())) &&
            GetVolumeInformationW(&volume[0], NULL, 0, NULL, NULL, &flags, NULL, 0) &&
            (flags & FILE_NAMED_STREAMS) == 0)
        {
            LOG_ERROR(L"The volume holding '%s' does not support alternate data streams", path.c_str());
            return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        }
        return hr;
    }

    // Finds, creates and initializes the property handler that FileMeta extends for this file's type, if there is one
    HRESULT CreateChainedStore(const std::wstring& path, IPropertyStore** ppStore)
    {
        *ppStore = NULL;
        std::wstring ext = FileMetaPaths::GetExtension(path);
        if (ext.empty())
            return S_FALSE;

        // Chained property handlers are configured in a Chained property value added to the standard property system key
        WCHAR szBuf[64];
        DWORD nBufLen = sizeof(szBuf);
        std::wstring keyName = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PropertySystem\\PropertyHandlers\\" + ext;
        if (RegGetValue(HKEY_LOCAL_MACHINE, keyName.c_str(), L"Chained", RRF_RT_REG_SZ, NULL, szBuf, &nBufLen) != ERROR_SUCCESS)
            return S_FALSE;

        CLSID clsid;
        HRESULT hr = CLSIDFromString(szBuf, &clsid);
        if (FAILED(hr))
            return hr;

        // We only ever open a chained property handler read-only
        LOG_VERBOSE(L"Initializing read-only chained property handler: %s", FormatGuid(clsid).c_str());
        IPropertyStore* pStore = NULL;
        hr = CoCreateInstance(clsid, NULL, CLSCTX_ALL, IID_IPropertyStore, (void **)&pStore);
        if (SUCCEEDED(hr))
        {
            IInitializeWithFile *pInitWithFile;
            hr = pStore->QueryInterface(IID_IInitializeWithFile, (void **)&pInitWithFile);
            if (SUCCEEDED(hr))
            {
                hr = pInitWithFile->Initialize(path.c_str(), STGM_READ);
                pInitWithFile->Release();
            }
            else
            {
                IInitializeWithStream *pInitWithStream;
                hr = pStore->QueryInterface(IID_IInitializeWithStream, (void **)&pInitWithStream);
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
            }

            if (SUCCEEDED(hr))
                *ppStore = pStore;
            else
                pStore->Release();
        }

        if (FAILED(hr))
            LOG_ERROR(L"Initializing chained property handler %s for '%s' failed with 0x%08X", FormatGuid(clsid).c_str(), path.c_str(), hr);
        return hr;
    }
}

class CPropertyHandler : public IPropertyStore, public IInitializeWithFile
{
public:
    CPropertyHandler() : _cRef(1), _pStore(NULL), _bReadWrite(FALSE), _pChainedPropStore(NULL), _bHaveChainedPropCount(FALSE), _cChainedPropCount(0)
    {
        DllAddRef();
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void ** ppv)
    {
        static const QITAB qit[] =
        {
            QITABENT(CPropertyHandler, IPropertyStore),
            QITABENT(CPropertyHandler, IInitializeWithFile),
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
        {
            LOG_VERBOSE(L"Final release received for instance");
            delete this;
        }
        return cRef;
    }

    // IPropertyStore
    IFACEMETHODIMP GetCount(DWORD *pcProps);
    IFACEMETHODIMP GetAt(DWORD iProp, PROPERTYKEY *pkey);
    IFACEMETHODIMP GetValue(REFPROPERTYKEY key, PROPVARIANT *pPropVar);
    IFACEMETHODIMP SetValue(REFPROPERTYKEY key, REFPROPVARIANT propVar);
    IFACEMETHODIMP Commit();

    // IInitializeWithFile
    IFACEMETHODIMP Initialize(LPCWSTR pszFilePath, DWORD grfMode);

private:

    ~CPropertyHandler()
    {
        SafeRelease(&_pStore);
        SafeRelease(&_pChainedPropStore);
        DllRelease();
    }

    DWORD ChainedPropCount();

    long _cRef;

    std::wstring                _path;              // As given to Initialize, which can be longer than MAX_PATH
    BOOL                        _bReadWrite;        // Whether we were initialized for writing
    IPropertyStore *            _pStore;            // In-memory copy of FileMeta's metadata for the file
    std::vector<PROPERTYKEY>    _changed;           // Keys set since Initialize or the last Commit
    IPropertyStore *            _pChainedPropStore; // Chained properties store
    BOOL                        _bHaveChainedPropCount; // Whether we have read the count of chained properties
    DWORD                       _cChainedPropCount; // Count of properties in the chained properties store
};

HRESULT CPropertyHandler_CreateInstance(REFIID riid, void **ppv)
{
    HRESULT hr = E_OUTOFMEMORY;
    CPropertyHandler *pirm = new (std::nothrow) CPropertyHandler();
    if (pirm)
    {
        hr = pirm->QueryInterface(riid, ppv);
        pirm->Release();
    }
    return hr;
}

HRESULT CPropertyHandler::GetCount(DWORD *pcProps)
{
    if (pcProps == NULL)
        return E_POINTER;
    *pcProps = 0;
    try
    {
        LOG_VERBOSE(L"GetCount called");
        if (!_pStore)
            return E_UNEXPECTED;

        HRESULT hr = _pStore->GetCount(pcProps);
        if (SUCCEEDED(hr))
            *pcProps += ChainedPropCount();
        else
            *pcProps = 0;
        LOG_VERBOSE(L"GetCount returned 0x%08X with value %u", hr, *pcProps);
        return hr;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in GetCount");
        *pcProps = 0;
        return E_UNEXPECTED;
    }
}

HRESULT CPropertyHandler::GetAt(DWORD iProp, PROPERTYKEY *pkey)
{
    if (pkey == NULL)
        return E_POINTER;
    *pkey = PKEY_Null;
    try
    {
        LOG_VERBOSE(L"GetAt called for index %u", iProp);
        if (!_pStore)
            return E_UNEXPECTED;

        // We take chained properties first because their number remains constant,
        // whereas the number of File Meta properties varies as they are set,
        // which would mean that if we took File Meta properties first,
        // repeated calls with the same index into the chained properties could return different key values
        HRESULT hr;
        DWORD chained = ChainedPropCount();
        if (iProp < chained)
            hr = _pChainedPropStore->GetAt(iProp, pkey);
        else
            hr = _pStore->GetAt(iProp - chained, pkey);

        LOG_VERBOSE(L"GetAt returned 0x%08X with key %s", hr, PropName(*pkey).c_str());
        return hr;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in GetAt");
        *pkey = PKEY_Null;
        return E_UNEXPECTED;
    }
}

HRESULT CPropertyHandler::GetValue(REFPROPERTYKEY key, PROPVARIANT *pPropVar)
{
    if (pPropVar == NULL)
        return E_POINTER;
    PropVariantInit(pPropVar);
    try
    {
        LOG_VERBOSE(L"GetValue called for %s", PropName(key).c_str());
        if (!_pStore)
            return E_UNEXPECTED;

        // Take the File Meta property value first, and if there isn't one,
        // see if this is a check for the software product name, which we use as a marker, or if not
        // try for a chained property value
        HRESULT hr = _pStore->GetValue(key, pPropVar);
        if (SUCCEEDED(hr) && pPropVar->vt == VT_EMPTY)
        {
            if (key == PKEY_Software_ProductName)
                hr = InitPropVariantFromString(L"FileMetadata", pPropVar);
            else if (_pChainedPropStore != NULL)
            {
                LOG_VERBOSE(L"Supplying value from the chained property store");
                hr = _pChainedPropStore->GetValue(key, pPropVar);
                if (FAILED(hr))
                {
                    // Not having a value from the chained handler is not an error for us
                    PropVariantInit(pPropVar);
                    hr = S_OK;
                }
            }
        }

        LOG_VERBOSE(L"GetValue returned 0x%08X with value '%s'", hr, FormatVariant(*pPropVar).c_str());
        return hr;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in GetValue");
        PropVariantClear(pPropVar);
        return E_UNEXPECTED;
    }
}

// SetValue just updates the in-memory copy of the metadata, and remembers which values have changed
HRESULT CPropertyHandler::SetValue(REFPROPERTYKEY key, REFPROPVARIANT propVar)
{
    try
    {
        LOG_VERBOSE(L"SetValue called with value '%s' for %s", FormatVariant(propVar).c_str(), PropName(key).c_str());
        if (!_pStore)
            return E_UNEXPECTED;
        if (!_bReadWrite)
            return STG_E_ACCESSDENIED;

        HRESULT hr = _pStore->SetValue(key, propVar);
        if (SUCCEEDED(hr) && std::find(_changed.begin(), _changed.end(), key) == _changed.end())
            _changed.push_back(key);
        if (FAILED(hr))
            LOG_ERROR(L"SetValue of %s for '%s' failed with 0x%08X", PropName(key).c_str(), _path.c_str(), hr);
        return hr;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in SetValue");
        return E_UNEXPECTED;
    }
}

// Commit writes the changed values out to the file's alternate data streams
HRESULT CPropertyHandler::Commit()
{
    try
    {
        LOG_VERBOSE(L"Commit called");
        if (!_pStore)
            return E_UNEXPECTED;
        if (!_bReadWrite)
            return STG_E_ACCESSDENIED;
        if (_changed.empty())
            return S_OK;

        IPropertyStore* pFileStore = NULL;
        HRESULT hr = OpenMetadataStore(_path, true, &pFileStore);
        if (SUCCEEDED(hr))
        {
            for (size_t i = 0; SUCCEEDED(hr) && i < _changed.size(); i++)
            {
                PROPVARIANT value;
                hr = _pStore->GetValue(_changed[i], &value);
                if (SUCCEEDED(hr))
                {
                    hr = pFileStore->SetValue(_changed[i], value);
                    PropVariantClear(&value);
                }
            }
            if (SUCCEEDED(hr))
                hr = pFileStore->Commit();
            pFileStore->Release();
        }
        else
            hr = ExplainOpenFailure(_path, hr);

        if (SUCCEEDED(hr))
        {
            _changed.clear();
            LOG_VERBOSE(L"Commit returned 0x%08X", hr);
        }
        else
            LOG_ERROR(L"Commit for '%s' failed with 0x%08X", _path.c_str(), hr);
        return hr;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in Commit");
        return E_UNEXPECTED;
    }
}

DWORD CPropertyHandler::ChainedPropCount()
{
    if (!_bHaveChainedPropCount)
    {
        _cChainedPropCount = 0;

        if (_pChainedPropStore != NULL)
        {
            LOG_VERBOSE(L"Calling chained GetCount");
            if (FAILED(_pChainedPropStore->GetCount(&_cChainedPropCount)))
                _cChainedPropCount = 0;
            LOG_VERBOSE(L"Chained GetCount returned %u", _cChainedPropCount);
        }
        _bHaveChainedPropCount = TRUE;
    }
    return _cChainedPropCount;
}

HRESULT CPropertyHandler::Initialize(LPCWSTR pszFilePath, DWORD grfMode)
{
    try
    {
        LOG_VERBOSE(L"Initialize for '%s' mode=0x%X", pszFilePath, grfMode);
        if (pszFilePath == NULL)
            return E_INVALIDARG;
        if (_pStore)
            return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);

        // FileMeta 1.6 copied the path into a MAX_PATH buffer, which brought Explorer down
        // when long paths were enabled and a file's path was longer than that
        _path = pszFilePath;
        _bReadWrite = (grfMode & (STGM_WRITE | STGM_READWRITE)) != 0;

        IPropertyStore* pMemoryStore = NULL;
        HRESULT hr = PSCreateMemoryPropertyStore(IID_IPropertyStore, (void**)&pMemoryStore);
        if (FAILED(hr))
            return hr;

        // Read the metadata into memory and let go of the file again
        IPropertyStore* pFileStore = NULL;
        HRESULT hrOpen = OpenMetadataStore(_path, _bReadWrite != FALSE, &pFileStore);
        if (SUCCEEDED(hrOpen))
        {
            hrOpen = CopyValues(pFileStore, pMemoryStore);
            pFileStore->Release();
        }

        if (FAILED(hrOpen))
        {
            if (_bReadWrite)
            {
                // Writing is not possible, so say why now rather than when the changes are committed
                hr = ExplainOpenFailure(_path, hrOpen);
                LOG_ERROR(L"Opening the metadata of '%s' for writing failed with 0x%08X", _path.c_str(), hr);
                pMemoryStore->Release();
                return hr;
            }

            // Carry on with no FileMeta metadata, so that at least the chained handler's properties are shown
            LOG_ERROR(L"Reading the metadata of '%s' failed with 0x%08X", _path.c_str(), hrOpen);
        }
        _pStore = pMemoryStore;

        // Check if a chained property handler is configured, and if there is one, load and initialize it too.
        // Failing to do that is not a reason to fail ourselves.
        CreateChainedStore(_path, &_pChainedPropStore);

        return S_OK;
    }
    catch (...)
    {
        LOG_ERROR(L"Unexpected exception in Initialize");
        SafeRelease(&_pStore);
        return E_UNEXPECTED;
    }
}

HRESULT RegisterPropertyHandler()
{
    // register the property handler COM object, and set the options it uses
    CRegisterExtension re(__uuidof(CPropertyHandler), HKEY_LOCAL_MACHINE);
    HRESULT hr = re.RegisterInProcServer(PropertyHandlerDescription, L"Both");
    if (SUCCEEDED(hr))
    {
        hr = re.RegisterInProcServerAttribute(L"DisableProcessIsolation", TRUE);
        if (SUCCEEDED(hr))
        {
            hr = re.RegisterInProcServerAttribute(L"ManualSafeSave", TRUE);
            if (SUCCEEDED(hr))
            {
                hr = re.RegisterInProcServerAttribute(L"EnableShareDenyWrite", TRUE);
                if (SUCCEEDED(hr))
                {
                    hr = re.RegisterInProcServerAttribute(L"EnableShareDenyNone", TRUE);
                }
            }
        }
    }

    return hr;
}

HRESULT UnregisterPropertyHandler()
{
    // Unregister the property handler COM object.
    CRegisterExtension re(__uuidof(CPropertyHandler), HKEY_LOCAL_MACHINE);
    HRESULT hr = re.UnRegisterObject();

    return hr;
}
