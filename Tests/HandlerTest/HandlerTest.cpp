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
#include <wincodec.h>
#include "..\..\PropertyHandler\dll.h"
#include "..\..\PropertyHandler\ChainedHandler.h"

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

static HRESULT CreateHost(REFIID riid, void** ppv)
{
    typedef HRESULT(STDAPICALLTYPE* PFN_GETCLASSOBJECT)(REFCLSID, REFIID, void**);
    auto pfn = reinterpret_cast<PFN_GETCLASSOBJECT>(GetProcAddress(g_dll, "DllGetClassObject"));
    if (!pfn)
        return HRESULT_FROM_WIN32(GetLastError());
    ComPtr<IClassFactory> factory;
    HRESULT hr = pfn(__uuidof(CChainedHandlerHost), IID_PPV_ARGS(&factory));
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

static void TestDamagedPropertySet()
{
    // Category is kept in the DocumentSummaryInformation property set, Title in SummaryInformation
    std::wstring file = g_work + L"\\damaged.sav";
    CreateTestFile(file);
    WriteString(file, PKEY_Category, L"Kept");
    WriteString(file, PKEY_Title, L"Lost");

    // Overwrite the SummaryInformation stream with junk, as in upstream issue #93
    HANDLE h = CreateFileW((file + L":\x0005SummaryInformation").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, L"could not open the SummaryInformation stream (%lu)", GetLastError());
    BYTE junk[64];
    for (int i = 0; i < 64; i++)
        junk[i] = static_cast<BYTE>(i + 1);
    DWORD written;
    WriteFile(h, junk, sizeof(junk), &written, nullptr);
    CloseHandle(h);

    // The undamaged set can still be read, and the damaged one is replaced when a value is written to it
    CHECK(ReadString(file, PKEY_Category) == L"Kept", L"could not read the undamaged property set");
    CHECK(ReadString(file, PKEY_Title).empty(), L"read a value from the damaged property set");
    WriteString(file, PKEY_Title, L"New title");
    CHECK(ReadString(file, PKEY_Title) == L"New title", L"title not written");
    CHECK(ReadString(file, PKEY_Category) == L"Kept", L"undamaged property set lost");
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

static void TestHostInProcess()
{
    // The host that runs chained handlers in a surrogate process refuses anything but reading
    ComPtr<IPropertyStore> host;
    CHECK_HR(CreateHost(IID_PPV_ARGS(&host)));
    DWORD count = 99;
    CHECK(FAILED(host->GetCount(&count)) && count == 0, L"uninitialised host returned a count");

    std::wstring file = g_work + L"\\no chained handler.txt";
    CreateTestFile(file);
    ComPtr<IInitializeWithFile> init;
    CHECK_HR(host.As(&init));
    HRESULT hr = init->Initialize(file.c_str(), STGM_READWRITE);
    CHECK(hr == STG_E_ACCESSDENIED, L"host accepted read-write mode (0x%08X)", hr);
    hr = init->Initialize(file.c_str(), STGM_READ);
    CHECK(hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND), L"host without a chained handler returned 0x%08X", hr);

    PROPVARIANT pv;
    InitPropVariantFromString(L"x", &pv);
    hr = host->SetValue(PKEY_Comment, pv);
    PropVariantClear(&pv);
    CHECK(hr == STG_E_ACCESSDENIED, L"host SetValue returned 0x%08X", hr);
    hr = host->Commit();
    CHECK(hr == STG_E_ACCESSDENIED, L"host Commit returned 0x%08X", hr);
}

// ---- Tests that need FileMeta registered, and a Chained value for .jpg, as set up by the CI workflow ----

static void CreateJpeg(const std::wstring& path, UINT width, UINT height)
{
    ComPtr<IWICImagingFactory> factory;
    CHECK_HR(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream;
    CHECK_HR(factory->CreateStream(&stream));
    CHECK_HR(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    CHECK_HR(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder));
    CHECK_HR(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    CHECK_HR(encoder->CreateNewFrame(&frame, nullptr));
    CHECK_HR(frame->Initialize(nullptr));
    CHECK_HR(frame->SetSize(width, height));
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    CHECK_HR(frame->SetPixelFormat(&format));
    std::vector<BYTE> pixels(width * height * 3, 0x80);
    CHECK_HR(frame->WritePixels(height, width * 3, static_cast<UINT>(pixels.size()), pixels.data()));
    CHECK_HR(frame->Commit());
    CHECK_HR(encoder->Commit());
}

static void SetIsolation(DWORD value)
{
    CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"ChainedHandlerIsolation", REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS,
        L"could not set ChainedHandlerIsolation");
}

static void ClearIsolation()
{
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"ChainedHandlerIsolation");
}

static void CheckChainedJpeg(const std::wstring& file)
{
    // The width comes from the chained (Windows) handler, and the comment from FileMeta
    ComPtr<IPropertyStore> store;
    CHECK_HR(OpenHandler(file, ReadMode, store));
    PROPVARIANT pv;
    CHECK_HR(store->GetValue(PKEY_Image_HorizontalSize, &pv));
    UINT width = 0;
    PropVariantToUInt32(pv, &width);
    PropVariantClear(&pv);
    CHECK(width == 64, L"width from the chained handler was %u", width);
    CHECK_HR(store->GetValue(PKEY_Comment, &pv));
    CHECK(pv.vt == VT_LPWSTR && wcscmp(pv.pwszVal, L"Chained") == 0, L"FileMeta comment missing");
    PropVariantClear(&pv);
    DWORD count = 0;
    CHECK_HR(store->GetCount(&count));
    CHECK(count > 2, L"only %lu properties listed", count);
}

static void TestChainedInProcess()
{
    std::wstring file = g_work + L"\\chained.jpg";
    CreateJpeg(file, 64, 48);
    WriteString(file, PKEY_Comment, L"Chained");
    SetIsolation(0);
    try { CheckChainedJpeg(file); } catch (...) { ClearIsolation(); throw; }
    ClearIsolation();
}

static void TestChainedOutOfProcess()
{
    std::wstring file = g_work + L"\\chained.jpg";
    CreateJpeg(file, 64, 48);
    WriteString(file, PKEY_Comment, L"Chained");

    // The host can be started in a surrogate process and loads the chained handler there
    ComPtr<IPropertyStore> host;
    CHECK_HR(CoCreateInstance(__uuidof(CChainedHandlerHost), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&host)));
    ComPtr<IInitializeWithFile> init;
    CHECK_HR(host.As(&init));
    CHECK_HR(init->Initialize(file.c_str(), STGM_READ));
    PROPVARIANT pv;
    CHECK_HR(host->GetValue(PKEY_Image_HorizontalSize, &pv));
    PropVariantClear(&pv);
    host.Reset();

    // With isolation forced, the handler can only get the width through the host
    SetIsolation(2);
    try { CheckChainedJpeg(file); } catch (...) { ClearIsolation(); throw; }
    ClearIsolation();

    // And the default setting works too
    CheckChainedJpeg(file);
}

static void TestChainedToItself()
{
    // A Chained value that points back at FileMeta must not make it recurse
    std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PropertySystem\\PropertyHandlers\\.fmloop";
    WCHAR clsid[40];
    StringFromGUID2(__uuidof(CPropertyHandler), clsid, ARRAYSIZE(clsid));
    CHECK(RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"Chained", REG_SZ, clsid, (DWORD)((wcslen(clsid) + 1) * sizeof(WCHAR))) == ERROR_SUCCESS,
        L"could not write test registry key");
    std::wstring file = g_work + L"\\loop.fmloop";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Loop");
    std::wstring value;
    try { value = ReadString(file, PKEY_Comment); } catch (...) { RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str()); throw; }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str());
    CHECK(value == L"Loop", L"comment not read");
}

static FILETIME GetLastWrite(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    CHECK(GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data), L"could not read file times");
    return data.ftLastWriteTime;
}

static void TestPreserveDateModified()
{
    std::wstring file = g_work + L"\\dated.txt";
    CreateTestFile(file);

    // Back-date the file to 1 January 2001
    SYSTEMTIME st = { 2001, 1, 1, 1, 12, 0, 0, 0 };
    FILETIME old;
    SystemTimeToFileTime(&st, &old);
    HANDLE h = CreateFileW(file.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE, L"could not open file");
    SetFileTime(h, nullptr, nullptr, &old);
    CloseHandle(h);

    DWORD one = 1;
    CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"PreserveDateModified", REG_DWORD, &one, sizeof(one)) == ERROR_SUCCESS,
        L"could not set PreserveDateModified");
    try
    {
        WriteString(file, PKEY_Comment, L"Kept date");
    }
    catch (...)
    {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"PreserveDateModified");
        throw;
    }
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"PreserveDateModified");
    FILETIME after = GetLastWrite(file);
    CHECK(CompareFileTime(&after, &old) == 0, L"Date Modified changed although PreserveDateModified was set");
    CHECK(ReadString(file, PKEY_Comment) == L"Kept date", L"comment not written");

    // Without the setting, writing metadata updates Date Modified as before
    WriteString(file, PKEY_Comment, L"New date");
    after = GetLastWrite(file);
    CHECK(CompareFileTime(&after, &old) > 0, L"Date Modified not updated without PreserveDateModified");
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
    Run(L"Damaged property set", TestDamagedPropertySet);
    Run(L"Uninitialised handler", TestUninitialised);
    Run(L"Concurrent readers", TestConcurrentReaders);
    Run(L"Reader does not block writer", TestReaderHoldingFileDoesNotBlockWriter);
    Run(L"Chained handler host, in-process", TestHostInProcess);

    if (registered)
    {
        Run(L"Chained handler in-process", TestChainedInProcess);
        Run(L"Chained handler in a surrogate process", TestChainedOutOfProcess);
        Run(L"Chained to itself", TestChainedToItself);
        Run(L"Preserve Date Modified", TestPreserveDateModified);
    }

    wprintf(L"\n%d of %d tests failed\n", g_failures, g_tests);
    CoUninitialize();
    return g_failures;
}
