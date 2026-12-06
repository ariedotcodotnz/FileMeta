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
        if (IsFolder(target))
        {
            wcerr << target << L": the properties of folders cannot be changed" << endl;
            result = ERROR_NOT_SUPPORTED;
            continue;
        }
        if (SUCCEEDED(EditFile(target, props, edits, result)))
            wcout << L"Updated " << target << endl;
    }
    return result;
}
