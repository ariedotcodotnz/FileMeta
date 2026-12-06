// Some parts copied from Microsoft's EnumAll sample: http://msdn.microsoft.com/en-us/library/aa379016(v=vs.85).aspx (no visible license terms)
// All other code Copyright (c) 2014, Dijji, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
#include "stdafx.h"
#include "xmlhelpers.h"
#include <iostream>
#include <algorithm>
#include "tclap/CmdLine.h"
#include <strsafe.h>
#include <direct.h>
#include <shobjidl.h>
#include "..\Common\FileMetaSettings.h"
#include "..\Common\MetadataStorage.h"

using namespace TCLAP;

static const WCHAR* MetadataNodeName	= L"Metadata";
static const WCHAR* StorageNodeName		= L"Storage";
static const WCHAR* DescriptionAttrName = L"Description";
static const WCHAR* FormatIDAttrName	= L"FormatID";
static const WCHAR* PropertyNodeName	= L"Property";
static const WCHAR* PropertyIdAttrName	= L"Id";
static const WCHAR* NameAttrName		= L"Name";
static const WCHAR* TypeAttrName		= L"Type";
static const WCHAR* TypeIdAttrName	    = L"TypeId";
static const WCHAR* ValueNodeName		= L"Value";

static const WCHAR* OurPropertyHandlerGuid64 = L"{D06391EE-2FEB-419B-9667-AD160D0849F3}";
static const WCHAR* OurPropertyHandlerGuid32 = L"{60211757-EF87-465e-B6C1-B37CF98295F9}";

//-------------------------------------------
// Common code for import and export of XML, used by command line and context menu
//-------------------------------------------

// Errors are reported with both a Windows error, used in command line reporting,
// and a COM error, used by the context menu
CPHException::CPHException (int err, HRESULT hr, UINT uResourceId, ...)
{
	WCHAR    lpszFormat[MAX_PATH];
	va_list  fmtList;

	_err = err;
	_hr = hr;
	if (AccessResourceString(uResourceId, lpszFormat, MAX_PATH) <= 0)
		wcscpy_s(lpszFormat, L"Error 0x%x");
	// A message that does not fit is cut short; vswprintf_s would end the process, taking Explorer with it
	va_start( fmtList, uResourceId );
	_vsnwprintf_s( _pszError, _TRUNCATE, lpszFormat, fmtList );
	va_end( fmtList );
}

int CPHException::GetError()
{
	return _err;
}

HRESULT CPHException::GetHResult()
{
	return _hr;
}

WCHAR* CPHException::GetMessage()
{
	return _pszError;
}

// See if file is handled by our property handler, or another one, or none
// Returns 1 if our handler is used, 0 if no handler is set up, or -1 if a foreign handler is used
int CExtensionChecker::HasPropertyHandler(wstring fileName)
{
	int val = 0;

	// Try and get the extension. _wsplitpath_s, used before, ended the process when the path was too long.
	wstring ext = FileMetaPaths::GetExtension(fileName);
	if (!ext.empty())
	{
		CharLowerBuffW(&ext[0], static_cast<DWORD>(ext.size())); // use lower case for the map
		const WCHAR* pszExt = ext.c_str();

		// If we've already checked this extension, return the result
		if (m_extensions.find(pszExt) != m_extensions.end())
			return m_extensions[pszExt];

		wstring subKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PropertySystem\\PropertyHandlers\\";
		subKey.append(pszExt);

		WCHAR buffer[64];
		DWORD size = sizeof(buffer);
		// Not finding the key results in 0
		if (ERROR_SUCCESS == RegGetValue(HKEY_LOCAL_MACHINE, subKey.c_str(), NULL, RRF_RT_REG_SZ, NULL, buffer, &size))
		{
			// If the key is found, 1 iff our property handler, else -1
#ifdef _WIN64
			val = (0 == StrCmpI(buffer, OurPropertyHandlerGuid64)) ? 1 : -1;
#else
			val = (0 == StrCmpI(buffer, OurPropertyHandlerGuid32)) ? 1 : -1;
#endif	
		}
		else
			val = 0;

		m_extensions[pszExt] = val;
	}

	return val;
}

#pragma region Converters and string helpers

std::vector<std::wstring> &wsplit(const std::wstring &s, WCHAR delim, std::vector<std::wstring> &elems) {
    std::wstringstream ss(s);
    std::wstring item;
    while (std::getline(ss, item, delim)) {
        elems.push_back(item);
    }
    return elems;
}


std::vector<std::wstring> wsplit(const std::wstring &s, WCHAR delim) {
    std::vector<std::wstring> elems;
    wsplit(s, delim, elems);
    return elems;
}

//+-------------------------------------------------------------------
//
//  ConvertVarTypeToString
//  
//  Generate a string for a given PROPVARIANT variable type (VT). 
//  For the given vt, write the string to pwszType, which is a buffer
//  of size cchType characters.
//
//+-------------------------------------------------------------------

void
ConvertVarTypeToString( VARTYPE vt, WCHAR *pwszType, size_t cchType )
{
    const WCHAR *pwszModifier;

    // Ensure that the output string is terminated
    // (wcsncpy does not guarantee termination)

    pwszType[ cchType-1 ] = L'\0';
    --cchType;

    // Create a string using the basic type.

    switch( vt & VT_TYPEMASK )
    {
    case VT_EMPTY:
        wcsncpy_s( pwszType, cchType, L"VT_EMPTY", cchType );
        break;
    case VT_NULL:
        wcsncpy_s( pwszType, cchType, L"VT_NULL", cchType );
        break;
    case VT_I2:
        wcsncpy_s( pwszType, cchType, L"VT_I2", cchType );
        break;
    case VT_I4:
        wcsncpy_s( pwszType, cchType, L"VT_I4", cchType );
        break;
    case VT_I8:
        wcsncpy_s( pwszType, cchType, L"VT_I8", cchType );
        break;
    case VT_UI2:
        wcsncpy_s( pwszType, cchType, L"VT_UI2", cchType );
        break;
    case VT_UI4:
        wcsncpy_s( pwszType, cchType, L"VT_UI4", cchType );
        break;
    case VT_UI8:
        wcsncpy_s( pwszType, cchType, L"VT_UI8", cchType );
        break;
    case VT_R4:
        wcsncpy_s( pwszType, cchType, L"VT_R4", cchType );
        break;
    case VT_R8:
        wcsncpy_s( pwszType, cchType, L"VT_R8", cchType );
        break;
    case VT_CY:
        wcsncpy_s( pwszType, cchType, L"VT_CY", cchType );
        break;
    case VT_DATE:
        wcsncpy_s( pwszType, cchType, L"VT_DATE", cchType );
        break;
    case VT_BSTR:
        wcsncpy_s( pwszType, cchType, L"VT_BSTR", cchType );
        break;
    case VT_ERROR:
        wcsncpy_s( pwszType, cchType, L"VT_ERROR", cchType );
        break;
    case VT_BOOL:
        wcsncpy_s( pwszType, cchType, L"VT_BOOL", cchType );
        break;
    case VT_VARIANT:
        wcsncpy_s( pwszType, cchType, L"VT_VARIANT", cchType );
        break;
    case VT_DECIMAL:
        wcsncpy_s( pwszType, cchType, L"VT_DECIMAL", cchType );
        break;
    case VT_I1:
        wcsncpy_s( pwszType, cchType, L"VT_I1", cchType );
        break;
    case VT_UI1:
        wcsncpy_s( pwszType, cchType, L"VT_UI1", cchType );
        break;
    case VT_INT:
        wcsncpy_s( pwszType, cchType, L"VT_INT", cchType );
        break;
    case VT_UINT:
        wcsncpy_s( pwszType, cchType, L"VT_UINT", cchType );
        break;
    case VT_VOID:
        wcsncpy_s( pwszType, cchType, L"VT_VOID", cchType );
        break;
    case VT_SAFEARRAY:
        wcsncpy_s( pwszType, cchType, L"VT_SAFEARRAY", cchType );
        break;
    case VT_USERDEFINED:
        wcsncpy_s( pwszType, cchType, L"VT_USERDEFINED", cchType );
        break;
    case VT_LPSTR:
        wcsncpy_s( pwszType, cchType, L"VT_LPSTR", cchType );
        break;
    case VT_LPWSTR:
        wcsncpy_s( pwszType, cchType, L"VT_LPWSTR", cchType );
        break;
    case VT_RECORD:
        wcsncpy_s( pwszType, cchType, L"VT_RECORD", cchType );
        break;
    case VT_FILETIME:
        wcsncpy_s( pwszType, cchType, L"VT_FILETIME", cchType );
        break;
    case VT_BLOB:
        wcsncpy_s( pwszType, cchType, L"VT_BLOB", cchType );
        break;
    case VT_STREAM:
        wcsncpy_s( pwszType, cchType, L"VT_STREAM", cchType );
        break;
    case VT_STORAGE:
        wcsncpy_s( pwszType, cchType, L"VT_STORAGE", cchType );
        break;
    case VT_STREAMED_OBJECT:
        wcsncpy_s( pwszType, cchType, L"VT_STREAMED_OBJECT", cchType );
        break;
    case VT_STORED_OBJECT:
        wcsncpy_s( pwszType, cchType, L"VT_BLOB_OBJECT", cchType );
        break;
    case VT_CF:
        wcsncpy_s( pwszType, cchType, L"VT_CF", cchType );
        break;
    case VT_CLSID:
        wcsncpy_s( pwszType, cchType, L"VT_CLSID", cchType );
        break;
    default:
        _snwprintf_s( pwszType, cchType, cchType, L"Unknown (%d)", 
                    vt & VT_TYPEMASK );
        break;
    }

    // Adjust cchType for the added characters.

    cchType -= wcslen(pwszType);

    // Add the type modifiers, if present.

    if( vt & VT_VECTOR )
    {
        pwszModifier = L" | VT_VECTOR";        
        wcsncat_s( pwszType, cchType, pwszModifier, cchType );
        cchType -= wcslen( pwszModifier );
    }

    if( vt & VT_ARRAY )
    {
        pwszModifier = L" | VT_ARRAY";        
        wcsncat_s( pwszType, cchType, pwszModifier, cchType );
        cchType -= wcslen( pwszModifier );
    }

    if( vt & VT_RESERVED )
    {
        pwszModifier = L" | VT_RESERVED";        
        wcsncat_s( pwszType, cchType, pwszModifier, cchType );
        cchType -= wcslen( pwszModifier );
    }

}
#pragma endregion

#pragma region Tracing
#if defined(_DEBUG) && defined(WIN32)
#define TRACEF OutputDebugStringFormat

void OutputDebugStringFormat( const WCHAR* lpszFormat, ... )
{
	WCHAR    lpszBuffer[1024];
	va_list  fmtList;

	va_start( fmtList, lpszFormat );
	_vsnwprintf_s( lpszBuffer, _TRUNCATE, lpszFormat, fmtList );
	va_end( fmtList );

   ::OutputDebugStringW( lpszBuffer );
}
#else
#define TRACEF	__noop
#endif
#pragma endregion

// Returns S_OK if the file has any FileMeta metadata, S_FALSE if it has none, or an error.
// Property sets that are empty or damaged count, because deleting the metadata removes them.
HRESULT MetadataPresent(wstring targetFile)
{
	return FileMetaStorage::HasMetadata(targetFile);
}

// Used in sort of proprty keys in ExportMetadata
inline bool operator<(const PROPERTYKEY& a, const PROPERTYKEY& b)
{
	if (a.fmtid.Data1 != b.fmtid.Data1)
		return a.fmtid.Data1 < b.fmtid.Data1;
	else if (a.fmtid.Data2 != b.fmtid.Data2)
		return a.fmtid.Data2 < b.fmtid.Data2;
	else if (a.fmtid.Data3 != b.fmtid.Data3)
		return a.fmtid.Data3 < b.fmtid.Data3;
	else if (a.fmtid != b.fmtid)
		return memcmp(a.fmtid.Data4, b.fmtid.Data4, sizeof(a.fmtid.Data4)) < 0;
	else
		return a.pid < b.pid;
}

void ExportMetadata (xml_document<WCHAR> *doc, wstring targetFile, bool explorerView)
{
    HRESULT hr = E_UNEXPECTED;
	ComPtr<IPropertyStore> pStore;

	xml_node<WCHAR> *root = doc->allocate_node(node_element, MetadataNodeName);
	doc->append_node(root);

	if (explorerView)
	{
		// Access the property store that Explorer would see - will not always be our handler.
		// GPS_READWRITE, used before, needlessly failed for read-only files and files in use.
		hr = SHGetPropertyStoreFromParsingName(targetFile.c_str(), NULL, GPS_HANDLERPROPERTIESONLY,
			IID_IPropertyStore, (void **)pStore.ReleaseAndGetAddressOf());
	}
	else
	{
		// Always use our own handler, which will access the alternate stream
		hr = FileMetaStorage::OpenStore(targetFile, false, pStore.ReleaseAndGetAddressOf());
	}

	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_PSCREATE_1, hr);

	DWORD cProps;
	hr = pStore->GetCount(&cProps);
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_IPS_GETCOUNT_1, hr);

	vector<PROPERTYKEY> keys(cProps);
	for (DWORD i = 0; i < cProps; i++)
	{
		hr = pStore->GetAt(i, &keys[i]);
		if( FAILED(hr) )
			throw CPHException(ERROR_UNKNOWN_PROPERTY, hr, IDS_E_IPS_GETAT_1, hr);
	}

	// Sort keys into their property sets
	// We used to use IPropertyStorage to get the grouping, but this worked badly with Unicode property value
	sort(keys.begin(), keys.end());

	// Loop through all the properties
	DWORD index = 0;

	while( index < cProps)
	{
		// Export the properties in the property set - throws exceptions on error
		ExportPropertySetData( doc, root, keys.data(), cProps, index, pStore.Get() );
	}
}

// throws CPHException on error
void ExportPropertySetData (xml_document<WCHAR> *doc, xml_node<WCHAR> *root, PROPERTYKEY* keys, DWORD count, DWORD& index, IPropertyStore* pStore)
{
    HRESULT hr = E_UNEXPECTED;

    PROPVARIANT propvar;
	GUID currFmtid = keys[index].fmtid;

	PropVariantInit( &propvar );

	WCHAR * pGuid = doc->allocate_string(NULL, 64);
	StringFromGUID2( currFmtid, pGuid, 64);

	xml_node<WCHAR> *storage = doc->allocate_node(node_element, StorageNodeName);
	root->append_node(storage);

	xml_attribute<WCHAR> * attr = NULL;
    if( FMTID_SummaryInformation == currFmtid )
		attr = doc->allocate_attribute(DescriptionAttrName, L"SummaryInformation");
    else if( FMTID_DocSummaryInformation == currFmtid )
       attr = doc->allocate_attribute(DescriptionAttrName, L"DocumentSummaryInformation" );
    else if( FMTID_UserDefinedProperties == currFmtid )
       attr = doc->allocate_attribute(DescriptionAttrName, L"UserDefined" );
	if (attr != NULL)
		storage->append_attribute(attr);

	attr = doc->allocate_attribute(FormatIDAttrName, pGuid);
	storage->append_attribute(attr);

	try
	{
		// Loop through each property with the same FMTID.
		// The index is checked first: FileMeta 1.6 read past the end of the keys after the last property set.
		for(; index < count && currFmtid == keys[index].fmtid; index++ )
		{
			// Read the property out of the property set
			PropVariantInit( &propvar );
			hr = pStore->GetValue(keys[index], &propvar);
			if( FAILED(hr) )
				throw CPHException(ERROR_UNKNOWN_PROPERTY, hr, IDS_E_IPS_GETVALUE_3, hr, keys[index].pid, pGuid);

			// Export the property value, type, and so on.
			WCHAR* wszId = doc->allocate_string(NULL, 20);
			WCHAR* wszTypeId = doc->allocate_string(NULL, 20);
			WCHAR* wszType = doc->allocate_string(NULL, MAX_PATH + 1);

			StringCchPrintf (wszId, 20, L"%d", keys[index].pid);
			StringCchPrintf (wszTypeId, 20, L"%d", propvar.vt);
			ConvertVarTypeToString( propvar.vt, wszType, MAX_PATH);

			xml_node<WCHAR> *prop = doc->allocate_node(node_element, PropertyNodeName);
			storage->append_node(prop);

			PWSTR pName = NULL;
			hr = PSGetNameFromPropertyKey(keys[index], &pName);

			// If we don't get a name, don't worry as it is for documentation only and not read on import
			if (SUCCEEDED(hr))
			{
				WCHAR* wszName = doc->allocate_string(pName, wcslen(pName)+1);
				CoTaskMemFree(pName);
				attr = doc->allocate_attribute(NameAttrName, wszName);
				prop->append_attribute(attr);
			}

			attr = doc->allocate_attribute(PropertyIdAttrName, wszId);
			prop->append_attribute(attr);

			attr = doc->allocate_attribute(TypeAttrName, wszType);
			prop->append_attribute(attr);

			attr = doc->allocate_attribute(TypeIdAttrName, wszTypeId);
			prop->append_attribute(attr);

			// PSFormatForDisplay would be natural here if we wanted max readability, as it formats nicely and respects locale,
			// but we use coercion because we're more concerned with round-tripping the value when we import it again.
			// The exception is the vector (array) types where we want the multi-value formatting, and coercion to a simple string fails anyway.
			// It does put a blank after each semicolon separator though, which we have to remove on import.
			if (propvar.vt & VT_VECTOR)
			{
				// The value is allocated to fit: a MAX_PATH buffer made the export fail when, say, the tags were longer
				PWSTR pszDisplay = NULL;
				hr = PSFormatForDisplayAlloc(keys[index], propvar, PDFF_DEFAULT, &pszDisplay);

				if (SUCCEEDED(hr))
				{
					WCHAR* wszDisp = doc->allocate_string(pszDisplay, wcslen(pszDisplay)+1);
					CoTaskMemFree(pszDisplay);

					xml_node<WCHAR> *node = doc->allocate_node(node_element, ValueNodeName, wszDisp);
					prop->append_node(node);
				}
				else
					throw CPHException(ERROR_INVALID_FUNCTION, hr, IDS_E_PSFORMAT_3, hr, keys[index].pid, pGuid);
			}
			else
			{
				PROPVARIANT propvarString = {0};
				hr = PropVariantChangeType(&propvarString, propvar, 0, VT_LPWSTR);

				if (SUCCEEDED(hr))
				{
					WCHAR* wszDisp = doc->allocate_string(propvarString.pwszVal, wcslen(propvarString.pwszVal)+1);

					xml_node<WCHAR> *node = doc->allocate_node(node_element, ValueNodeName, wszDisp);
					prop->append_node(node);
				}
				PropVariantClear(&propvarString);
				if (FAILED(hr))
					throw CPHException(ERROR_INVALID_FUNCTION, hr, IDS_E_PSFORMAT_3, hr, keys[index].pid, pGuid);
			}
			PropVariantClear( &propvar );
        }
    }
	catch (CPHException&)
    {
		PropVariantClear( &propvar );
		throw;
    }

    PropVariantClear( &propvar );
}

// throws CPHException on error
void ImportMetadata (xml_document<WCHAR> *doc, wstring targetFile)
{
	// FileMeta 1.6 appended an empty Metadata node to the document here, which was never used
	xml_node<WCHAR>* root = doc->first_node();
	if (root == NULL || wcscmp(root->name(), MetadataNodeName) != 0)
		throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_ROOT_1, root != NULL ? root->name() : L"");

	// Don't touch the storage if there is no metadata
	if (!root->first_node())
		return;

	// Declared first, so that it puts Date Modified back after the metadata has been closed
	CPreserveDateModified preserveDate(targetFile);
	ComPtr<IPropertySetStorage> pPropSetStg;
	ComPtr<IPropertyStore> pStore;

	HRESULT hr = FileMetaStorage::OpenPropertySetStorage(targetFile, true, pPropSetStg.ReleaseAndGetAddressOf());
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_IPSS_1, hr);

	// A damaged property set would make the Commit fail (upstream issue #93). If it cannot be deleted,
	// the Commit reports the error.
	FileMetaStorage::DeleteDamagedSets(pPropSetStg.Get());

	// We use IPropertyStore for writing for simplicity
	hr = FileMetaStorage::CreateStore(pPropSetStg.Get(), true, pStore.ReleaseAndGetAddressOf());
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_PSCREATE_1, hr);

	// iterate over the storages
	xml_node<WCHAR>* stor = root->first_node();
	while (stor)
	{
		if (wcscmp(stor->name(), StorageNodeName) != 0)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_STORAGE_1, stor->name());

		xml_attribute<WCHAR>* id = stor->first_attribute(FormatIDAttrName);
		if (!id)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_NOFORMATID);

		FMTID fmtid;
		hr = CLSIDFromString (id->value(), &fmtid);
		if (FAILED(hr))
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_BADFORMATID_1, id->value());

		ImportPropertySetData(doc, stor, fmtid, pStore.Get());

		stor = stor->next_sibling();
	}

	// FileMeta 1.6 ignored a failure here, and so reported success when nothing had been written
	hr = pStore->Commit();
	if (FAILED(hr))
		throw CPHException(ERROR_WRITE_FAULT, hr, IDS_E_IPS_COMMIT_1, hr);
}


// throws CPHException on error
void ImportPropertySetData (xml_document<WCHAR> *doc, xml_node<WCHAR> *stor, FMTID fmtid, IPropertyStore* pStore)
{
 	// iterate over the properties
	xml_node<WCHAR>* prop = stor->first_node();
	while (prop)
	{
		if (wcscmp(prop->name(), PropertyNodeName) != 0)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_PROPERTY_1, prop->name());

		// OK if this is missing
		xml_attribute<WCHAR>* name = prop->first_attribute(NameAttrName);

		xml_attribute<WCHAR>* id = prop->first_attribute(PropertyIdAttrName);
		if (!id)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_NOID);

		xml_attribute<WCHAR>* idType = prop->first_attribute(TypeIdAttrName);
		if (!idType)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_NOTYPEID_1, name != NULL ? name->value(): id->value());

		xml_node<WCHAR>* val = prop->first_node(ValueNodeName);
		if (!val)
			throw CPHException(ERROR_XML_PARSE_ERROR, E_UNEXPECTED, IDS_E_NOVALUE_1, name != NULL ? name->value(): id->value());

		WCHAR* stop;
		VARTYPE vt = (VARTYPE) wcstol(idType->value(), &stop, 10);
		PROPERTYKEY key;
		key.fmtid = fmtid;
		key.pid =  wcstol(id->value(), &stop, 10);

		PROPVARIANT propvarString = {0};
		PROPVARIANT propvarValue = {0};

		try
		{
			HRESULT hr;

			// Coercion does not handle array strings well, or other array types at all
			// We need to split the input into an array of string values that can be coerced
			if (vt & VT_VECTOR)
			{
				wstring s = val->value();
				std::vector<std::wstring> ss = wsplit(s, L';');

				std::vector<PCWSTR> ps(ss.size());
				for (size_t i = 0; i < ss.size(); i++)
				{
					// Non-first elements begin with a blank after each ';' put there by formatting for display on export
					// If present, remove
					if (i > 0 && ss[i].size() > 0 && ss[i][0] == L' ')
						ps[i] = ss[i].c_str() + 1;
					else
						ps[i] = ss[i].c_str();
				}

				hr = InitPropVariantFromStringVector(ps.data(), (ULONG)ps.size(), &propvarString);
			}
			else
				hr = InitPropVariantFromString(val->value(), &propvarString);

			if (SUCCEEDED(hr))
			{
				hr = PropVariantChangeType(&propvarValue, propvarString, 0, vt);
				if (SUCCEEDED(hr))
				{
					hr = pStore->SetValue(key, propvarValue);
					if (FAILED(hr))
						throw CPHException(ERROR_UNKNOWN_PROPERTY, hr, IDS_E_IPS_SETVALUE_2, hr, name != NULL ? name->value(): id->value());

					TRACEF(L"Set property with Name or Id %s to %s\n",  name != NULL ? name->value(): id->value(), val->value() );

					PropVariantClear(&propvarString);
					PropVariantClear(&propvarValue);
				}
				else
					throw CPHException(ERROR_INVALID_FUNCTION, hr, IDS_E_VAR_COERCE_2, hr, name != NULL ? name->value(): id->value());
			}
			else
				throw CPHException(ERROR_INVALID_FUNCTION, hr, IDS_E_VAR_INIT_2, hr, name != NULL ? name->value(): id->value());
		}
		catch (CPHException&)
		{
			PropVariantClear(&propvarString);
			PropVariantClear(&propvarValue);
			throw;
		}

		prop = prop->next_sibling();
	}
}

void DeleteMetadata (wstring targetFile)
{
	// Declared first, so that it puts Date Modified back after the metadata has been closed
	CPreserveDateModified preserveDate(targetFile);
	ComPtr<IPropertySetStorage> pPropSetStg;
	ComPtr<IEnumSTATPROPSETSTG> penum;
	STATPROPSETSTG statpropsetstg;

	HRESULT hr = FileMetaStorage::OpenPropertySetStorage(targetFile, true, pPropSetStg.ReleaseAndGetAddressOf());
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_IPSS_1, hr);

	hr = pPropSetStg->Enum( penum.ReleaseAndGetAddressOf() );
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_IPSS_ENUM_1, hr);

	// Find all the property sets first, as deleting them while enumerating them could miss some
	vector<FMTID> fmtids;
	memset( &statpropsetstg, 0, sizeof(statpropsetstg) );
	while( S_OK == (hr = penum->Next( 1, &statpropsetstg, NULL )) )
		fmtids.push_back(statpropsetstg.fmtid);
	if( FAILED(hr) )
		throw CPHException(ERROR_OPEN_FAILED, hr, IDS_E_IPSS_ENUM_NEXT_1, hr);
	penum.Reset();

	// Delete all the property sets, including any that are damaged
	for (const FMTID& fmtid : fmtids)
	{
		hr = pPropSetStg->Delete(fmtid);
		if( FAILED(hr) )
		{
			WCHAR pGuid[64];
			StringFromGUID2( fmtid, pGuid, 64);
			throw CPHException(ERROR_UNKNOWN_PROPERTY, hr, IDS_E_IPSS_DELETE_2, hr, pGuid);
		}
	}
}

#pragma region XML files

// Metadata XML files are UTF-16 with a byte order mark and CRLF line endings, as FileMeta has always written them.
// The file APIs are given paths in the \\?\ form where needed, so that files with long paths can be exported
// and imported (upstream issue #157).
void WriteMetadataXmlFile (const wstring& xmlFile, xml_document<WCHAR> *doc, bool hidden)
{
	// writing to a string rather than directly to the stream is odd, but writing directly does not compile
	// (trying to access a private constructor on traits - a typically arcane template issue)
	wstring xml;
	print(std::back_inserter(xml), *doc, 0);

	wstring text;
	text.reserve(xml.size() + xml.size() / 16 + 2);
	text += static_cast<WCHAR>(0xFEFF);
	for (WCHAR c : xml)
	{
		if (c == L'\n')
			text += L'\r';
		text += c;
	}

	// Creating the file afresh fails with access denied when it already exists and is hidden, as when the user
	// keeps the XML files hidden beside their files (upstream issue #132). So an existing file is opened as it is,
	// keeping its attributes, and cut to the new length once it has been written.
	wstring path = FileMetaPaths::ToExtendedPath(xmlFile);
	HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, hidden ? FILE_ATTRIBUTE_HIDDEN : FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE)
	{
		DWORD err = GetLastError();
		throw CPHException(err, HRESULT_FROM_WIN32(err), IDS_E_XML_OPEN_2, err, xmlFile.c_str());
	}
	bool existed = GetLastError() == ERROR_ALREADY_EXISTS;

	DWORD cb = static_cast<DWORD>(text.size() * sizeof(WCHAR));
	DWORD written = 0;
	DWORD err = ERROR_SUCCESS;
	if (!WriteFile(h, text.c_str(), cb, &written, NULL))
		err = GetLastError();
	else if (written != cb)
		err = ERROR_WRITE_FAULT;
	else if (!SetEndOfFile(h))
		err = GetLastError();
	CloseHandle(h);

	if (err != ERROR_SUCCESS)
		throw CPHException(err, HRESULT_FROM_WIN32(err), IDS_E_XML_WRITE_2, err, xmlFile.c_str());

	// A new file was created hidden; an existing one that was visible is hidden now
	if (hidden && existed)
	{
		DWORD attributes = GetFileAttributesW(path.c_str());
		if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN) == 0)
			SetFileAttributesW(path.c_str(), attributes | FILE_ATTRIBUTE_HIDDEN);
	}
}

namespace
{
	wstring Widen(const char* bytes, size_t cb, UINT codePage, DWORD flags)
	{
		if (cb == 0 || cb > INT_MAX)
			return wstring();
		int cch = MultiByteToWideChar(codePage, flags, bytes, static_cast<int>(cb), NULL, 0);
		if (cch <= 0)
			return wstring();
		wstring text(cch, L'\0');
		MultiByteToWideChar(codePage, flags, bytes, static_cast<int>(cb), &text[0], cch);
		return text;
	}
}

// Reads and parses a metadata XML file into the document
void ReadMetadataXmlFile (const wstring& xmlFile, xml_document<WCHAR> *doc)
{
	// Much bigger than any real metadata, but small enough to read into memory
	const LONGLONG MaxXmlFileSize = 64 * 1024 * 1024;

	wstring path = FileMetaPaths::ToExtendedPath(xmlFile);
	HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE)
	{
		DWORD err = GetLastError();
		throw CPHException(err, HRESULT_FROM_WIN32(err), IDS_E_XML_OPEN_2, err, xmlFile.c_str());
	}

	vector<char> bytes;
	DWORD err = ERROR_SUCCESS;
	LARGE_INTEGER size;
	if (!GetFileSizeEx(h, &size))
		err = GetLastError();
	else if (size.QuadPart > MaxXmlFileSize)
		err = ERROR_FILE_TOO_LARGE;
	else if (size.QuadPart > 0)
	{
		bytes.resize(static_cast<size_t>(size.QuadPart));
		DWORD read = 0;
		if (!ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &read, NULL))
			err = GetLastError();
		else
			bytes.resize(read);
	}
	CloseHandle(h);

	if (err != ERROR_SUCCESS)
		throw CPHException(err, HRESULT_FROM_WIN32(err), IDS_E_XML_READ_2, err, xmlFile.c_str());

	// Exported files are UTF-16 with a byte order mark. Files from early versions of FileMeta, and files edited
	// by hand, may instead be UTF-8, with or without a byte order mark, or in the ANSI code page.
	wstring text;
	const unsigned char* p = reinterpret_cast<const unsigned char*>(bytes.data());
	size_t cb = bytes.size();
	if (cb >= 2 && p[0] == 0xFF && p[1] == 0xFE)
		text.assign(reinterpret_cast<const WCHAR*>(p + 2), (cb - 2) / sizeof(WCHAR));
	else
	{
		size_t skip = (cb >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) ? 3 : 0;
		text = Widen(bytes.data() + skip, cb - skip, CP_UTF8, MB_ERR_INVALID_CHARS);
		if (text.empty())
			text = Widen(bytes.data() + skip, cb - skip, CP_ACP, 0);
	}

	// rapidxml parses in place, so the text is copied into the document, which keeps it
	WCHAR * xml = doc->allocate_string(text.c_str(), text.size() + 1);

	try
	{
		doc->parse<0>(xml);
	}
	catch(parse_error& e)
	{
		wstring error = Widen(e.what(), strlen(e.what()), CP_ACP, 0);

		// Show where the error is with up to 20 characters of the text there
		const WCHAR* where = e.where<WCHAR>();
		wstring content = where != NULL ? wstring(where, (std::min)(wcslen(where), static_cast<size_t>(20))) : wstring();

		throw CPHException(ERROR_XML_PARSE_ERROR, E_FAIL, IDS_E_XML_PARSE_ERROR_3, error.c_str(), content.c_str(), xmlFile.c_str());
	}
}

#pragma endregion
