// Some parts copied from CppShellExtContextMenuHandler Copyright (c) Microsoft Corporation and subject to the Microsoft Public License: http://www.microsoft.com/opensource/licenses.mspx#Ms-PL.
// All other code Copyright (c) 2013, Dijji, 2026 FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// The Metadata submenu that Explorer shows for files.
//
// There are two handlers, with different CLSIDs, implemented by the one class:
// - CContextMenuHandler, for file types that use FileMeta's property handler, offers Export, Import and Delete
//   of the metadata in FileMeta's alternate data streams;
// - CExportContextMenuHandler, for file types that have some other property handler, offers only Export, of the
//   properties that Explorer shows.

#include <windows.h>
#include <shlwapi.h>
#include <propkey.h>
#include <Propvarutil.h>
#include <shlobj.h>     // For IShellExtInit and IContextMenu
#include <strsafe.h>
#include <string>
#include <vector>
#include "..\CommandLine\XmlHelpers.h"
#include "..\Common\FileMetaSettings.h"
#include "resource.h"
#include "dll.h"
#include "RegisterExtension.h"
using namespace std;
using namespace rapidxml;

// The commands' identifier offsets
#define IDM_EXPORT              0
#define IDM_IMPORT              1
#define IDM_DELETE              2
#define IDM_SUBMENU             3
#define IDM_COUNT               4

static const WCHAR* PropertyHandlerDescription          = L"File Metadata Context Menu Handler";
static const WCHAR* ExportPropertyHandlerDescription    = L"File Metadata Export Context Menu Handler";
static const char*  ExportVerbA                         = "CMHExport";
static const char*  ImportVerbA                         = "CMHImport";
static const char*  DeleteVerbA                         = "CMHDelete";
static const WCHAR* ExportVerb                          = L"CMHExport";
static const WCHAR* ImportVerb                          = L"CMHImport";
static const WCHAR* DeleteVerb                          = L"CMHDelete";

extern HINSTANCE g_hInst;

namespace
{
    wstring LoadResourceString(UINT id)
    {
        // With a buffer size of 0, LoadString returns a pointer to the read-only resource itself
        const WCHAR* p = nullptr;
        int cch = LoadStringW(g_hInst, id, reinterpret_cast<LPWSTR>(&p), 0);
        return (cch > 0 && p != nullptr) ? wstring(p, cch) : wstring();
    }

    bool FileExists(const wstring& path)
    {
        return GetFileAttributesW(FileMetaPaths::ToExtendedPath(path).c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    // Files in OneDrive and other cloud folders can be placeholders, whose content is downloaded when it is
    // opened. Building a menu should never cause that, so such files are not looked into.
    bool IsPlaceholder(const wstring& path)
    {
        DWORD attributes = GetFileAttributesW(FileMetaPaths::ToExtendedPath(path).c_str());
        return attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) != 0;
    }

    // Tells Explorer that the file's properties have changed, so that it shows the new ones
    void NotifyChanged(const wstring& path)
    {
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path.c_str(), nullptr);
    }
}

class CContextMenuHandler : public IShellExtInit, public IContextMenu
{
public:
    explicit CContextMenuHandler(bool exportOnly) : _cRef(1), m_exportOnly(exportOnly)
    {
        DllAddRef();
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void ** ppv)
    {
        static const QITAB qit[] =
        {
	        QITABENT(CContextMenuHandler, IContextMenu),
	        QITABENT(CContextMenuHandler, IShellExtInit),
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
            delete this;
        }
        return cRef;
    }

    // IShellExtInit
    IFACEMETHODIMP Initialize(LPCITEMIDLIST pidlFolder, LPDATAOBJECT pDataObj, HKEY hKeyProgID);

    // IContextMenu
    IFACEMETHODIMP QueryContextMenu(HMENU hMenu, UINT indexMenu, UINT idCmdFirst, UINT idCmdLast, UINT uFlags);
    IFACEMETHODIMP InvokeCommand(LPCMINVOKECOMMANDINFO pici);
    IFACEMETHODIMP GetCommandString(UINT_PTR idCommand, UINT uFlags, UINT *pwReserved, LPSTR pszName, UINT cchMax);

private:
	~CContextMenuHandler()
    {
        DllRelease();
    }

    bool FindCommand(LPCMINVOKECOMMANDINFO pici, UINT& command) const;
    void Export();
    void Import();
    void Delete();
    void ShowError(LPCMINVOKECOMMANDINFO pici, UINT titleId, CPHException& e) const;

    long _cRef;
    bool m_exportOnly;
	CExtensionChecker m_checker;
	std::vector<std::wstring> m_files;
};


#pragma region IShellExtInit

// Initialize the context menu handler with the files that it is for.
// If any value other than S_OK is returned from the method, the context menu item is not displayed.
IFACEMETHODIMP CContextMenuHandler::Initialize(
    LPCITEMIDLIST pidlFolder, LPDATAOBJECT pDataObj, HKEY hKeyProgID)
{
    // Initialize can be called more than once, for example when more than 16 files are selected,
    // and FileMeta 1.6 then added the files to those it already had
    m_files.clear();

    if (NULL == pDataObj)
        return E_INVALIDARG;

    try
    {
        FORMATETC fe = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM stm;
        if (FAILED(pDataObj->GetData(&fe, &stm)))
            return E_FAIL;  // not file system items, for example some Start menu items (upstream issue #14)

        HDROP hDrop = static_cast<HDROP>(GlobalLock(stm.hGlobal));
        if (hDrop != NULL)
        {
            UINT nFiles = DragQueryFileW(hDrop, 0xFFFFFFFF, NULL, 0);
            for (UINT i = 0; i < nFiles; i++)
            {
                // FileMeta 1.6 used a MAX_PATH buffer here, and passed its size in bytes where DragQueryFile takes
                // characters, so a file with a longer path overran it and brought Explorer down (upstream issue #157)
                UINT cch = DragQueryFileW(hDrop, i, NULL, 0);
                if (cch == 0)
                    continue;
                wstring file(cch + 1, L'\0');
                cch = DragQueryFileW(hDrop, i, &file[0], cch + 1);
                file.resize(cch);
                if (!file.empty())
                    m_files.push_back(file);
            }
            GlobalUnlock(stm.hGlobal);
        }
        ReleaseStgMedium(&stm);
    }
    catch (...)
    {
        m_files.clear();
    }

    return m_files.empty() ? E_FAIL : S_OK;
}

#pragma endregion

#pragma region IContextMenu

//
//   FUNCTION: CContextMenuHandler::QueryContextMenu
//
//   PURPOSE: The Shell calls IContextMenu::QueryContextMenu to allow the
//            context menu handler to add its menu items to the menu. It
//            passes in the HMENU handle in the hmenu parameter. The
//            indexMenu parameter is set to the index to be used for the
//            first menu item that is to be added.
//
IFACEMETHODIMP CContextMenuHandler::QueryContextMenu(
    HMENU hMenu, UINT indexMenu, UINT idCmdFirst, UINT idCmdLast, UINT uFlags)
{
    // If uFlags include CMF_DEFAULTONLY then we should not do anything, and likewise if there is nothing
    // to act on, or not enough command identifiers for our items
    if ((CMF_DEFAULTONLY & uFlags) || m_files.empty() || idCmdLast < idCmdFirst || idCmdLast - idCmdFirst < IDM_COUNT - 1)
        return MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_NULL, 0);

    // Nothing may be thrown back into the shell: it would end the program showing the menu
    HMENU hSubmenu = NULL;
    try
    {
        // The XML file, named in full only when there is just one file, as the menu would be too wide otherwise
        bool single = m_files.size() == 1;
        wstring xmlFile = single ? m_files[0] + MetadataFileSuffix : wstring();
        wstring xmlName = single ? wstring(PathFindFileNameW(xmlFile.c_str())) : LoadResourceString(IDS_XML_FILE);

        hSubmenu = CreatePopupMenu();
        if (hSubmenu == NULL)
            return HRESULT_FROM_WIN32(GetLastError());

        // Export
        wstring text = LoadResourceString(IDS_EXPORT) + xmlName;
        if (!AppendMenuW(hSubmenu, MF_STRING, idCmdFirst + IDM_EXPORT, text.c_str()))
            throw HRESULT_FROM_WIN32(GetLastError());

        if (!m_exportOnly)
        {
            // Import, greyed if the single file's XML file does not exist
            text = LoadResourceString(IDS_IMPORT) + xmlName;
            UINT flags = MF_STRING;
            if (single && !FileExists(xmlFile))
                flags |= MF_GRAYED;
            if (!AppendMenuW(hSubmenu, flags, idCmdFirst + IDM_IMPORT, text.c_str()))
                throw HRESULT_FROM_WIN32(GetLastError());

            // Delete, greyed if the single file has no metadata. A cloud placeholder is not opened to find out.
            text = LoadResourceString(IDS_DELETE);
            flags = MF_STRING;
            if (single && !IsPlaceholder(m_files[0]) && S_OK != MetadataPresent(m_files[0]))
                flags |= MF_GRAYED;
            if (!AppendMenuW(hSubmenu, flags, idCmdFirst + IDM_DELETE, text.c_str()))
                throw HRESULT_FROM_WIN32(GetLastError());
        }

        // Insert the submenu into the context menu provided by Explorer
        text = LoadResourceString(IDS_METADATA);
        MENUITEMINFOW mii = { sizeof(mii) };
        mii.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
        mii.wID = idCmdFirst + IDM_SUBMENU;
        mii.hSubMenu = hSubmenu;
        mii.dwTypeData = const_cast<LPWSTR>(text.c_str());
        if (!InsertMenuItemW(hMenu, indexMenu, TRUE, &mii))
            throw HRESULT_FROM_WIN32(GetLastError());

        // The submenu now belongs to the context menu
        return MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_NULL, IDM_COUNT);
    }
    catch (HRESULT hr)
    {
        if (hSubmenu != NULL)
            DestroyMenu(hSubmenu);
        return FAILED(hr) ? hr : E_FAIL;
    }
    catch (...)
    {
        if (hSubmenu != NULL)
            DestroyMenu(hSubmenu);
        return E_FAIL;
    }
}

// Commands can be given by offset or, as GetCommandString describes them, by verb
bool CContextMenuHandler::FindCommand(LPCMINVOKECOMMANDINFO pici, UINT& command) const
{
    if (IS_INTRESOURCE(pici->lpVerb))
    {
        command = LOWORD(pici->lpVerb);
        return command == IDM_EXPORT || (!m_exportOnly && (command == IDM_IMPORT || command == IDM_DELETE));
    }

    if (pici->cbSize >= sizeof(CMINVOKECOMMANDINFOEX) && (pici->fMask & CMIC_MASK_UNICODE))
    {
        LPCWSTR verb = reinterpret_cast<LPCMINVOKECOMMANDINFOEX>(pici)->lpVerbW;
        if (verb != NULL && !IS_INTRESOURCE(verb))
        {
            if (StrCmpIW(verb, ExportVerb) == 0) { command = IDM_EXPORT; return true; }
            if (m_exportOnly) return false;
            if (StrCmpIW(verb, ImportVerb) == 0) { command = IDM_IMPORT; return true; }
            if (StrCmpIW(verb, DeleteVerb) == 0) { command = IDM_DELETE; return true; }
            return false;
        }
    }

    if (StrCmpIA(pici->lpVerb, ExportVerbA) == 0) { command = IDM_EXPORT; return true; }
    if (m_exportOnly) return false;
    if (StrCmpIA(pici->lpVerb, ImportVerbA) == 0) { command = IDM_IMPORT; return true; }
    if (StrCmpIA(pici->lpVerb, DeleteVerbA) == 0) { command = IDM_DELETE; return true; }
    return false;
}

//
//   FUNCTION: CContextMenuHandler::InvokeCommand
//
//   PURPOSE: This method is called when a user clicks a menu item to tell
//            the handler to run the associated command. The lpcmi parameter
//            points to a structure that contains the needed information.
//
IFACEMETHODIMP CContextMenuHandler::InvokeCommand(LPCMINVOKECOMMANDINFO pici)
{
    if (pici == NULL)
        return E_INVALIDARG;

    UINT command;
    if (!FindCommand(pici, command))
        return E_INVALIDARG;

    UINT titleId = command == IDM_EXPORT ? IDS_EXPORT_FAILED : command == IDM_IMPORT ? IDS_IMPORT_FAILED : IDS_DELETE_FAILED;
    try
    {
        switch (command)
        {
        case IDM_EXPORT:
            Export();
            break;
        case IDM_IMPORT:
            Import();
            break;
        case IDM_DELETE:
            Delete();
            break;
        }
        // FileMeta 1.6 returned E_FAIL after a successful import or delete
        return S_OK;
    }
    catch (CPHException& e)
    {
        ShowError(pici, titleId, e);
        return e.GetHResult();
    }
    catch (...)
    {
        return E_FAIL;
    }
}

void CContextMenuHandler::Export()
{
    bool hidden = FileMetaSettings::GetDword(FileMetaSettings::HideExportedXml, 0) != 0;
    for (const wstring& file : m_files)
    {
        // In the multi-file case, we know only that at least one of the files has our context menu,
        // so we need to check the extension of each file to see if a property handler is configured for it
        if (m_files.size() > 1 && 0 == m_checker.HasPropertyHandler(file))
            continue;

        // Build an XML document containing the metadata, as Explorer sees it for files with another property handler
        xml_document<WCHAR> doc;
        ExportMetadata(&doc, file, m_exportOnly);
        WriteMetadataXmlFile(file + MetadataFileSuffix, &doc, hidden);
    }
}

void CContextMenuHandler::Import()
{
    for (const wstring& file : m_files)
    {
        wstring xmlFile = file + MetadataFileSuffix;

        // In the multi-file case, we know only that at least one of the files has our context menu,
        // so we need to check the extension of each file to see if our property handler is configured for it,
        // and files that have no XML file are passed over
        if (m_files.size() > 1 && (1 != m_checker.HasPropertyHandler(file) || !FileExists(xmlFile)))
            continue;

        xml_document<WCHAR> doc;
        ReadMetadataXmlFile(xmlFile, &doc);
        ImportMetadata(&doc, file);
        NotifyChanged(file);
    }
}

void CContextMenuHandler::Delete()
{
    for (const wstring& file : m_files)
    {
        // In the multi-file case, we know only that at least one of the files has our context menu,
        // so we need to check the extension of each file to see if our property handler is configured for it.
        // Also, we need to check if metadata is present, to avoid adding an empty alternate stream by opening
        // r/w when no metadata stream is present
        if (m_files.size() > 1 && (1 != m_checker.HasPropertyHandler(file) || S_OK != MetadataPresent(file)))
            continue;

        DeleteMetadata(file);
        NotifyChanged(file);
    }
}

// Errors are shown over the window that the command came from, unless the caller has asked for no UI
void CContextMenuHandler::ShowError(LPCMINVOKECOMMANDINFO pici, UINT titleId, CPHException& e) const
{
    if (pici->fMask & CMIC_MASK_FLAG_NO_UI)
        return;
    wstring title = LoadResourceString(titleId);
    MessageBoxW(pici->hwnd, e.GetMessage(), title.c_str(), MB_OK | MB_ICONERROR);
}

//
//   FUNCTION: CContextMenuHandler::GetCommandString
//
//   PURPOSE: This method can be called
//            to request the verb string that is assigned to a command.
//            Either ANSI or Unicode verb strings can be requested.
//
IFACEMETHODIMP CContextMenuHandler::GetCommandString(UINT_PTR idCommand,
    UINT uFlags, UINT *pwReserved, LPSTR pszName, UINT cchMax)
{
    const WCHAR* verb = NULL;
    const char* verbA = NULL;
    switch (idCommand)
    {
    case IDM_EXPORT:
        verb = ExportVerb; verbA = ExportVerbA;
        break;
    case IDM_IMPORT:
        if (!m_exportOnly) { verb = ImportVerb; verbA = ImportVerbA; }
        break;
    case IDM_DELETE:
        if (!m_exportOnly) { verb = DeleteVerb; verbA = DeleteVerbA; }
        break;
    }

    // If the command (idCommand) is not supported by this context menu extension handler, return E_INVALIDARG
    if (verb == NULL)
        return E_INVALIDARG;

    switch (uFlags)
    {
    // GCS_VERBW is an optional feature that enables a caller to discover the canonical name for the verb
    case GCS_VERBW:
        return StringCchCopyW(reinterpret_cast<PWSTR>(pszName), cchMax, verb);
    case GCS_VERBA:
        return StringCchCopyA(pszName, cchMax, verbA);
    case GCS_VALIDATEW:
    case GCS_VALIDATEA:
        return S_OK;
    }
    return E_INVALIDARG;
}

#pragma endregion

#pragma region Registration and other COM mechanics

static HRESULT CreateInstance(bool exportOnly, REFIID riid, void **ppv)
{
    HRESULT hr = E_OUTOFMEMORY;
    CContextMenuHandler *pirm = new (std::nothrow) CContextMenuHandler(exportOnly);
    if (pirm)
    {
        hr = pirm->QueryInterface(riid, ppv);
        pirm->Release();
    }
    return hr;
}

HRESULT CContextMenuHandler_CreateInstance(REFIID riid, void **ppv)
{
    return CreateInstance(false, riid, ppv);
}

HRESULT CExportContextMenuHandler_CreateInstance(REFIID riid, void **ppv)
{
    return CreateInstance(true, riid, ppv);
}

HRESULT RegisterContextMenuHandler()
{
    // register the context menu handler COM object
    CRegisterExtension re(__uuidof(CContextMenuHandler), HKEY_LOCAL_MACHINE);
    return re.RegisterInProcServer(PropertyHandlerDescription, L"Both");
}

HRESULT UnregisterContextMenuHandler()
{
    // Unregister the context menu handler COM object.
    CRegisterExtension re(__uuidof(CContextMenuHandler), HKEY_LOCAL_MACHINE);
    return re.UnRegisterObject();
}

HRESULT RegisterExportContextMenuHandler()
{
    // register the export context menu handler COM object
    CRegisterExtension re(__uuidof(CExportContextMenuHandler), HKEY_LOCAL_MACHINE);
    return re.RegisterInProcServer(ExportPropertyHandlerDescription, L"Both");
}

HRESULT UnregisterExportContextMenuHandler()
{
    // Unregister the export context menu handler COM object.
    CRegisterExtension re(__uuidof(CExportContextMenuHandler), HKEY_LOCAL_MACHINE);
    return re.UnRegisterObject();
}

#pragma endregion
