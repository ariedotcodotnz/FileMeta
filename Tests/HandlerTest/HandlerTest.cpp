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

// Explorer passes paths longer than MAX_PATH when long paths are enabled (upstream issue #157)
static std::wstring MakeLongFolder()
{
    std::wstring dir = g_work;
    while (dir.size() < 300)
    {
        dir += L"\\a_rather_long_folder_name_to_go_past_max_path";
        BOOL created = CreateDirectoryW(ExtendedPath(dir).c_str(), nullptr);
        CHECK(created || GetLastError() == ERROR_ALREADY_EXISTS, L"could not create folder (%lu)", GetLastError());
    }
    return dir;
}

// The NTFS property sets of a file whose path is MAX_PATH or longer can only be opened through its short (8.3)
// path. A volume can have short names turned off, and then FileMeta can only fail cleanly.
static bool HasShortPath(const std::wstring& path)
{
    std::wstring extended = ExtendedPath(path);
    std::vector<WCHAR> buffer(extended.size() + 1);
    DWORD cch = GetShortPathNameW(extended.c_str(), buffer.data(), static_cast<DWORD>(buffer.size()));
    if (cch == 0 || cch >= buffer.size())
        return false;
    std::wstring shortPath(buffer.data(), cch);
    if (shortPath.compare(0, 4, L"\\\\?\\") == 0)
        shortPath = shortPath.substr(4);
    return shortPath.size() < MAX_PATH;
}

static void TestLongPath()
{
    std::wstring dir = MakeLongFolder();
    std::wstring file = dir + L"\\long path file with a long name as well.txt";
    CreateTestFile(file);
    if (!HasShortPath(file))
    {
        // Writing must fail without crashing, and reading must give nothing
        wprintf(L"    (no short names on this volume, so only checking for a clean failure)\n");
        ComPtr<IPropertyStore> store;
        CHECK(FAILED(OpenHandler(file, WriteMode, store)), L"opened a long path with no short name for writing");
        CHECK(ReadString(file, PKEY_Comment).empty(), L"read a comment that was never written");
        return;
    }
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

// ---------------------------------------------------------------------------------------------------------------
// The context menu handler, loaded from FileMetaContextMenuHandler.dll in the same way

static HMODULE g_menuDll = nullptr;

// Hands the context menu handler a list of files, as Explorer does, or a data object with no files in it
class CFileDataObject : public IDataObject
{
public:
    CFileDataObject(const std::vector<std::wstring>& files, bool hasFiles) : _ref(1), _files(files), _hasFiles(hasFiles) {}

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IDataObject)
        {
            *ppv = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&_ref); }
    IFACEMETHODIMP_(ULONG) Release() { long ref = InterlockedDecrement(&_ref); if (ref == 0) delete this; return ref; }

    IFACEMETHODIMP GetData(FORMATETC* pfe, STGMEDIUM* pstm)
    {
        if (!_hasFiles || pfe->cfFormat != CF_HDROP || (pfe->tymed & TYMED_HGLOBAL) == 0)
            return DV_E_FORMATETC;
        size_t cch = 1;
        for (const auto& file : _files)
            cch += file.size() + 1;
        HGLOBAL h = GlobalAlloc(GHND, sizeof(DROPFILES) + cch * sizeof(WCHAR));
        if (h == nullptr)
            return E_OUTOFMEMORY;
        DROPFILES* df = static_cast<DROPFILES*>(GlobalLock(h));
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        WCHAR* p = reinterpret_cast<WCHAR*>(df + 1);
        for (const auto& file : _files)
        {
            memcpy(p, file.c_str(), (file.size() + 1) * sizeof(WCHAR));
            p += file.size() + 1;
        }
        *p = L'\0';
        GlobalUnlock(h);
        pstm->tymed = TYMED_HGLOBAL;
        pstm->hGlobal = h;
        pstm->pUnkForRelease = nullptr;
        return S_OK;
    }
    IFACEMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) { return E_NOTIMPL; }
    IFACEMETHODIMP QueryGetData(FORMATETC* pfe) { return (_hasFiles && pfe->cfFormat == CF_HDROP) ? S_OK : DV_E_FORMATETC; }
    IFACEMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* pOut) { pOut->ptd = nullptr; return E_NOTIMPL; }
    IFACEMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) { return E_NOTIMPL; }
    IFACEMETHODIMP EnumFormatEtc(DWORD, IEnumFORMATETC**) { return E_NOTIMPL; }
    IFACEMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) { return OLE_E_ADVISENOTSUPPORTED; }
    IFACEMETHODIMP DUnadvise(DWORD) { return OLE_E_ADVISENOTSUPPORTED; }
    IFACEMETHODIMP EnumDAdvise(IEnumSTATDATA**) { return OLE_E_ADVISENOTSUPPORTED; }

private:
    long _ref;
    std::vector<std::wstring> _files;
    bool _hasFiles;
};

// The CLSIDs in ContextMenuHandler\dll.h
#ifdef _WIN64
static const WCHAR* MenuClsid = L"{28D14D00-2D80-4956-9657-9D50C8BB47A5}";
static const WCHAR* ExportMenuClsid = L"{DE4C4CAF-C564-4EEA-9FF7-C46FB8023818}";
#else
static const WCHAR* MenuClsid = L"{DA38301B-BE91-4397-B2C8-E27A0BD80CC5}";
static const WCHAR* ExportMenuClsid = L"{5A677F18-527D-42B3-BAA0-9785D3A8256F}";
#endif

static HRESULT CreateMenuHandler(bool exportOnly, ComPtr<IShellExtInit>& init)
{
    typedef HRESULT(STDAPICALLTYPE* PFN_GETCLASSOBJECT)(REFCLSID, REFIID, void**);
    auto pfn = reinterpret_cast<PFN_GETCLASSOBJECT>(GetProcAddress(g_menuDll, "DllGetClassObject"));
    if (!pfn)
        return HRESULT_FROM_WIN32(GetLastError());
    CLSID clsid;
    HRESULT hr = CLSIDFromString(exportOnly ? ExportMenuClsid : MenuClsid, &clsid);
    ComPtr<IClassFactory> factory;
    if (SUCCEEDED(hr))
        hr = pfn(clsid, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = factory->CreateInstance(nullptr, IID_PPV_ARGS(&init));
    return hr;
}

static HRESULT InitializeMenu(IShellExtInit* init, const std::vector<std::wstring>& files, bool hasFiles = true)
{
    ComPtr<IDataObject> data;
    data.Attach(new CFileDataObject(files, hasFiles));
    return init->Initialize(nullptr, data.Get(), nullptr);
}

static ComPtr<IContextMenu> OpenMenu(const std::vector<std::wstring>& files, bool exportOnly = false)
{
    ComPtr<IShellExtInit> init;
    CHECK_HR(CreateMenuHandler(exportOnly, init));
    CHECK_HR(InitializeMenu(init.Get(), files));
    ComPtr<IContextMenu> menu;
    CHECK_HR(init.As(&menu));
    return menu;
}

struct MenuItem
{
    std::wstring text;
    UINT id;
    bool grayed;
};

static const UINT FirstCommand = 100;

// Asks the handler for its items, and returns the text of the Metadata submenu and its items
static std::vector<MenuItem> QueryMenu(IContextMenu* menu, std::wstring& submenuText, HRESULT& hr)
{
    std::vector<MenuItem> items;
    submenuText.clear();
    HMENU hMenu = CreatePopupMenu();
    hr = menu->QueryContextMenu(hMenu, 0, FirstCommand, FirstCommand + 100, CMF_NORMAL);
    if (GetMenuItemCount(hMenu) > 0)
    {
        WCHAR buffer[4096];
        MENUITEMINFOW mii = { sizeof(mii) };
        mii.fMask = MIIM_SUBMENU | MIIM_STRING;
        mii.dwTypeData = buffer;
        mii.cch = ARRAYSIZE(buffer);
        if (GetMenuItemInfoW(hMenu, 0, TRUE, &mii))
        {
            submenuText = buffer;
            for (int i = 0; mii.hSubMenu != nullptr && i < GetMenuItemCount(mii.hSubMenu); i++)
            {
                MENUITEMINFOW item = { sizeof(item) };
                item.fMask = MIIM_STRING | MIIM_ID | MIIM_STATE;
                item.dwTypeData = buffer;
                item.cch = ARRAYSIZE(buffer);
                if (GetMenuItemInfoW(mii.hSubMenu, i, TRUE, &item))
                    items.push_back({ buffer, item.wID, (item.fState & MFS_GRAYED) != 0 });
            }
        }
    }
    DestroyMenu(hMenu);
    return items;
}

static std::vector<MenuItem> QueryMenu(IContextMenu* menu)
{
    std::wstring submenuText;
    HRESULT hr;
    std::vector<MenuItem> items = QueryMenu(menu, submenuText, hr);
    CHECK_HR(hr);
    return items;
}

// Runs a command as Explorer would, but asking for no message boxes
static HRESULT InvokeMenu(IContextMenu* menu, UINT offset)
{
    CMINVOKECOMMANDINFO ici = { sizeof(ici) };
    ici.fMask = CMIC_MASK_FLAG_NO_UI;
    ici.lpVerb = MAKEINTRESOURCEA(offset);
    ici.nShow = SW_SHOWNORMAL;
    return menu->InvokeCommand(&ici);
}

static const UINT MenuExport = 0, MenuImport = 1, MenuDelete = 2;

static bool Exists(const std::wstring& path)
{
    return GetFileAttributesW(ExtendedPath(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void TestMenuItems()
{
    std::wstring file = g_work + L"\\menu.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Menu comment");

    ComPtr<IContextMenu> menu = OpenMenu({ file });
    std::wstring submenuText;
    HRESULT hr;
    std::vector<MenuItem> items = QueryMenu(menu.Get(), submenuText, hr);
    CHECK(hr == MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_NULL, 4), L"QueryContextMenu returned 0x%08X", hr);

    // "M" is Explorer's shortcut for Rename (upstream issue #142)
    CHECK(submenuText == L"Met&adata", L"submenu is '%s'", submenuText.c_str());
    CHECK(items.size() == 3, L"%zu items", items.size());
    CHECK(items[0].text == L"&Export to menu.txt.metadata.xml", L"export item is '%s'", items[0].text.c_str());
    CHECK(items[0].id == FirstCommand + MenuExport && !items[0].grayed, L"export item wrong");
    CHECK(items[1].id == FirstCommand + MenuImport && items[1].grayed, L"import item not greyed with no XML file");
    CHECK(items[2].id == FirstCommand + MenuDelete && !items[2].grayed, L"delete item greyed with metadata present");

    // Initializing again must not add the files again, which would make it a multiple selection
    ComPtr<IShellExtInit> init;
    CHECK_HR(menu.As(&init));
    CHECK_HR(InitializeMenu(init.Get(), { file }));
    items = QueryMenu(menu.Get());
    CHECK(items.size() == 3 && items[0].text == L"&Export to menu.txt.metadata.xml", L"files added again by a second Initialize");

    // The export-only handler, for file types with another property handler, offers only Export
    ComPtr<IContextMenu> exportMenu = OpenMenu({ file }, true);
    items = QueryMenu(exportMenu.Get());
    CHECK(items.size() == 1 && items[0].id == FirstCommand + MenuExport, L"export-only menu has %zu items", items.size());
    CHECK(InvokeMenu(exportMenu.Get(), MenuDelete) == E_INVALIDARG, L"export-only menu ran Delete");
}

static void TestMenuNotFiles()
{
    // Some items, such as some Start menu entries, are not files; the handler must then add nothing (upstream issue #14)
    ComPtr<IShellExtInit> init;
    CHECK_HR(CreateMenuHandler(false, init));
    HRESULT hr = InitializeMenu(init.Get(), {}, false);
    CHECK(FAILED(hr), L"Initialize accepted a data object with no files");
    ComPtr<IContextMenu> menu;
    CHECK_HR(init.As(&menu));
    std::wstring submenuText;
    std::vector<MenuItem> items = QueryMenu(menu.Get(), submenuText, hr);
    CHECK(hr == MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_NULL, 0) && submenuText.empty(), L"items added with no files");
}

// Export, delete and import through the menu, which FileMeta 1.6 could not do for a file with a long path,
// and where building the menu brought Explorer down (upstream issue #157)
static void ExportDeleteImport(const std::wstring& file)
{
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Round trip");
    std::wstring xml = file + L".metadata.xml";

    ComPtr<IContextMenu> menu = OpenMenu({ file });
    QueryMenu(menu.Get());
    CHECK_HR(InvokeMenu(menu.Get(), MenuExport));
    CHECK(Exists(xml), L"XML file not written");

    menu = OpenMenu({ file });
    std::vector<MenuItem> items = QueryMenu(menu.Get());
    CHECK(items.size() == 3 && !items[1].grayed, L"import greyed with an XML file present");
    CHECK_HR(InvokeMenu(menu.Get(), MenuDelete));
    CHECK(ReadString(file, PKEY_Comment).empty(), L"metadata not deleted");

    menu = OpenMenu({ file });
    items = QueryMenu(menu.Get());
    CHECK(items.size() == 3 && items[2].grayed, L"delete not greyed with no metadata");
    CHECK_HR(InvokeMenu(menu.Get(), MenuImport));
    CHECK(ReadString(file, PKEY_Comment) == L"Round trip", L"metadata not imported");
}

static void TestMenuExportDeleteImport()
{
    ExportDeleteImport(g_work + L"\\round trip \x00E9\x00E8.txt");
}

static void TestMenuLongPath()
{
    std::wstring file = MakeLongFolder() + L"\\menu long path file.txt";
    if (HasShortPath(MakeLongFolder()))
    {
        ExportDeleteImport(file);
        return;
    }

    // Without short names the metadata cannot be opened, but the menu must still be shown, and fail cleanly
    wprintf(L"    (no short names on this volume, so only checking for a clean failure)\n");
    CreateTestFile(file);
    ComPtr<IContextMenu> menu = OpenMenu({ file });
    std::vector<MenuItem> items = QueryMenu(menu.Get());
    CHECK(items.size() == 3, L"%zu items", items.size());
    CHECK(FAILED(InvokeMenu(menu.Get(), MenuExport)), L"export succeeded with no metadata storage");
}

static void TestMenuHiddenXml()
{
    // Exporting again over an XML file that the user has hidden failed with "Error 0xd" (upstream issue #132)
    std::wstring file = g_work + L"\\hidden xml.txt";
    std::wstring xml = file + L".metadata.xml";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"First");
    ComPtr<IContextMenu> menu = OpenMenu({ file });
    CHECK_HR(InvokeMenu(menu.Get(), MenuExport));
    CHECK(SetFileAttributesW(xml.c_str(), FILE_ATTRIBUTE_HIDDEN), L"could not hide the XML file");

    WriteString(file, PKEY_Comment, L"Second");
    CHECK_HR(InvokeMenu(menu.Get(), MenuExport));
    DWORD attributes = GetFileAttributesW(xml.c_str());
    CHECK(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN), L"XML file no longer hidden");

    // The new export must have replaced the old one completely
    WriteString(file, PKEY_Comment, L"Third");
    CHECK_HR(InvokeMenu(menu.Get(), MenuImport));
    CHECK(ReadString(file, PKEY_Comment) == L"Second", L"imported '%s'", ReadString(file, PKEY_Comment).c_str());
}

static void TestMenuBadXml()
{
    // A broken XML file must be reported, not crash, and not change the metadata
    std::wstring file = g_work + L"\\bad xml.txt";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Unchanged");
    CreateTestFile(file + L".metadata.xml", "<Metadata><Storage FormatID=\"{F29F85E0-4FF9-1068-AB91-08002B27B3D9}\"><Property");
    ComPtr<IContextMenu> menu = OpenMenu({ file });
    CHECK(FAILED(InvokeMenu(menu.Get(), MenuImport)), L"importing a broken XML file succeeded");
    CHECK(ReadString(file, PKEY_Comment) == L"Unchanged", L"metadata changed");

    // A hand-edited UTF-8 file with a byte order mark must be read
    CreateTestFile(file + L".metadata.xml",
        "\xEF\xBB\xBF<Metadata><Storage FormatID=\"{F29F85E0-4FF9-1068-AB91-08002B27B3D9}\">"
        "<Property Id=\"6\" TypeId=\"31\"><Value>Caf\xC3\xA9</Value></Property></Storage></Metadata>");
    CHECK_HR(InvokeMenu(menu.Get(), MenuImport));
    CHECK(ReadString(file, PKEY_Comment) == L"Caf\x00E9", L"UTF-8 file read as '%s'", ReadString(file, PKEY_Comment).c_str());
}

static void TestMenuHideExportedXml()
{
    // With HideExportedXml set, new XML files are hidden, and visible ones are hidden when exported to again
    std::wstring file = g_work + L"\\hide setting.txt";
    std::wstring xml = file + L".metadata.xml";
    CreateTestFile(file);
    WriteString(file, PKEY_Comment, L"Hidden");
    ComPtr<IContextMenu> menu = OpenMenu({ file });
    CHECK_HR(InvokeMenu(menu.Get(), MenuExport));
    DWORD attributes = GetFileAttributesW(xml.c_str());
    CHECK(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN) == 0, L"XML file hidden without the setting");

    DWORD one = 1;
    CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"HideExportedXml", REG_DWORD, &one, sizeof(one)) == ERROR_SUCCESS,
        L"could not set HideExportedXml");
    HRESULT hr = InvokeMenu(menu.Get(), MenuExport);
    std::wstring other = g_work + L"\\hide setting 2.txt";
    CreateTestFile(other);
    WriteString(other, PKEY_Comment, L"Hidden too");
    ComPtr<IContextMenu> otherMenu = OpenMenu({ other });
    HRESULT hrOther = InvokeMenu(otherMenu.Get(), MenuExport);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\FileMeta", L"HideExportedXml");
    CHECK_HR(hr);
    CHECK_HR(hrOther);

    attributes = GetFileAttributesW(xml.c_str());
    CHECK(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN), L"existing XML file not hidden");
    attributes = GetFileAttributesW((other + L".metadata.xml").c_str());
    CHECK(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN), L"new XML file not hidden");
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3)
    {
        fwprintf(stderr, L"usage: HandlerTest <FileMetaPropertyHandler.dll> <empty working folder> [--registered] [--context-menu <FileMetaContextMenuHandler.dll>]\n");
        return 100;
    }
    bool registered = false;
    const wchar_t* menuDll = nullptr;
    for (int i = 3; i < argc; i++)
    {
        if (wcscmp(argv[i], L"--registered") == 0)
            registered = true;
        else if (wcscmp(argv[i], L"--context-menu") == 0 && i + 1 < argc)
            menuDll = argv[++i];
        else
        {
            fwprintf(stderr, L"unknown argument %s\n", argv[i]);
            return 100;
        }
    }
    setvbuf(stdout, nullptr, _IONBF, 0);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_dll = LoadLibraryW(argv[1]);
    if (!g_dll)
    {
        fwprintf(stderr, L"could not load %s (%lu)\n", argv[1], GetLastError());
        return 101;
    }
    if (menuDll != nullptr)
    {
        g_menuDll = LoadLibraryW(menuDll);
        if (!g_menuDll)
        {
            fwprintf(stderr, L"could not load %s (%lu)\n", menuDll, GetLastError());
            return 101;
        }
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

    if (g_menuDll)
    {
        Run(L"Context menu items", TestMenuItems);
        Run(L"Context menu for something that is not a file", TestMenuNotFiles);
        Run(L"Context menu export, delete and import", TestMenuExportDeleteImport);
        Run(L"Context menu for a path longer than MAX_PATH", TestMenuLongPath);
        Run(L"Context menu export over a hidden XML file", TestMenuHiddenXml);
        Run(L"Context menu import of broken and UTF-8 XML", TestMenuBadXml);
    }

    if (registered)
    {
        Run(L"Chained handler in-process", TestChainedInProcess);
        Run(L"Chained handler in a surrogate process", TestChainedOutOfProcess);
        Run(L"Chained to itself", TestChainedToItself);
        Run(L"Preserve Date Modified", TestPreserveDateModified);
        if (g_menuDll)
            Run(L"Hide exported XML files", TestMenuHideExportedXml);
    }

    wprintf(L"\n%d of %d tests failed\n", g_failures, g_tests);
    CoUninitialize();
    return g_failures;
}
