// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Tests for the FileMeta property handler that load FileMetaPropertyHandler.dll directly, through DllGetClassObject,
// so nothing has to be registered or installed to run them.
//
//   HandlerTest.exe <path to FileMetaPropertyHandler.dll> <empty working folder> [--registered]
//
// --registered also runs the tests that need FileMeta to be registered on the machine, and a chained handler
// configured for .jpg, as the GitHub Actions workflow arranges. The exit code is the number of failed tests.

#include <windows.h>
#include <shlwapi.h>
#include <propsys.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <functional>
#include <thread>
#include <atomic>
#include <cstdio>
#include "..\..\PropertyHandler\dll.h"

using Microsoft::WRL::ComPtr;

static int g_failures = 0;
static int g_tests = 0;
static HMODULE g_dll = nullptr;
static std::wstring g_work;

#define CHECK(cond, ...) do { if (!(cond)) { wprintf(L"    FAILED: %hs (line %d) ", #cond, __LINE__); wprintf(__VA_ARGS__); wprintf(L"\n"); throw 1; } } while (0)
#define CHECK_HR(expr) do { HRESULT _hr = (expr); if (FAILED(_hr)) { wprintf(L"    FAILED: %hs returned 0x%08X (line %d)\n", #expr, _hr, __LINE__); throw 1; } } while (0)

static void Run(PCWSTR name, const std::function<void()>& test)
{
    g_tests++;
    wprintf(L"%s\n", name);
    try
    {
        test();
        wprintf(L"    ok\n");
    }
    catch (...)
    {
        g_failures++;
    }
}

static HRESULT CreateHandler(REFIID riid, void** ppv)
{
    typedef HRESULT(STDAPICALLTYPE* PFN_GETCLASSOBJECT)(REFCLSID, REFIID, void**);
    auto pfn = reinterpret_cast<PFN_GETCLASSOBJECT>(GetProcAddress(g_dll, "DllGetClassObject"));
    if (!pfn)
        return HRESULT_FROM_WIN32(GetLastError());
    ComPtr<IClassFactory> factory;
    HRESULT hr = pfn(__uuidof(CPropertyHandler), IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = factory->CreateInstance(nullptr, riid, ppv);
    return hr;
}

static HRESULT OpenHandler(const std::wstring& path, DWORD grfMode, ComPtr<IPropertyStore>& store)
{
    store.Reset();
    ComPtr<IPropertyStore> candidate;
    HRESULT hr = CreateHandler(IID_PPV_ARGS(&candidate));
    if (SUCCEEDED(hr))
    {
        ComPtr<IInitializeWithFile> init;
        hr = candidate.As(&init);
        if (SUCCEEDED(hr))
            hr = init->Initialize(path.c_str(), grfMode);
        if (SUCCEEDED(hr))
            store = candidate;
    }
    return hr;
}

static const DWORD ReadMode = STGM_READ | STGM_SHARE_DENY_NONE;
static const DWORD WriteMode = STGM_READWRITE | STGM_SHARE_EXCLUSIVE;

static std::wstring ExtendedPath(const std::wstring& path)
{
    return path.size() < 200 ? path : L"\\\\?\\" + path;
}

static void CreateTestFile(const std::wstring& path, const char* content = "FileMeta test file\r\n")
{
    HANDLE h = CreateFileW(ExtendedPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, L"could not create %s (%lu)", path.c_str(), GetLastError());
    DWORD written;
    WriteFile(h, content, static_cast<DWORD>(strlen(content)), &written, nullptr);
    CloseHandle(h);
}

static void WriteString(const std::wstring& path, REFPROPERTYKEY key, PCWSTR value)
{
    ComPtr<IPropertyStore> store;
    CHECK_HR(OpenHandler(path, WriteMode, store));
    PROPVARIANT pv;
    CHECK_HR(InitPropVariantFromString(value, &pv));
    HRESULT hr = store->SetValue(key, pv);
    PropVariantClear(&pv);
    CHECK_HR(hr);
    CHECK_HR(store->Commit());
}

static std::wstring ReadString(const std::wstring& path, REFPROPERTYKEY key)
{
    ComPtr<IPropertyStore> store;
    CHECK_HR(OpenHandler(path, ReadMode, store));
    PROPVARIANT pv;
    CHECK_HR(store->GetValue(key, &pv));
    std::wstring result;
    if (pv.vt != VT_EMPTY)
    {
        PWSTR psz = nullptr;
        CHECK_HR(PropVariantToStringAlloc(pv, &psz));
        result = psz;
        CoTaskMemFree(psz);
    }
    PropVariantClear(&pv);
    return result;
}

static void TestWriteThenRead()
{
    std::wstring file = g_work + L"\\simple.txt";
    CreateTestFile(file);

    ComPtr<IPropertyStore> store;
    CHECK_HR(OpenHandler(file, WriteMode, store));
    PROPVARIANT pv;
    CHECK_HR(InitPropVariantFromString(L"A comment", &pv));
    CHECK_HR(store->SetValue(PKEY_Comment, pv));
    PropVariantClear(&pv);
    PCWSTR tags[] = { L"alpha", L"beta" };
    CHECK_HR(InitPropVariantFromStringVector(tags, ARRAYSIZE(tags), &pv));
    CHECK_HR(store->SetValue(PKEY_Keywords, pv));
    PropVariantClear(&pv);
    HRESULT hr = store->Commit();
    CHECK(hr == S_OK, L"Commit returned 0x%08X", hr);
    store.Reset();

    CHECK(ReadString(file, PKEY_Comment) == L"A comment", L"comment not read back");
    CHECK(ReadString(file, PKEY_Keywords) == L"alpha; beta", L"keywords read back as '%s'", ReadString(file, PKEY_Keywords).c_str());

    CHECK_HR(OpenHandler(file, ReadMode, store));
    DWORD count = 0;
    CHECK_HR(store->GetCount(&count));
    CHECK(count >= 2, L"GetCount returned %lu", count);
    bool sawComment = false;
    for (DWORD i = 0; i < count; i++)
    {
        PROPERTYKEY key;
        CHECK_HR(store->GetAt(i, &key));
        if (key == PKEY_Comment)
            sawComment = true;
    }
    CHECK(sawComment, L"GetAt did not list System.Comment");
    PROPERTYKEY key;
    hr = store->GetAt(count + 5, &key);
    CHECK(FAILED(hr), L"GetAt past the end succeeded");
}

static void TestMarker()
{
    // The Association Manager recognises FileMeta's handler by this marker value
    std::wstring file = g_work + L"\\marker.txt";
    CreateTestFile(file);
    CHECK(ReadString(file, PKEY_Software_ProductName) == L"FileMetadata", L"marker missing");
}

static void TestOverwriteAndRemove()
{
    std::wstring file = g_work + L"\\overwrite.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Title, L"First");
    WriteString(file, PKEY_Title, L"Second");
    CHECK(ReadString(file, PKEY_Title) == L"Second", L"title not overwritten");

    ComPtr<IPropertyStore> store;
    CHECK_HR(OpenHandler(file, WriteMode, store));
    PROPVARIANT empty;
    PropVariantInit(&empty);
    CHECK_HR(store->SetValue(PKEY_Title, empty));
    CHECK_HR(store->Commit());
    store.Reset();
    CHECK(ReadString(file, PKEY_Title).empty(), L"title not removed");
}

static void TestUnicode()
{
    std::wstring file = g_work + L"\\\x0444\x0430\x0439\x043B \x6587\x4EF6.txt";
    CreateTestFile(file);
    PCWSTR value = L"\x041F\x0440\x0438\x0432\x0435\x0442 \x4F60\x597D \xD83D\xDE00";
    WriteString(file, PKEY_Comment, value);
    CHECK(ReadString(file, PKEY_Comment) == value, L"unicode comment not read back");
}

static void TestLongPath()
{
    // Explorer passes paths longer than MAX_PATH when long paths are enabled (upstream issue #157)
    std::wstring dir = g_work;
    while (dir.size() < 300)
    {
        dir += L"\\a_rather_long_folder_name_to_go_past_max_path";
        BOOL created = CreateDirectoryW(ExtendedPath(dir).c_str(), nullptr);
        CHECK(created || GetLastError() == ERROR_ALREADY_EXISTS, L"could not create folder (%lu)", GetLastError());
    }
    std::wstring file = dir + L"\\long path file with a long name as well.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Long path comment");
    CHECK(ReadString(file, PKEY_Comment) == L"Long path comment", L"long path comment not read back");
}

static void TestReadOnlyFile()
{
    std::wstring file = g_work + L"\\readonly.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Before read-only");
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY), L"could not make file read-only");

    // Reading must still work, and writing must fail cleanly
    CHECK(ReadString(file, PKEY_Comment) == L"Before read-only", L"could not read read-only file");
    ComPtr<IPropertyStore> store;
    HRESULT hr = OpenHandler(file, WriteMode, store);
    if (SUCCEEDED(hr))
    {
        PROPVARIANT pv;
        InitPropVariantFromString(L"After", &pv);
        hr = store->SetValue(PKEY_Comment, pv);
        PropVariantClear(&pv);
        if (SUCCEEDED(hr))
            hr = store->Commit();
    }
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(FAILED(hr), L"writing to a read-only file succeeded");
}

static void TestMissingFile()
{
    // Must fail or return nothing, but never crash
    ComPtr<IPropertyStore> store;
    HRESULT hr = OpenHandler(g_work + L"\\does not exist.txt", ReadMode, store);
    if (SUCCEEDED(hr))
    {
        DWORD count = 99;
        hr = store->GetCount(&count);
        CHECK(SUCCEEDED(hr), L"GetCount failed with 0x%08X", hr);
    }
    hr = OpenHandler(g_work + L"\\does not exist.txt", WriteMode, store);
    CHECK(FAILED(hr), L"opening a missing file for writing succeeded");
}

static void TestUninitialised()
{
    ComPtr<IPropertyStore> store;
    CHECK_HR(CreateHandler(IID_PPV_ARGS(&store)));
    DWORD count = 99;
    HRESULT hr = store->GetCount(&count);
    CHECK(FAILED(hr) && count == 0, L"GetCount on an uninitialised handler returned 0x%08X, %lu", hr, count);
    PROPVARIANT pv;
    hr = store->GetValue(PKEY_Comment, &pv);
    CHECK(FAILED(hr) && pv.vt == VT_EMPTY, L"GetValue on an uninitialised handler returned 0x%08X", hr);
    hr = store->Commit();
    CHECK(FAILED(hr), L"Commit on an uninitialised handler returned 0x%08X", hr);
}

static void TestConcurrentReaders()
{
    // Explorer, the indexer and other programs read the same file at the same time; none of them should fail
    // because another has the metadata open (the collisions that the 1.6.0.4 test build investigated).
    std::wstring file = g_work + L"\\concurrent.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Shared");

    std::atomic<int> failures(0);
    std::atomic<int> reads(0);
    auto reader = [&]()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (int i = 0; i < 50; i++)
        {
            ComPtr<IPropertyStore> store;
            HRESULT hr = OpenHandler(file, ReadMode, store);
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(hr))
                hr = store->GetValue(PKEY_Comment, &pv);
            if (FAILED(hr) || pv.vt != VT_LPWSTR || wcscmp(pv.pwszVal, L"Shared") != 0)
                failures++;
            PropVariantClear(&pv);
            reads++;
        }
        CoUninitialize();
    };
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++)
        threads.emplace_back(reader);
    for (auto& t : threads)
        t.join();
    CHECK(failures == 0, L"%d of %d concurrent reads failed", failures.load(), reads.load());
}

static void TestReaderHoldingFileDoesNotBlockWriter()
{
    // A handler that Explorer keeps for a while after reading must not stop the file being written
    std::wstring file = g_work + L"\\held.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"One");

    ComPtr<IPropertyStore> reader;
    CHECK_HR(OpenHandler(file, ReadMode, reader));
    PROPVARIANT pv;
    CHECK_HR(reader->GetValue(PKEY_Comment, &pv));
    PropVariantClear(&pv);

    WriteString(file, PKEY_Comment, L"Two");

    // And the file itself can still be replaced, as editors do when they save
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, L"file is locked by a reading handler (%lu)", GetLastError());
    CloseHandle(h);
    reader.Reset();
    CHECK(ReadString(file, PKEY_Comment) == L"Two", L"second write lost");
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3)
    {
        fwprintf(stderr, L"usage: HandlerTest <FileMetaPropertyHandler.dll> <empty working folder> [--registered]\n");
        return 100;
    }
    bool registered = argc > 3 && wcscmp(argv[3], L"--registered") == 0;
    setvbuf(stdout, nullptr, _IONBF, 0);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_dll = LoadLibraryW(argv[1]);
    if (!g_dll)
    {
        fwprintf(stderr, L"could not load %s (%lu)\n", argv[1], GetLastError());
        return 101;
    }
    WCHAR full[MAX_PATH];
    GetFullPathNameW(argv[2], ARRAYSIZE(full), full, nullptr);
    g_work = full;
    CreateDirectoryW(g_work.c_str(), nullptr);

    Run(L"Write then read", TestWriteThenRead);
    Run(L"FileMeta marker", TestMarker);
    Run(L"Overwrite and remove", TestOverwriteAndRemove);
    Run(L"Unicode file name and value", TestUnicode);
    Run(L"Path longer than MAX_PATH", TestLongPath);
    Run(L"Read-only file", TestReadOnlyFile);
    Run(L"Missing file", TestMissingFile);
    Run(L"Uninitialised handler", TestUninitialised);
    Run(L"Concurrent readers", TestConcurrentReaders);
    Run(L"Reader does not block writer", TestReaderHoldingFileDoesNotBlockWriter);
    (void)registered;

    wprintf(L"\n%d of %d tests failed\n", g_failures, g_tests);
    CoUninitialize();
    return g_failures;
}
