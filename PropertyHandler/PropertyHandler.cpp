// Copyright (c) 2013, 2020 Dijji, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include <windows.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include "dll.h"
#include "RegisterExtension.h"
#include "Log.h"
#include "..\Common\FileMetaSettings.h"
#include <string>


extern PFN_STGOPENSTGEX v_pfnStgOpenStorageEx;

static const WCHAR* PropertyHandlerDescription = L"File Metadata Property Handler";

class CPropertyHandler : public IPropertyStore, public IInitializeWithFile
{
public:
    CPropertyHandler() : _cRef(1), _pStore(NULL), _bReadWrite(FALSE), _pChainedPropStore(NULL), _bHaveChainedPropCount(FALSE)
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
	IFACEMETHODIMP Initialize(LPCWSTR pszFilePath,DWORD grfMode); 

private:
	
	~CPropertyHandler()
    {
        SafeRelease(&_pStore);
		SafeRelease(&_pChainedPropStore);
        DllRelease();
    }
	HRESULT OpenStore(BOOL bRead);
	DWORD ChainedPropCount();

    long _cRef;

	std::wstring			_path;			// As given to Initialize, which can be longer than MAX_PATH
	BOOL		            _bReadWrite;     // Whether storage set currently open read write
	IPropertyStore *		_pStore;		// Wrapper over set of storages.
    IPropertyStore *		_pChainedPropStore;	// Chained properties store
	BOOL					_bHaveChainedPropCount; // Whether we have read the count of chained properties
    DWORD					_cChainedPropCount;	// Count of properties in the chained properties store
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
	try
	{
		LOG_VERBOSE(L"GetCount called");
		*pcProps = 0;
		HRESULT hr = OpenStore(FALSE);
		if (SUCCEEDED(hr))
		{
			hr = _pStore->GetCount(pcProps);
			if (SUCCEEDED(hr))
			{
				DWORD chained = ChainedPropCount();
				if (chained > 0)
					*pcProps += chained;
			}
		}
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
	try
	{
		LOG_VERBOSE(L"GetAt called for index %u", iProp);
		*pkey = PKEY_Null;
		HRESULT hr = OpenStore(FALSE);
		// We take chained properties first because their number remains constant,
		// whereas the number of File Meta properties varies as they are set,
		// which would mean that if we took File Meta properties first,
		// repeated calls with the same index into the chained properties could return different key values
		if (SUCCEEDED(hr))
		{
			if (iProp < ChainedPropCount()) 
				hr = _pChainedPropStore->GetAt(iProp, pkey);
			else
				hr = _pStore->GetAt(iProp - ChainedPropCount(), pkey);
		}
		else
			*pkey = PKEY_Null;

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
	try
	{
		LOG_VERBOSE(L"GetValue called for %s", PropName(key).c_str());
		PropVariantInit(pPropVar);
		HRESULT hr = OpenStore(FALSE);
		
		if (SUCCEEDED(hr))
		{
			// Take the File Meta property value first, and if there isn't one,
			// see if this is a check for the software product name, which we use as a marker, or if not
			// try for a chained property value
			hr = _pStore->GetValue(key, pPropVar);
			if (SUCCEEDED(hr))
			{
				if (pPropVar->vt == VT_EMPTY)
				{
					if (key == PKEY_Software_ProductName)
						hr = InitPropVariantFromString(L"FileMetadata", pPropVar);
					else if (_pChainedPropStore != NULL)
					{
						LOG_VERBOSE(L"Supplying value from the chained property store");
						hr = _pChainedPropStore->GetValue(key, pPropVar);
					}
				}
			}
		}
		else
			PropVariantClear(pPropVar);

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

// SetValue just updates the File Meta property store's value cache
HRESULT CPropertyHandler::SetValue(REFPROPERTYKEY key, REFPROPVARIANT propVar)
{
	try
	{
		LOG_VERBOSE(L"SetValue called with value '%s' for %s", FormatVariant(propVar).c_str(), PropName(key).c_str());
		HRESULT hr = OpenStore(TRUE);
		if (SUCCEEDED(hr))
			hr = _pStore->SetValue(key, propVar);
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

// Commit writes updates out to thw alternate stream
HRESULT CPropertyHandler::Commit()
{
	try
	{
		LOG_VERBOSE(L"Commit called");
		HRESULT hr = OpenStore(TRUE);
		if (SUCCEEDED(hr))
			hr = _pStore->Commit();
		if (FAILED(hr))
			LOG_ERROR(L"Commit for '%s' failed with 0x%08X", _path.c_str(), hr);
		else
			LOG_VERBOSE(L"Commit returned 0x%08X", hr);
		return hr;
	}
	catch (...)
	{
		LOG_ERROR(L"Unexpected exception in Commit");
		return E_UNEXPECTED;
	}
}

HRESULT CPropertyHandler::OpenStore(BOOL bReadWrite)
{
	if (_pStore)
		return S_OK;
	else
		return E_UNEXPECTED;
}

DWORD CPropertyHandler::ChainedPropCount()
{
	if (!_bHaveChainedPropCount)
	{
		_cChainedPropCount = 0;

		if (_pChainedPropStore != NULL)
		{
			LOG_VERBOSE(L"Calling chained GetCount");
			_bHaveChainedPropCount = SUCCEEDED(_pChainedPropStore->GetCount(&_cChainedPropCount));
			LOG_VERBOSE(L"Chained GetCount returned %u", _cChainedPropCount);
		}
		else
			_bHaveChainedPropCount = TRUE;
	}
	return _cChainedPropCount;
}

HRESULT CPropertyHandler::Initialize(LPCWSTR pszFilePath, DWORD grfMode)
{
	try
	{
		HRESULT hr = S_OK;
		LOG_VERBOSE(L"Initialize for '%s' mode=0x%X", pszFilePath, grfMode);

		if (pszFilePath == NULL)
			return E_INVALIDARG;

		// FileMeta 1.6 copied the path into a MAX_PATH buffer, which brought Explorer down
		// when long paths were enabled and a file's path was longer than that
		_path = pszFilePath;
		std::wstring openPath = FileMetaPaths::ToExtendedPath(_path);
		std::wstring storagePath = FileMetaPaths::ToStoragePath(_path);

		if (!v_pfnStgOpenStorageEx)
		{
			// StgOpenStorageEx is present on every version of Windows NT, so no version check is needed
			v_pfnStgOpenStorageEx = (PFN_STGOPENSTGEX)GetProcAddress(GetModuleHandle(L"OLE32"), "StgOpenStorageEx");
		}

		// In case of multiple calls to Initialize
		SafeRelease(&_pStore);
		SafeRelease(&_pChainedPropStore);

		if (v_pfnStgOpenStorageEx)
		{
			IPropertySetStorage* pPropSetStg = NULL;
			BOOL bReadWrite = (grfMode & STGM_READWRITE) == STGM_READWRITE;

			DWORD grfModeStorage = grfMode;
			if (grfMode == (STGM_READ | STGM_SHARE_DENY_NONE))
			{
				LOG_VERBOSE(L"Upgrading storage from deny none to deny write so that the indexing service works");
				grfModeStorage = (STGM_READ | STGM_SHARE_DENY_WRITE);
			}

			LOG_VERBOSE(L"Opening property store %s", bReadWrite ? L"Read/Write" : L"Read only");
			hr = (v_pfnStgOpenStorageEx)(storagePath.c_str(), grfModeStorage, STGFMT_FILE, 0, NULL, 0,
				IID_IPropertySetStorage, (void**)&pPropSetStg);

			if (SUCCEEDED(hr))
				// To make IPropertyStore work for Write, it is necessary to use STGM_READWRITE, which the MS documentation says
				// explicitly will not work.  The recommended STGM_READ fails with E_ACCESSDENIED on Write and Commit, which
				// is what you would expect. The only bug appears to be in the documentation.
				hr = PSCreatePropertyStoreFromPropertySetStorage(pPropSetStg, grfMode, IID_IPropertyStore, (void **)&_pStore);

			SafeRelease(&pPropSetStg);

			if (FAILED(hr))
				LOG_ERROR(L"Opening the metadata of '%s' failed with 0x%08X", _path.c_str(), hr);
			if (SUCCEEDED(hr))
				_bReadWrite = bReadWrite;
			else
				_pStore = NULL;
		}
		else
			hr = E_UNEXPECTED;

		// Check if a chained property handler is configured, and if there is one, load and initialize it too.
		// This is simplified by the fact that we only ever open a chained property handler read-only
		std::wstring ext = FileMetaPaths::GetExtension(_path);
		if (SUCCEEDED(hr) && !ext.empty())
		{
			// Chained property handlers are configured in a Chained property value added to the standard property system key
			HKEY propertyHandlerKey;
			std::wstring keyName = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PropertySystem\\PropertyHandlers\\" + ext;
			if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, keyName.c_str(), 0, KEY_QUERY_VALUE, &propertyHandlerKey) == ERROR_SUCCESS)
			{
				WCHAR szBuf[64];
				DWORD nBufLen = sizeof(szBuf);
				DWORD dwType;

				if (RegGetValue(propertyHandlerKey, NULL, L"Chained", RRF_RT_REG_SZ, &dwType, szBuf, &nBufLen) == ERROR_SUCCESS)
				{
					CLSID clsid;
					if (SUCCEEDED(CLSIDFromString(szBuf, &clsid)))
					{
						LOG_VERBOSE(L"Initializing read-only chained property handler: %s", FormatGuid(clsid).c_str());
						HRESULT hr2 = CoCreateInstance(clsid, NULL, CLSCTX_ALL, IID_IPropertyStore, (void **)&_pChainedPropStore);
						if (SUCCEEDED(hr2))
						{
							IInitializeWithFile *pChainedPropInit;
							hr2 = _pChainedPropStore->QueryInterface(IID_IInitializeWithFile, (void **)&pChainedPropInit);
							if (SUCCEEDED(hr2))
							{
								hr2 = pChainedPropInit->Initialize(_path.c_str(), STGM_READ);
								pChainedPropInit->Release();
							}
							else
							{
								IInitializeWithStream *pChainedPropInitWithStream;
								hr2 = _pChainedPropStore->QueryInterface(IID_IInitializeWithStream, (void **)&pChainedPropInitWithStream);
								if (SUCCEEDED(hr2))
								{
									IStream *pStream;
									hr2 = SHCreateStreamOnFileEx(openPath.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, NULL, &pStream);
									if (SUCCEEDED(hr2))
									{
										hr2 = pChainedPropInitWithStream->Initialize(pStream, STGM_READ);
										pStream->Release();
									}
									pChainedPropInitWithStream->Release();
								}
							}
							if (FAILED(hr2))
							{
								_pChainedPropStore->Release();
								_pChainedPropStore = NULL;
							}
						}
						if (FAILED(hr2))
							LOG_ERROR(L"Initializing chained property handler %s for '%s' failed with 0x%08X", FormatGuid(clsid).c_str(), _path.c_str(), hr2);
					}
				}

				RegCloseKey(propertyHandlerKey);
			}
		}

		return hr;
	}
	catch (...)
	{
		LOG_ERROR(L"Unexpected exception in Initialize");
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
