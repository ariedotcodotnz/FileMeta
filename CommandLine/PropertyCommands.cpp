// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include "stdafx.h"
#include "PropertyCommands.h"
#include <shlobj.h>
#include <propsys.h>
#include <propkey.h>
#include <propvarutil.h>
#include <iostream>
#include <algorithm>
#include "..\Common\FileMetaSettings.h"

using namespace std;

namespace
{
    // The exit code for an error: the Windows error code where there is one
    int ExitCode(HRESULT hr)
    {
        if (HRESULT_FACILITY(hr) == FACILITY_WIN32)
            return HRESULT_CODE(hr);
        return static_cast<int>(hr);
    }

    wstring ErrorText(HRESULT hr)
    {
        WCHAR* buffer = nullptr;
        DWORD cch = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, hr, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
        wstring text;
        if (cch > 0 && buffer != nullptr)
            text.assign(buffer, cch);
        LocalFree(buffer);
        while (!text.empty() && iswspace(text.back()))
            text.pop_back();

        WCHAR code[16];
        swprintf_s(code, L"0x%08X", static_cast<unsigned int>(hr));
        return text.empty() ? wstring(L"error ") + code : text + L" (" + code + L")";
    }

    void ReportError(const wstring& target, const wstring& what, HRESULT hr, int& result)
    {
        wcerr << target << L": " << what << L": " << ErrorText(hr) << endl;
        result = ExitCode(hr);
    }

    bool EqualsIgnoreCase(const wstring& a, const wstring& b)
    {
        return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
    }

    wstring Trim(const wstring& text)
    {
        size_t first = text.find_first_not_of(L" \t");
        if (first == wstring::npos)
            return wstring();
        size_t last = text.find_last_not_of(L" \t");
        return text.substr(first, last - first + 1);
    }

    // Values of a property that holds several are separated by semicolons, as Explorer shows them
    vector<wstring> SplitValues(const wstring& text)
    {
        vector<wstring> values;
        size_t start = 0;
        while (start <= text.size())
        {
            size_t end = text.find(L';', start);
            if (end == wstring::npos)
                end = text.size();
            wstring value = Trim(text.substr(start, end - start));
            if (!value.empty())
                values.push_back(value);
            start = end + 1;
        }
        return values;
    }

    struct Property
    {
        PROPERTYKEY key = {};
        wstring name;                   // the canonical name, such as System.Keywords, where there is one
        ComPtr<IPropertyDescription> description;
        VARTYPE type = VT_LPWSTR;
        bool multiValued = false;       // holds several values, such as Tags
    };

    void Describe(REFPROPERTYKEY key, Property& prop)
    {
        prop.key = key;
        if (prop.name.empty())
        {
            WCHAR text[PKEYSTR_MAX];
            if (SUCCEEDED(PSStringFromPropertyKey(key, text, ARRAYSIZE(text))))
                prop.name = text;
        }
        if (SUCCEEDED(PSGetPropertyDescription(key, IID_PPV_ARGS(prop.description.ReleaseAndGetAddressOf()))))
        {
            PWSTR canonical = nullptr;
            if (SUCCEEDED(prop.description->GetCanonicalName(&canonical)) && canonical != nullptr)
                prop.name = canonical;
            CoTaskMemFree(canonical);

            VARTYPE vt = VT_EMPTY;
            if (SUCCEEDED(prop.description->GetPropertyType(&vt)) && vt != VT_EMPTY && vt != VT_NULL)
                prop.type = vt;

            PROPDESC_TYPE_FLAGS flags = PDTF_DEFAULT;
            if (SUCCEEDED(prop.description->GetTypeFlags(PDTF_MULTIPLEVALUES, &flags)) && (flags & PDTF_MULTIPLEVALUES))
                prop.multiValued = true;
        }
        if (prop.type & VT_VECTOR)
            prop.multiValued = true;
    }

    // Finds a property by the label that Explorer shows for it, such as Tags for System.Keywords
    bool FindByDisplayName(const wstring& name, PROPERTYKEY& key)
    {
        ComPtr<IPropertyDescriptionList> list;
        if (FAILED(PSEnumeratePropertyDescriptions(PDEF_ALL, IID_PPV_ARGS(&list))))
            return false;
        UINT count = 0;
        list->GetCount(&count);
        for (UINT i = 0; i < count; i++)
        {
            ComPtr<IPropertyDescription> description;
            if (FAILED(list->GetAt(i, IID_PPV_ARGS(&description))))
                continue;
            PWSTR display = nullptr;
            bool match = SUCCEEDED(description->GetDisplayName(&display)) && display != nullptr && EqualsIgnoreCase(display, name);
            CoTaskMemFree(display);
            if (match && SUCCEEDED(description->GetPropertyKey(&key)))
                return true;
        }
        return false;
    }

    // A property can be named by its canonical name (System.Keywords), without System. (Keywords), by its label
    // in Explorer (Tags), or as a property key ({F29F85E0-4FF9-1068-AB91-08002B27B3D9} 5)
    HRESULT ResolveProperty(const wstring& name, Property& prop)
    {
        PROPERTYKEY key;
        HRESULT hr = PSGetPropertyKeyFromName(name.c_str(), &key);
        if (FAILED(hr) && name.find(L'.') == wstring::npos)
            hr = PSGetPropertyKeyFromName((L"System." + name).c_str(), &key);
        if (FAILED(hr))
            hr = PSPropertyKeyFromString(name.c_str(), &key);
        if (FAILED(hr))
            hr = FindByDisplayName(name, key) ? S_OK : TYPE_E_ELEMENTNOTFOUND;
        if (FAILED(hr))
            return hr;

        prop.name = name;
        Describe(key, prop);
        return S_OK;
    }

    bool ResolveAll(const vector<wstring>& names, vector<Property>& props)
    {
        for (const wstring& name : names)
        {
            Property prop;
            if (FAILED(ResolveProperty(name, prop)))
            {
                wcerr << L"There is no property called " << name << L". Use a name such as System.Keywords, Keywords or Tags." << endl;
                return false;
            }
            props.push_back(prop);
        }
        return true;
    }

    bool ReadNumber(const wchar_t*& p, int digits, int& value)
    {
        value = 0;
        for (int i = 0; i < digits; i++, p++)
        {
            if (*p < L'0' || *p > L'9')
                return false;
            value = value * 10 + (*p - L'0');
        }
        return true;
    }

    // Reads a date and time as YYYY-MM-DD, optionally followed by HH:MM or HH:MM:SS after a space or T,
    // in local time, or in UTC if it ends with Z
    bool ParseDateTime(const wstring& text, FILETIME& ft)
    {
        const wchar_t* p = text.c_str();
        int year, month, day, hour = 0, minute = 0, second = 0;
        if (!ReadNumber(p, 4, year) || *p != L'-' || !ReadNumber(++p, 2, month) || *p != L'-' || !ReadNumber(++p, 2, day))
            return false;
        if (*p == L'T' || *p == L' ')
        {
            if (!ReadNumber(++p, 2, hour) || *p != L':' || !ReadNumber(++p, 2, minute))
                return false;
            if (*p == L':' && !ReadNumber(++p, 2, second))
                return false;
        }
        bool utc = *p == L'Z';
        if (utc)
            p++;
        if (*p != L'\0')
            return false;

        SYSTEMTIME st = {};
        st.wYear = static_cast<WORD>(year);
        st.wMonth = static_cast<WORD>(month);
        st.wDay = static_cast<WORD>(day);
        st.wHour = static_cast<WORD>(hour);
        st.wMinute = static_cast<WORD>(minute);
        st.wSecond = static_cast<WORD>(second);
        SYSTEMTIME utcTime = st;
        if (!utc && !TzSpecificLocalTimeToSystemTime(nullptr, &st, &utcTime))
            return false;
        return SystemTimeToFileTime(&utcTime, &ft) != FALSE;
    }

    wstring FormatValue(const Property& prop, REFPROPVARIANT value, bool raw)
    {
        if (raw && value.vt == VT_FILETIME)
        {
            // In UTC, in the same form that -s accepts
            SYSTEMTIME st;
            if (FileTimeToSystemTime(&value.filetime, &st))
            {
                WCHAR text[32];
                swprintf_s(text, L"%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
                return text;
            }
        }

        PWSTR text = nullptr;
        HRESULT hr = E_FAIL;
        if (!raw && prop.description)
            hr = prop.description->FormatForDisplay(value, PDFF_DEFAULT, &text);
        if (FAILED(hr))
            hr = PropVariantToStringAlloc(value, &text);
        wstring result = (SUCCEEDED(hr) && text != nullptr) ? text : L"";
        CoTaskMemFree(text);

        // Dates are formatted with invisible marks that say which way the text runs, which only get in the way here
        result.erase(remove_if(result.begin(), result.end(), [](wchar_t c)
            { return c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E); }), result.end());
        return result;
    }

    HRESULT OpenStore(const wstring& target, bool write, ComPtr<IPropertyStore>& store)
    {
        return SHGetPropertyStoreFromParsingName(FileMetaPaths::ToFullPath(target).c_str(), nullptr,
            write ? GPS_READWRITE : GPS_DEFAULT, IID_PPV_ARGS(store.ReleaseAndGetAddressOf()));
    }

    bool IsFolder(const wstring& target)
    {
        DWORD attributes = GetFileAttributesW(FileMetaPaths::ToExtendedPath(target).c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }

    HRESULT CurrentValues(IPropertyStore* store, const Property& prop, vector<wstring>& values)
    {
        values.clear();
        PROPVARIANT value;
        HRESULT hr = store->GetValue(prop.key, &value);
        if (SUCCEEDED(hr) && (value.vt & VT_VECTOR))
        {
            PWSTR* elements = nullptr;
            ULONG count = 0;
            hr = PropVariantToStringVectorAlloc(value, &elements, &count);
            if (SUCCEEDED(hr))
            {
                for (ULONG i = 0; i < count; i++)
                {
                    values.push_back(elements[i]);
                    CoTaskMemFree(elements[i]);
                }
                CoTaskMemFree(elements);
            }
        }
        else if (SUCCEEDED(hr) && value.vt != VT_EMPTY)
        {
            // A single value, which may be a number, as for Rating
            PWSTR text = nullptr;
            hr = PropVariantToStringAlloc(value, &text);
            if (SUCCEEDED(hr))
                values.push_back(text);
            CoTaskMemFree(text);
        }
        PropVariantClear(&value);
        return hr;
    }

    // Makes the value to store from text, in the property's own type. No values gives VT_EMPTY, which removes
    // the property.
    HRESULT MakeValue(const Property& prop, const vector<wstring>& values, PROPVARIANT* pv)
    {
        PropVariantInit(pv);
        if (values.empty())
            return S_OK;

        HRESULT hr;
        PROPVARIANT text;
        FILETIME ft;
        VARTYPE target = prop.multiValued ? static_cast<VARTYPE>(prop.type | VT_VECTOR) : prop.type;
        if (prop.multiValued)
        {
            vector<PCWSTR> pointers;
            for (const wstring& value : values)
                pointers.push_back(value.c_str());
            hr = InitPropVariantFromStringVector(pointers.data(), static_cast<ULONG>(pointers.size()), &text);
        }
        else if (target == VT_FILETIME && ParseDateTime(values[0], ft))
            hr = InitPropVariantFromFileTime(&ft, &text);
        else
            hr = InitPropVariantFromString(values[0].c_str(), &text);
        if (FAILED(hr))
            return hr;

        if (text.vt == target)
            *pv = text;
        else
        {
            hr = PropVariantChangeType(pv, text, 0, target);
            PropVariantClear(&text);
            if (FAILED(hr))
                return hr;
        }

        if (prop.description)
        {
            hr = prop.description->CoerceToCanonicalValue(pv);
            if (FAILED(hr))
            {
                PropVariantClear(pv);
                return hr;
            }
        }
        return S_OK;
    }

    // Works out the new values of a property from its current ones and the edit
    HRESULT ApplyEdit(IPropertyStore* store, const Property& prop, const PropertyEdit& edit, PROPVARIANT* pv)
    {
        vector<wstring> values;
        switch (edit.kind)
        {
        case PropertyEditKind::Set:
            if (prop.multiValued)
                values = SplitValues(edit.value);
            else if (!edit.value.empty())
                values.push_back(edit.value);
            break;

        case PropertyEditKind::Add:
        {
            HRESULT hr = CurrentValues(store, prop, values);
            if (FAILED(hr))
                return hr;
            for (const wstring& value : SplitValues(edit.value))
            {
                if (none_of(values.begin(), values.end(), [&](const wstring& v) { return EqualsIgnoreCase(v, value); }))
                    values.push_back(value);
            }
            break;
        }

        case PropertyEditKind::Remove:
            if (edit.hasValue)
            {
                HRESULT hr = CurrentValues(store, prop, values);
                if (FAILED(hr))
                    return hr;
                vector<wstring> removed = prop.multiValued ? SplitValues(edit.value) : vector<wstring>{ Trim(edit.value) };
                values.erase(remove_if(values.begin(), values.end(), [&](const wstring& v)
                    { return any_of(removed.begin(), removed.end(), [&](const wstring& r) { return EqualsIgnoreCase(v, r); }); }),
                    values.end());
            }
            break;
        }
        return MakeValue(prop, values, pv);
    }

    // "files of this type", or ".txt files"
    wstring FileTypeOf(const wstring& target)
    {
        wstring ext = FileMetaPaths::GetExtension(target);
        return ext.empty() ? wstring(L"files of this type") : ext + L" files";
    }

    HRESULT EditFile(const wstring& target, const vector<Property>& props, const vector<PropertyEdit>& edits, int& result)
    {
        ComPtr<IPropertyStore> store;
        HRESULT hr = OpenStore(target, true, store);
        if (FAILED(hr))
        {
            ReportError(target, L"cannot change its properties", hr, result);
            // Windows gives a general error when no property handler that can write is registered for the file type
            if (hr == E_FAIL || hr == E_NOTIMPL || hr == E_NOINTERFACE)
            {
                wstring type = FileTypeOf(target);
                wcerr << L"No property handler for " << type << L" can change properties. The File Meta Association Manager can add "
                      << L"File Meta's property handler for " << type << L"." << endl;
                result = ERROR_NOT_SUPPORTED;
            }
            return hr;
        }

        ComPtr<IPropertyStoreCapabilities> capabilities;
        store.As(&capabilities);

        for (size_t i = 0; i < edits.size(); i++)
        {
            const Property& prop = props[i];
            if (capabilities && capabilities->IsPropertyWritable(prop.key) != S_OK)
            {
                wstring type = FileTypeOf(target);
                wcerr << target << L": no property handler for " << type << L" can change " << prop.name
                      << L". The File Meta Association Manager can add File Meta's property handler for " << type << L"." << endl;
                result = ERROR_ACCESS_DENIED;
                return E_ACCESSDENIED;
            }

            PROPVARIANT value;
            hr = ApplyEdit(store.Get(), prop, edits[i], &value);
            if (FAILED(hr))
            {
                ReportError(target, L"\"" + edits[i].value + L"\" is not a valid value for " + prop.name, hr, result);
                result = ERROR_INVALID_PARAMETER;
                return hr;
            }
            hr = store->SetValue(prop.key, value);
            PropVariantClear(&value);
            if (FAILED(hr))
            {
                ReportError(target, L"cannot set " + prop.name, hr, result);
                return hr;
            }
        }

        hr = store->Commit();
        if (FAILED(hr))
            ReportError(target, L"cannot save the properties", hr, result);
        return hr;
    }
}

// Folders (upstream issues #35, #67, #87 and #106)
//
// Windows reads some properties of a folder, such as Tags, Title, Authors and Rating, from its desktop.ini file,
// where each is kept in a section named after its property set, as Prop<id>=<type>,<value>; for Tags:
//
//   [{F29F85E0-4FF9-1068-AB91-08002B27B3D9}]
//   Prop5=31,red;green
//
// Explorer shows them in the folder's columns, and Windows Search finds folders by them. Windows cannot write
// them itself (a folder has no writable property store), so FileMeta edits desktop.ini.
namespace
{
    wstring FolderIniPath(const wstring& folder)
    {
        wstring path = FileMetaPaths::ToFullPath(folder);
        if (!path.empty() && path.back() != L'\\')
            path += L'\\';
        return path + L"desktop.ini";
    }

    // WritePrivateProfileString writes Unicode only to a file that is already Unicode, so desktop.ini is created as
    // UTF-16, or converted to it from the ANSI code page if it holds anything else
    HRESULT EnsureUnicodeIni(const wstring& ini)
    {
        static const BYTE Bom[] = { 0xFF, 0xFE };
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
            FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return HRESULT_FROM_WIN32(GetLastError());

        HRESULT hr = S_OK;
        LARGE_INTEGER size = {};
        GetFileSizeEx(h, &size);
        DWORD done = 0;
        if (size.QuadPart == 0)
        {
            if (!WriteFile(h, Bom, sizeof(Bom), &done, nullptr))
                hr = HRESULT_FROM_WIN32(GetLastError());
        }
        else if (size.QuadPart > 1024 * 1024)
            hr = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        else
        {
            string bytes(static_cast<size_t>(size.QuadPart), '\0');
            if (!ReadFile(h, &bytes[0], static_cast<DWORD>(bytes.size()), &done, nullptr))
                hr = HRESULT_FROM_WIN32(GetLastError());
            else if (!(done >= 2 && static_cast<BYTE>(bytes[0]) == 0xFF && static_cast<BYTE>(bytes[1]) == 0xFE))
            {
                // Windows reads a desktop.ini without a byte order mark in the ANSI code page, so that is what it
                // is converted from, unless it starts with the UTF-8 one
                UINT codePage = CP_ACP;
                const char* from = bytes.data();
                int cbFrom = static_cast<int>(done);
                if (done >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0)
                {
                    codePage = CP_UTF8;
                    from += 3;
                    cbFrom -= 3;
                }
                int cch = MultiByteToWideChar(codePage, 0, from, cbFrom, nullptr, 0);
                wstring text(cch, L'\0');
                if (cch > 0)
                    MultiByteToWideChar(codePage, 0, from, cbFrom, &text[0], cch);
                LARGE_INTEGER start = {};
                DWORD cb = static_cast<DWORD>(text.size() * sizeof(WCHAR));
                if (!SetFilePointerEx(h, start, nullptr, FILE_BEGIN) ||
                    !WriteFile(h, Bom, sizeof(Bom), &done, nullptr) ||
                    !WriteFile(h, text.data(), cb, &done, nullptr) ||
                    !SetEndOfFile(h))
                    hr = HRESULT_FROM_WIN32(GetLastError());
            }
        }
        CloseHandle(h);
        return hr;
    }

    // Whether desktop.ini holds nothing but white space, as when FileMeta made it and has removed all it wrote
    bool IsIniEmpty(const wstring& ini)
    {
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        WCHAR buffer[64];
        DWORD done = 0;
        LARGE_INTEGER size = {};
        bool empty = GetFileSizeEx(h, &size) && size.QuadPart <= static_cast<LONGLONG>(sizeof(buffer)) &&
            ReadFile(h, buffer, sizeof(buffer), &done, nullptr);
        CloseHandle(h);
        if (!empty)
            return false;
        // Only a Unicode desktop.ini, which FileMeta writes, is considered, so the byte order mark is skipped
        DWORD count = done / sizeof(WCHAR);
        if (count == 0 || buffer[0] != 0xFEFF)
            return false;
        return all_of(buffer + 1, buffer + count, [](wchar_t c) { return iswspace(c) != 0; });
    }

    bool IsIntegerType(VARTYPE vt)
    {
        switch (vt)
        {
        case VT_I1: case VT_UI1: case VT_I2: case VT_UI2: case VT_I4: case VT_UI4:
        case VT_I8: case VT_UI8: case VT_INT: case VT_UINT:
            return true;
        }
        return false;
    }

    void IniEntry(const Property& prop, WCHAR (&section)[64], wstring& key)
    {
        StringFromGUID2(prop.key.fmtid, section, ARRAYSIZE(section));
        key = L"Prop" + to_wstring(prop.key.pid);
    }

    // The values that desktop.ini holds for the properties to be changed, as text, which is what ApplyEdit works
    // from. They are read from desktop.ini rather than through Windows, because Windows reads a folder's
    // properties only once in each process, and would not see the changes that FileMeta makes.
    HRESULT ReadIniValues(const wstring& ini, const vector<Property>& props, IPropertyStore* store)
    {
        for (const Property& prop : props)
        {
            WCHAR section[64];
            wstring key;
            IniEntry(prop, section, key);
            vector<WCHAR> buffer(1024);
            DWORD cch;
            while ((cch = GetPrivateProfileStringW(section, key.c_str(), L"", buffer.data(), static_cast<DWORD>(buffer.size()),
                ini.c_str())) == buffer.size() - 1 && buffer.size() < 1024 * 1024)
                buffer.resize(buffer.size() * 4);
            wstring text(buffer.data(), cch);

            // Leave out the type, before the comma
            size_t comma = text.find(L',');
            if (comma != wstring::npos && comma > 0 && all_of(text.begin(), text.begin() + comma, [](wchar_t c) { return iswdigit(c) != 0; }))
                text.erase(0, comma + 1);

            vector<wstring> values = prop.multiValued ? SplitValues(text) : vector<wstring>{ Trim(text) };
            if (values.empty() || values[0].empty())
                continue;
            vector<PCWSTR> pointers;
            for (const wstring& value : values)
                pointers.push_back(value.c_str());
            PROPVARIANT value;
            HRESULT hr = prop.multiValued ? InitPropVariantFromStringVector(pointers.data(), static_cast<ULONG>(pointers.size()), &value)
                                          : InitPropVariantFromString(pointers[0], &value);
            if (SUCCEEDED(hr))
            {
                hr = store->SetValue(prop.key, value);
                PropVariantClear(&value);
            }
            if (FAILED(hr))
                return hr;
        }
        return S_OK;
    }

    // The type and value as desktop.ini holds them. Values of a property that holds several are separated by
    // semicolons, and Windows splits them again when it reads them.
    HRESULT IniValue(REFPROPVARIANT value, wstring& text)
    {
        wstring joined;
        if (value.vt & VT_VECTOR)
        {
            PWSTR* elements = nullptr;
            ULONG count = 0;
            HRESULT hr = PropVariantToStringVectorAlloc(value, &elements, &count);
            if (FAILED(hr))
                return hr;
            for (ULONG i = 0; i < count; i++)
            {
                if (i > 0)
                    joined += L';';
                joined += elements[i];
                CoTaskMemFree(elements[i]);
            }
            CoTaskMemFree(elements);
        }
        else
        {
            PWSTR single = nullptr;
            HRESULT hr = PropVariantToStringAlloc(value, &single);
            if (FAILED(hr))
                return hr;
            joined = single;
            CoTaskMemFree(single);
        }

        VARTYPE vt = IsIntegerType(value.vt) ? value.vt : VT_LPWSTR;
        text = to_wstring(vt) + L"," + joined;
        return S_OK;
    }

    HRESULT EditFolder(const wstring& target, const vector<Property>& props, const vector<PropertyEdit>& edits, int& result)
    {
        wstring ini = FolderIniPath(target);
        bool existed = GetFileAttributesW(ini.c_str()) != INVALID_FILE_ATTRIBUTES;
        HRESULT hr = EnsureUnicodeIni(ini);
        if (FAILED(hr))
        {
            ReportError(target, L"cannot write desktop.ini", hr, result);
            return hr;
        }

        // The values as they are, and then as each edit leaves them, so that a later edit of the same property,
        // as in -r=Tags=old -a=Tags=new, starts from the one before
        ComPtr<IPropertyStore> current;
        hr = PSCreateMemoryPropertyStore(IID_PPV_ARGS(&current));
        if (SUCCEEDED(hr))
            hr = ReadIniValues(ini, props, current.Get());
        if (FAILED(hr))
        {
            ReportError(target, L"cannot read desktop.ini", hr, result);
            return hr;
        }

        for (size_t i = 0; i < edits.size(); i++)
        {
            const Property& prop = props[i];
            PROPVARIANT value;
            hr = ApplyEdit(current.Get(), prop, edits[i], &value);
            if (FAILED(hr))
            {
                ReportError(target, L"\"" + edits[i].value + L"\" is not a valid value for " + prop.name, hr, result);
                result = ERROR_INVALID_PARAMETER;
                return hr;
            }

            WCHAR section[64];
            wstring key, text;
            IniEntry(prop, section, key);
            bool remove = value.vt == VT_EMPTY;
            if (!remove)
                hr = IniValue(value, text);
            if (SUCCEEDED(hr))
                hr = current->SetValue(prop.key, value);
            PropVariantClear(&value);
            if (FAILED(hr))
            {
                ReportError(target, L"cannot store " + prop.name + L" in desktop.ini", hr, result);
                return hr;
            }

            // A value that is no longer there is removed from desktop.ini, and its section when it is empty
            if (!WritePrivateProfileStringW(section, key.c_str(), remove ? nullptr : text.c_str(), ini.c_str()))
            {
                hr = HRESULT_FROM_WIN32(GetLastError());
                ReportError(target, L"cannot write desktop.ini", hr, result);
                return hr;
            }
            WCHAR probe[4];
            if (remove && GetPrivateProfileSectionW(section, probe, ARRAYSIZE(probe), ini.c_str()) == 0)
                WritePrivateProfileStringW(section, nullptr, nullptr, ini.c_str());
        }

        // desktop.ini must be hidden and a system file, and Windows reads it only from a folder that is read-only
        // or a system folder, which is what PathMakeSystemFolder makes it. When the last property has been
        // removed and nothing else is left in it, both are undone.
        wstring folder = FileMetaPaths::ToFullPath(target);
        if (IsIniEmpty(ini))
        {
            SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(ini.c_str());
            if (existed)
                PathUnmakeSystemFolderW(folder.c_str());
        }
        else
        {
            SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
            PathMakeSystemFolderW(folder.c_str());
        }
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, folder.c_str(), nullptr);

        // Windows reads only some properties from desktop.ini, Tags, Title, Authors and Rating among them but not
        // Comment or Subject, so say if one that has been given a value does not show
        ComPtr<IPropertyStore> shown;
        if (SUCCEEDED(OpenStore(target, false, shown)))
        {
            for (size_t i = 0; i < props.size(); i++)
            {
                const Property& prop = props[i];
                bool repeated = any_of(props.begin(), props.begin() + i, [&](const Property& p) { return IsEqualPropertyKey(p.key, prop.key); });
                PROPVARIANT wanted, value;
                PropVariantInit(&wanted);
                PropVariantInit(&value);
                if (!repeated && SUCCEEDED(current->GetValue(prop.key, &wanted)) && wanted.vt != VT_EMPTY &&
                    SUCCEEDED(shown->GetValue(prop.key, &value)))
                {
                    if (value.vt == VT_EMPTY)
                        wcerr << target << L": " << prop.name << L" has been written to desktop.ini, but Windows does not show it for folders" << endl;
                    PropVariantClear(&value);
                }
                PropVariantClear(&wanted);
            }
        }
        return S_OK;
    }
}

bool ParsePropertyEdit(PropertyEditKind kind, const wstring& text, PropertyEdit& edit)
{
    edit.kind = kind;
    size_t equals = text.find(L'=');
    edit.hasValue = equals != wstring::npos;
    edit.name = Trim(text.substr(0, equals));
    edit.value = edit.hasValue ? text.substr(equals + 1) : wstring();
    if (edit.name.empty())
        return false;
    // Only Remove can leave out the value, to remove the whole property
    return edit.hasValue || kind == PropertyEditKind::Remove;
}

int ListProperties(const vector<wstring>& targets, bool raw)
{
    int result = 0;
    for (const wstring& target : targets)
    {
        ComPtr<IPropertyStore> store;
        HRESULT hr = OpenStore(target, false, store);
        if (FAILED(hr))
        {
            ReportError(target, L"cannot read its properties", hr, result);
            continue;
        }

        vector<pair<wstring, wstring>> lines;
        DWORD count = 0;
        store->GetCount(&count);
        for (DWORD i = 0; i < count; i++)
        {
            PROPERTYKEY key;
            PROPVARIANT value;
            if (FAILED(store->GetAt(i, &key)) || FAILED(store->GetValue(key, &value)))
                continue;
            if (value.vt != VT_EMPTY)
            {
                Property prop;
                Describe(key, prop);
                wstring text = FormatValue(prop, value, raw);
                if (!text.empty())
                    lines.push_back(make_pair(prop.name, text));
            }
            PropVariantClear(&value);
        }
        sort(lines.begin(), lines.end());

        if (targets.size() > 1)
            wcout << target << L":" << endl;
        for (const auto& line : lines)
            wcout << (targets.size() > 1 ? L"  " : L"") << line.first << L" = " << line.second << endl;
    }
    return result;
}

int GetProperties(const vector<wstring>& targets, const vector<wstring>& names, bool raw)
{
    vector<Property> props;
    if (!ResolveAll(names, props))
        return ERROR_INVALID_PARAMETER;

    int result = 0;
    bool bare = targets.size() == 1 && props.size() == 1;
    for (const wstring& target : targets)
    {
        ComPtr<IPropertyStore> store;
        HRESULT hr = OpenStore(target, false, store);
        if (FAILED(hr))
        {
            ReportError(target, L"cannot read its properties", hr, result);
            continue;
        }

        for (const Property& prop : props)
        {
            PROPVARIANT value;
            hr = store->GetValue(prop.key, &value);
            if (FAILED(hr))
            {
                ReportError(target, L"cannot read " + prop.name, hr, result);
                continue;
            }
            wstring text = value.vt == VT_EMPTY ? wstring() : FormatValue(prop, value, raw);
            PropVariantClear(&value);

            // One value is shown on its own, for scripts; otherwise each line has the file, the property and the
            // value, separated by tabs
            if (bare)
                wcout << text << endl;
            else
                wcout << target << L"\t" << prop.name << L"\t" << text << endl;
        }
    }
    return result;
}

int EditProperties(const vector<wstring>& targets, const vector<PropertyEdit>& edits)
{
    vector<Property> props;
    for (const PropertyEdit& edit : edits)
    {
        Property prop;
        if (FAILED(ResolveProperty(edit.name, prop)))
        {
            wcerr << L"There is no property called " << edit.name << L". Use a name such as System.Keywords, Keywords or Tags." << endl;
            return ERROR_INVALID_PARAMETER;
        }
        if (!prop.multiValued && edit.kind == PropertyEditKind::Add)
        {
            wcerr << prop.name << L" holds only one value, so it cannot be added to: use -s to set it." << endl;
            return ERROR_INVALID_PARAMETER;
        }
        props.push_back(prop);
    }

    int result = 0;
    for (const wstring& target : targets)
    {
        HRESULT hr = IsFolder(target) ? EditFolder(target, props, edits, result) : EditFile(target, props, edits, result);
        if (SUCCEEDED(hr))
            wcout << L"Updated " << target << endl;
    }
    return result;
}
