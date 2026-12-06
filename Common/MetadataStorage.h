// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Opening the NTFS property sets in which FileMeta keeps a file's metadata, shared by the property handler, the
// context menu handler and the command line.
//
// Each property set is an alternate data stream of the file. StgOpenStorageEx(STGFMT_FILE) gives access to them
// all through IPropertySetStorage, and PSCreatePropertyStoreFromPropertySetStorage turns that into the
// IPropertyStore that the rest of FileMeta uses.

#pragma once

#include <windows.h>
#include <objbase.h>
#include <propsys.h>
#include <string>
#include <vector>
#include "FileMetaSettings.h"

namespace FileMetaStorage
{
    // Opens the file's property sets. Another program reading or writing the metadata holds it only for a moment,
    // so a sharing or lock violation is retried a few times before giving up.
    inline HRESULT OpenPropertySetStorage(const std::wstring& path, bool readWrite, IPropertySetStorage** ppStorage)
    {
        *ppStorage = nullptr;
        std::wstring storagePath = FileMetaPaths::ToStoragePath(path);

        // Readers share the metadata with each other; a writer needs it to itself
        DWORD grfMode = readWrite ? (STGM_READWRITE | STGM_SHARE_EXCLUSIVE) : (STGM_READ | STGM_SHARE_DENY_WRITE);

        for (int attempt = 1; ; attempt++)
        {
            HRESULT hr = StgOpenStorageEx(storagePath.c_str(), grfMode, STGFMT_FILE, 0, nullptr, nullptr,
                IID_IPropertySetStorage, reinterpret_cast<void**>(ppStorage));
            if ((hr != STG_E_SHAREVIOLATION && hr != STG_E_LOCKVIOLATION) || attempt == 5)
                return hr;
            Sleep(20 * attempt);
        }
    }

    // Gives the property sets the IPropertyStore interface
    inline HRESULT CreateStore(IPropertySetStorage* pStorage, bool readWrite, IPropertyStore** ppStore)
    {
        // To make IPropertyStore work for writing, it is necessary to use STGM_READWRITE, which the documentation
        // says will not work. The recommended STGM_READ fails with E_ACCESSDENIED on SetValue and Commit.
        return PSCreatePropertyStoreFromPropertySetStorage(pStorage, readWrite ? STGM_READWRITE : STGM_READ,
            IID_IPropertyStore, reinterpret_cast<void**>(ppStore));
    }

    inline HRESULT OpenStore(const std::wstring& path, bool readWrite, IPropertyStore** ppStore)
    {
        *ppStore = nullptr;
        IPropertySetStorage* pStorage = nullptr;
        HRESULT hr = OpenPropertySetStorage(path, readWrite, &pStorage);
        if (SUCCEEDED(hr))
        {
            hr = CreateStore(pStorage, readWrite, ppStore);
            pStorage->Release();
        }
        return hr;
    }

    // True if the error from opening a property set means that its stream is damaged
    inline bool IsDamaged(HRESULT hr)
    {
        return hr == STG_E_INVALIDHEADER || hr == STG_E_DOCFILECORRUPT || hr == STG_E_OLDFORMAT;
    }

    // Deletes the property sets that cannot be opened because their streams are damaged, which happens when a
    // program or a copy truncates or overwrites one. A damaged set shows no values, and while it is there any value
    // that belongs in it cannot be written either: for example the Title of a file whose SummaryInformation set is
    // damaged fails with 0x800300FB, "not a valid compound file" (upstream issue #93). Nothing can read a damaged
    // set, so deleting it loses nothing. The storage must be open for writing.
    // Returns S_OK if a set was deleted, S_FALSE if none was damaged, or an error.
    inline HRESULT DeleteDamagedSets(IPropertySetStorage* pStorage, std::vector<FMTID>* pDeleted = nullptr)
    {
        IEnumSTATPROPSETSTG* pEnum = nullptr;
        HRESULT hr = pStorage->Enum(&pEnum);
        if (FAILED(hr))
            return hr;

        std::vector<FMTID> damaged;
        STATPROPSETSTG stat;
        while (pEnum->Next(1, &stat, nullptr) == S_OK)
        {
            IPropertyStorage* pSet = nullptr;
            HRESULT hrOpen = pStorage->Open(stat.fmtid, STGM_READ | STGM_SHARE_EXCLUSIVE, &pSet);
            if (pSet)
                pSet->Release();
            if (IsDamaged(hrOpen))
                damaged.push_back(stat.fmtid);
        }
        pEnum->Release();

        for (const FMTID& fmtid : damaged)
        {
            hr = pStorage->Delete(fmtid);
            if (FAILED(hr))
                return hr;
            if (pDeleted)
                pDeleted->push_back(fmtid);
        }
        return damaged.empty() ? S_FALSE : S_OK;
    }

    // Returns S_OK if the file has any FileMeta metadata, including property sets that are empty or damaged and
    // so would be removed by deleting the metadata, S_FALSE if it has none, or an error
    inline HRESULT HasMetadata(const std::wstring& path)
    {
        IPropertySetStorage* pStorage = nullptr;
        HRESULT hr = OpenPropertySetStorage(path, false, &pStorage);
        if (FAILED(hr))
            return hr;

        IEnumSTATPROPSETSTG* pEnum = nullptr;
        hr = pStorage->Enum(&pEnum);
        if (SUCCEEDED(hr))
        {
            STATPROPSETSTG stat;
            hr = pEnum->Next(1, &stat, nullptr);
            if (SUCCEEDED(hr))
                hr = (hr == S_OK) ? S_OK : S_FALSE;
            pEnum->Release();
        }
        pStorage->Release();
        return hr;
    }
}
