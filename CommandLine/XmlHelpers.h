// Copyright (c) 2014, Dijji, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.#include "stdafx.h"
#include "stdafx.h"
#include <string>
#include <map>
#include <vector>
#include <shlwapi.h>
#include <propsys.h>
#include <propkey.h>
#include <Propvarutil.h>
#undef RAPIDXML_NO_EXCEPTIONS
#include "rapidxml.hpp"
#include "rapidxml_print.hpp"
#include "resource.h"

using namespace rapidxml;
using namespace std;

static const WCHAR* MetadataFileSuffix	= L".metadata.xml";

class CPHException 
{
public:
	CPHException (int err, HRESULT hr, UINT uResourceId, ...);

	int GetError();
	HRESULT GetHResult();
	WCHAR*  GetMessage();

private:
	int		_err;		// error code from winerror.h
	HRESULT _hr;		// COM error
	WCHAR   _pszError[2048];	// messages can hold paths, which can be much longer than MAX_PATH
};

class CExtensionChecker
{
private:
	std::map<std::wstring, int> m_extensions;		// map of extensions checked so far

public:
	// See if file is handled by our property handler, or another, or none
	int HasPropertyHandler(wstring fileName);
};

int AccessResourceString(UINT uId, LPWSTR lpBuffer, int nBufferMax);

// Converters and string helpers
std::vector<std::wstring> &wsplit(const std::wstring &s, WCHAR delim, std::vector<std::wstring> &elems);
std::vector<std::wstring> wsplit(const std::wstring &s, WCHAR delim);

void ConvertVarTypeToString( VARTYPE vt, WCHAR *pwszType, size_t cchType );

// Tracing
#if defined(_DEBUG) && defined(WIN32)
#define TRACEF OutputDebugStringFormat
void OutputDebugStringFormat( const WCHAR* lpszFormat, ... );
#else
#define TRACEF	__noop
#endif

HRESULT MetadataPresent(wstring targetFile);
void ExportMetadata (xml_document<WCHAR> *doc, wstring targetFile, bool explorerView = false);
void ExportPropertySetData (xml_document<WCHAR> *doc, xml_node<WCHAR> *root, PROPERTYKEY* keys, DWORD count, DWORD& index, IPropertyStore* pStore);

void ImportMetadata (xml_document<WCHAR> *doc, wstring targetFile);
void ImportPropertySetData (xml_document<WCHAR> *doc, xml_node<WCHAR> *stor, FMTID fmtid, IPropertyStore* pStore);

void DeleteMetadata (wstring targetFile);

// The XML files that metadata is exported to and imported from. Both throw CPHException on error.
// hidden makes the XML file hidden; a file that is already hidden stays hidden either way.
void WriteMetadataXmlFile (const wstring& xmlFile, xml_document<WCHAR> *doc, bool hidden = false);
void ReadMetadataXmlFile (const wstring& xmlFile, xml_document<WCHAR> *doc);



