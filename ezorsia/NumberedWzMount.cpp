#include "NumberedWzMount.h"
#include "Logger.h"

#include <oleauto.h>
#include <algorithm>
#include <cstring>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "oleaut32.lib")
#endif

namespace {
// ABI from WzLib/*.idl. Keep this loader independent of generated smart-pointer headers.
const GUID kNameSpaceId = {0x2aeeeb36, 0xa4e1, 0x4e2b, {0x8f, 0x6f, 0x2e, 0x7b, 0xde, 0xc5, 0xc5, 0x3d}};
const GUID kPackageId = {0xe610818b, 0x038d, 0x4522, {0x92, 0x32, 0x30, 0xfc, 0xd5, 0xf4, 0x73, 0x7c}};
const GUID kFileSystemId = {0x352d8655, 0x51e4, 0x4668, {0x8c, 0xe4, 0x08, 0x66, 0xe2, 0xb6, 0xa5, 0xb5}};
const GUID kArchiveId = {0x35c1f133, 0x7f61, 0x496e, {0x87, 0x8f, 0x9a, 0x17, 0x58, 0xaf, 0xa9, 0xea}};
using GetItemFn = HRESULT(__stdcall*)(IUnknown*, BSTR, VARIANT*);
using MountFn = HRESULT(__stdcall*)(IUnknown*, BSTR, IUnknown*, int);
using InitFileSystemFn = HRESULT(__stdcall*)(IUnknown*, BSTR);
using InitPackageFn = HRESULT(__stdcall*)(IUnknown*, BSTR, BSTR, IUnknown*);
using GetLocalObjectFn = HRESULT(__stdcall*)(IUnknown*, int, BSTR, int*, VARIANT*);
const GUID kEnumVariantId = {0x00020404, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
const GUID kUnknownId = {0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

struct EnumerationSource {
    std::wstring target;
    IUnknown* package; // Owned by the client's mounted namespace tree.
    bool original;
};
std::vector<EnumerationSource> g_enumerationSources;
bool g_enumerationEnabled = false;

template<typename Fn> Fn Method(IUnknown* object, size_t index) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(object))[index]);
}

#if defined(_M_IX86) || defined(__i386__)
using NativeLookupFn = VARIANT*(__thiscall*)(IUnknown*, VARIANT*, void*);
using ReleaseNativeStringFn = int(__thiscall*)(void*);
using NativeEnumerateFn = HRESULT(__stdcall*)(void*, IUnknown**);
NativeLookupFn g_nativeParentLookup = nullptr;
ReleaseNativeStringFn g_releaseNativeString = nullptr;
NativeEnumerateFn g_nativeEnumerate = nullptr;
bool g_parentLookupInstalled = false;
thread_local bool g_mountingNumberedPackage = false;
HRESULT __stdcall EnumerateMergedDirectory(void* nativeNamespace, IUnknown** result);

VARIANT* __fastcall LookupMountParent(IUnknown* object, void*, VARIANT* result, void* stringData) {
    if (!g_mountingNumberedPackage) {
        return g_nativeParentLookup(object, result, stringData);
    }

    // Mount's ancestor check normally calls get_item(".."). After a primary
    // package has been mounted, that resource lookup follows the overlay into
    // the package instead of finding the namespace's parent. Ask for the real
    // mount parent via _OnGetLocalObject(3), bypassing resource lookup.
    VariantInit(result);
    const HRESULT hr = Method<GetLocalObjectFn>(object, 9)(object, 3, nullptr, nullptr, result);
    if (FAILED(hr)) {
        VariantClear(result);
        return g_nativeParentLookup(object, result, stringData);
    }
    if (result->vt == VT_EMPTY || result->vt == VT_NULL ||
        ((result->vt == VT_UNKNOWN || result->vt == VT_DISPATCH) && !result->punkVal)) {
        VariantClear(result);
        // The native loop terminates on a stable identity, NOT a null parent.
        // Returning null would make its next iteration throw E_POINTER.
        result->vt = VT_UNKNOWN;
        result->punkVal = object;
        object->AddRef();
    }
    // The replaced helper consumes a _bstr_t::Data_t argument. Release it with
    // NameSpace's own allocator/refcount code, not this DLL's CRT.
    if (stringData) g_releaseNativeString(stringData);
    return result;
}

bool InstallParentLookupFix() {
    if (g_parentLookupInstalled) return true;
    const auto module = reinterpret_cast<BYTE*>(GetModuleHandleW(L"NameSpace.dll"));
    if (!module) return false;
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(module + dos->e_lfanew);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.SizeOfImage < 0x9900) {
        Logger::WriteFormat("[WzAutoMount] parentLookup=UNSUPPORTED\r\n");
        return false;
    }
    const BYTE expectedCall[] = {0xE8, 0xBF, 0x22, 0x00, 0x00};
    const BYTE expectedRelease[] = {0x56, 0x57, 0x8B, 0xF1, 0x8D, 0x7E, 0x08, 0x57};
    const BYTE expectedEnum[] = {0xE8, 0x39, 0x4A, 0x00, 0x00};
    BYTE* site = module + 0x762C;
    BYTE* enumSite = module + 0x28CB;
    if (std::memcmp(site, expectedCall, sizeof(expectedCall)) != 0 ||
        std::memcmp(enumSite, expectedEnum, sizeof(expectedEnum)) != 0 ||
        std::memcmp(module + 0x40B6, expectedRelease, sizeof(expectedRelease)) != 0) {
        Logger::WriteFormat("[WzAutoMount] parentLookup=UNSUPPORTED\r\n");
        return false;
    }
    g_nativeParentLookup = reinterpret_cast<NativeLookupFn>(module + 0x98F0);
    g_releaseNativeString = reinterpret_cast<ReleaseNativeStringFn>(module + 0x40B6);
    g_nativeEnumerate = reinterpret_cast<NativeEnumerateFn>(module + 0x7309);
    BYTE patch[5] = {0xE8};
    const DWORD relative = static_cast<DWORD>(reinterpret_cast<uintptr_t>(&LookupMountParent) -
        reinterpret_cast<uintptr_t>(site + sizeof(patch)));
    std::memcpy(patch + 1, &relative, sizeof(relative));
    BYTE enumPatch[5] = {0xE8};
    const DWORD enumRelative = static_cast<DWORD>(reinterpret_cast<uintptr_t>(&EnumerateMergedDirectory) -
        reinterpret_cast<uintptr_t>(enumSite + sizeof(enumPatch)));
    std::memcpy(enumPatch + 1, &enumRelative, sizeof(enumRelative));
    DWORD previous = 0;
    if (!VirtualProtect(site, sizeof(patch), PAGE_EXECUTE_READWRITE, &previous)) {
        Logger::WriteFormat("[WzAutoMount] parentLookup=FAILED error=%lu\r\n", GetLastError());
        return false;
    }
    DWORD enumPrevious = 0;
    if (!VirtualProtect(enumSite, sizeof(enumPatch), PAGE_EXECUTE_READWRITE, &enumPrevious)) {
        const DWORD error = GetLastError();
        DWORD ignored = 0;
        VirtualProtect(site, sizeof(patch), previous, &ignored);
        Logger::WriteFormat("[WzAutoMount] directoryEnum=FAILED error=%lu\r\n", error);
        return false;
    }
    std::memcpy(site, patch, sizeof(patch));
    std::memcpy(enumSite, enumPatch, sizeof(enumPatch));
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), module + 0x28CB, 0x762C - 0x28CB + 5);
    if (!flushed) {
        std::memcpy(site, expectedCall, sizeof(expectedCall));
        std::memcpy(enumSite, expectedEnum, sizeof(expectedEnum));
        FlushInstructionCache(GetCurrentProcess(), module + 0x28CB, 0x762C - 0x28CB + 5);
    }
    DWORD ignored = 0;
    const BOOL restored = VirtualProtect(site, sizeof(patch), previous, &ignored);
    const BOOL enumRestored = VirtualProtect(enumSite, sizeof(enumPatch), enumPrevious, &ignored);
    g_parentLookupInstalled = flushed != FALSE;
    Logger::WriteFormat("[WzAutoMount] parentLookup=%s offset=0x762C protectRestored=%d cacheFlushed=%d\r\n",
        g_parentLookupInstalled ? "OK" : "FAILED", restored != FALSE, flushed != FALSE);
    Logger::WriteFormat("[WzAutoMount] directoryEnum=%s offset=0x28CB protectRestored=%d\r\n",
        g_parentLookupInstalled ? "OK" : "FAILED", enumRestored != FALSE);
    return g_parentLookupInstalled;
}

class MountParentScope {
    bool previous;
public:
    MountParentScope() : previous(g_mountingNumberedPackage) { g_mountingNumberedPackage = true; }
    ~MountParentScope() { g_mountingNumberedPackage = previous; }
    MountParentScope(const MountParentScope&) = delete;
    MountParentScope& operator=(const MountParentScope&) = delete;
};
#else
bool InstallParentLookupFix() { return false; }
class MountParentScope {};
#endif

struct Object {
    IUnknown* value = nullptr;
    Object() = default;
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
    ~Object() { if (value) value->Release(); }
    void** Out() { return reinterpret_cast<void**>(&value); }
};

struct String {
    BSTR value;
    explicit String(const wchar_t* text) : value(SysAllocString(text)) {}
    ~String() { SysFreeString(value); }
    String(const String&) = delete;
    String& operator=(const String&) = delete;
};

struct Variant {
    VARIANT value;
    Variant() { VariantInit(&value); }
    ~Variant() { VariantClear(&value); }
};

#if defined(_M_IX86) || defined(__i386__)
class MergedEnumerator final : public IEnumVARIANT {
    LONG references = 1;
    std::vector<std::wstring> names;
    size_t position = 0;
public:
    explicit MergedEnumerator(std::vector<std::wstring> values, size_t cursor = 0)
        : names(std::move(values)), position(cursor) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!IsEqualGUID(iid, kUnknownId) && !IsEqualGUID(iid, kEnumVariantId)) return E_NOINTERFACE;
        *result = static_cast<IEnumVARIANT*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG count = InterlockedDecrement(&references);
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE Next(ULONG count, VARIANT* values, ULONG* fetched) override {
        if (fetched) *fetched = 0;
        if (!count) return S_OK;
        if (!values || (!fetched && count != 1)) return E_POINTER;
        ULONG copied = 0;
        while (copied < count && position < names.size()) {
            VariantInit(values + copied);
            BSTR name = SysAllocString(names[position].c_str());
            if (!name) return E_OUTOFMEMORY;
            values[copied].vt = VT_BSTR;
            values[copied].bstrVal = name;
            ++copied;
            ++position;
            if (fetched) *fetched = copied;
        }
        return copied == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG count) override {
        const size_t available = names.size() - position;
        const size_t skipped = count < available ? count : available;
        position += skipped;
        return skipped == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override { position = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE Clone(IEnumVARIANT** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        try { *result = new MergedEnumerator(names, position); }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        return S_OK;
    }
};

HRESULT __stdcall EnumerateMergedDirectory(void* nativeNamespace, IUnknown** result) {
    if (!g_enumerationEnabled || !result) return g_nativeEnumerate(nativeNamespace, result);
    // CWzNameSpace's private base stores its canonical location as _bstr_t at
    // +20. This ABI is guarded by the original DLL's call-site signatures.
    auto data = *reinterpret_cast<void**>(static_cast<BYTE*>(nativeNamespace) + 20);
    const wchar_t* path = data ? *reinterpret_cast<const wchar_t**>(data) : nullptr;
    if (!path) return g_nativeEnumerate(nativeNamespace, result);
    const EnumerationSource* group = nullptr;
    size_t prefix = 0;
    for (const auto& source : g_enumerationSources) {
        const size_t length = source.target.size();
        if (_wcsnicmp(path, source.target.c_str(), length) == 0 &&
            (path[length] == L'/' || path[length] == L'\0')) {
            group = &source;
            prefix = length + (path[length] == L'/' ? 1 : 0);
            break;
        }
    }
    if (!group) return g_nativeEnumerate(nativeNamespace, result);
    try {
        std::set<std::wstring> names;
        bool found = false;
        for (const auto& source : g_enumerationSources) {
            if (source.target != group->target) continue;
            Object directory;
            IUnknown* folder = source.package;
            if (path[prefix]) {
                String relative(path + prefix);
                if (!relative.value) return E_OUTOFMEMORY;
                Variant item;
                // Local lookup avoids following the mount's root redirection
                // back into the highest-priority package again.
                HRESULT hr = Method<GetLocalObjectFn>(source.package, 9)(
                    source.package, 0, relative.value, nullptr, &item.value);
                if (FAILED(hr) || item.value.vt != VT_UNKNOWN || !item.value.punkVal) continue;
                hr = item.value.punkVal->QueryInterface(kNameSpaceId, directory.Out());
                if (FAILED(hr)) continue;
                folder = directory.value;
            }
            Variant iteratorValue;
            HRESULT hr = Method<GetLocalObjectFn>(folder, 9)(folder, 2, nullptr, nullptr, &iteratorValue.value);
            if (FAILED(hr) || iteratorValue.value.vt != VT_UNKNOWN || !iteratorValue.value.punkVal) continue;
            Object iterator;
            hr = iteratorValue.value.punkVal->QueryInterface(kEnumVariantId, iterator.Out());
            if (FAILED(hr)) continue;
            found = true;
            while (true) {
                Variant item;
                ULONG fetched = 0;
                hr = static_cast<IEnumVARIANT*>(iterator.value)->Next(1, &item.value, &fetched);
                if (FAILED(hr)) return hr;
                if (!fetched) break;
                if (item.value.vt == VT_BSTR && item.value.bstrVal) names.insert(item.value.bstrVal);
            }
        }
        if (!found) return g_nativeEnumerate(nativeNamespace, result);
        *result = new MergedEnumerator(std::vector<std::wstring>(names.begin(), names.end()));
        return S_OK;
    } catch (const std::bad_alloc&) {
        *result = nullptr;
        return E_OUTOFMEMORY;
    }
}
#endif

struct File {
    std::wstring name;
    std::wstring stem;
    ULONGLONG size;
};

struct Part {
    File file;
    std::wstring target;
    std::wstring number;
};

std::wstring Path(const std::wstring& directory, const std::wstring& name) {
    if (!directory.empty() && (directory.back() == L'/' || directory.back() == L'\\')) {
        return directory + name;
    }
    return directory + L"/" + name;
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (!size) return "<unprintable>";
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, &result[0], size, nullptr, nullptr);
    result.pop_back();
    return result;
}

HRESULT GetObject(IUnknown* nameSpace, const wchar_t* path, const GUID& iid, Object& result) {
    String name(path);
    if (!name.value) return E_OUTOFMEMORY;
    Variant item;
    const HRESULT hr = Method<GetItemFn>(nameSpace, 3)(nameSpace, name.value, &item.value);
    if (FAILED(hr)) return hr;
    IUnknown* unknown = item.value.vt == VT_UNKNOWN ? item.value.punkVal
        : item.value.vt == VT_DISPATCH ? item.value.pdispVal : nullptr;
    return unknown ? unknown->QueryInterface(iid, result.Out()) : E_NOINTERFACE;
}

std::vector<Part> FindParts(const std::wstring& directory) {
    std::vector<File> files;
    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW(Path(directory, L"*.wz").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND) {
            Logger::WriteFormat("[WzAutoMount] scanFailed error=%lu\r\n", error);
        }
        return {};
    }
    do {
        const std::wstring name(data.cFileName);
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name.size() <= 3 ||
            _wcsicmp(name.c_str() + name.size() - 3, L".wz") != 0) continue;
        files.push_back({name, name.substr(0, name.size() - 3),
            (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow});
    } while (FindNextFileW(search, &data));
    const DWORD error = GetLastError();
    FindClose(search);
    if (error != ERROR_NO_MORE_FILES) {
        Logger::WriteFormat("[WzAutoMount] scanIncomplete error=%lu\r\n", error);
        return {};
    }

    std::vector<Part> parts;
    for (const auto& file : files) {
        size_t end = file.stem.size();
        while (end && file.stem[end - 1] >= L'0' && file.stem[end - 1] <= L'9') --end;
        if (!end || end == file.stem.size()) continue;
        const auto target = file.stem.substr(0, end);
        const auto base = std::find_if(files.begin(), files.end(), [&](const File& candidate) {
            return _wcsicmp(candidate.stem.c_str(), target.c_str()) == 0;
        });
        if (base == files.end()) {
            Logger::WriteFormat("[WzAutoMount] file=%s skipped=base-file-missing\r\n", Utf8(file.name).c_str());
            continue;
        }
        if (file.size >= 0x80000000ULL) {
            Logger::WriteFormat("[WzAutoMount] file=%s skipped=part-at-least-2GiB bytes=%llu\r\n",
                Utf8(file.name).c_str(), file.size);
            continue;
        }
        auto number = file.stem.substr(end);
        const size_t first = number.find_first_not_of(L'0');
        number = first == std::wstring::npos ? L"0" : number.substr(first);
        parts.push_back({file, base->stem, number});
    }
    // Numeric order without integer overflow; later numbers have higher priority.
    std::sort(parts.begin(), parts.end(), [](const Part& left, const Part& right) {
        const int group = _wcsicmp(left.target.c_str(), right.target.c_str());
        if (group) return group < 0;
        if (left.number.size() != right.number.size()) return left.number.size() < right.number.size();
        if (left.number != right.number) return left.number < right.number;
        return left.file.name < right.file.name;
    });
    return parts;
}
}

namespace NumberedWzMount {
namespace {
HRESULT __cdecl ResolveClientTarget(const wchar_t* name, IUnknown** result) {
    *result = nullptr;
#if defined(_M_IX86)
    // CWvsApp::InitializeResMan saves these Base.wz namespace objects BEFORE
    // mounting the primary packages. Looking them up through root afterwards
    // can instead return a mounted package view with a different parent chain.
    // This is the client's own registry order, not user-provided mount rules.
    static const wchar_t* const names[] = {
        L"Character", L"Mob", L"Skill", L"Reactor", L"Npc", L"UI", L"Quest",
        L"Item", L"Effect", L"String", L"Etc", L"Morph", L"TamingMob", L"Sound", L"Map"
    };
    auto anchors = reinterpret_cast<IUnknown**>(0x00BF14A4);
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (_wcsicmp(name, names[i]) != 0) continue;
        if (!anchors[i]) return E_POINTER;
        *result = anchors[i];
        (*result)->AddRef();
        return S_OK;
    }
#else
    UNREFERENCED_PARAMETER(name);
#endif
    return S_FALSE;
}
}

size_t Mount(IUnknown* root, CreateObjectFn createObject, const wchar_t* directory,
        ResolveTargetFn resolveTarget) {
    if (!root || !createObject || !directory || !*directory) {
        Logger::WriteFormat("[WzAutoMount] initializationFailed HRESULT=0x%08lX\r\n", static_cast<DWORD>(E_POINTER));
        return 0;
    }
    const auto parts = FindParts(directory);
    if (parts.empty()) {
        Logger::WriteFormat("[WzAutoMount] mounted=0 candidates=0\r\n");
        return 0;
    }
    if (!InstallParentLookupFix()) {
        Logger::WriteFormat("[WzAutoMount] mounted=0 candidates=%lu reason=parent-lookup-fix-unavailable\r\n",
            static_cast<DWORD>(parts.size()));
        return 0;
    }
    Object fileSystem;
    HRESULT hr = createObject(L"NameSpace#FileSystem", &kFileSystemId, fileSystem.Out(), nullptr);
    if (SUCCEEDED(hr) && !fileSystem.value) hr = E_POINTER;
    String folder(directory);
    if (SUCCEEDED(hr)) hr = folder.value
        ? Method<InitFileSystemFn>(fileSystem.value, 13)(fileSystem.value, folder.value) : E_OUTOFMEMORY;
    if (FAILED(hr)) {
        Logger::WriteFormat("[WzAutoMount] fileSystemFailed HRESULT=0x%08lX\r\n", static_cast<DWORD>(hr));
        return 0;
    }

    size_t mounted = 0;
    // NameSpace visits LOWER priorities first. Negative mounts precede local
    // package contents and the original client's primary mount (priority 1).
    int priority = 0;
    for (const auto& part : parts) {
        Object target;
        Object archive;
        Object package;
        Object wrapper;
        hr = resolveTarget ? resolveTarget(part.target.c_str(), &target.value) : S_FALSE;
        if (hr == S_FALSE) hr = GetObject(root, part.target.c_str(), kNameSpaceId, target);
        if (SUCCEEDED(hr) && !target.value) hr = E_POINTER;
        const char* stage = "target";
        if (SUCCEEDED(hr) && std::none_of(g_enumerationSources.begin(), g_enumerationSources.end(),
                [&](const EnumerationSource& source) { return source.original && source.target == part.target; })) {
            // Snapshot the primary package view before numbered overlays exist.
            // The mounted tree retains it; no additional file mapping is needed.
            Object original;
            stage = "original-package";
            hr = GetObject(target.value, L"", kNameSpaceId, original);
            if (SUCCEEDED(hr)) g_enumerationSources.push_back({part.target, original.value, true});
        }
        if (SUCCEEDED(hr)) {
            stage = "archive";
            hr = GetObject(fileSystem.value, part.file.name.c_str(), kArchiveId, archive);
        }
        if (SUCCEEDED(hr)) {
            stage = "create-package";
            hr = createObject(L"NameSpace#Package", &kPackageId, package.Out(), nullptr);
            if (SUCCEEDED(hr) && !package.value) hr = E_POINTER;
        }
        String key(L"83");
        String base(part.target.c_str());
        String slash(L"/");
        if (SUCCEEDED(hr)) {
            stage = "init-package";
            hr = key.value && base.value && slash.value
                ? Method<InitPackageFn>(package.value, 10)(package.value, key.value, base.value, archive.value)
                : E_OUTOFMEMORY;
        }
        if (SUCCEEDED(hr)) {
            // Reproduce the client's two-layer setup at 0x009F7159: an
            // uninitialized Package namespace wraps each initialized package.
            // Keep the original namespace ownership structure. The separate
            // scoped parent-lookup fix handles Mount's faulty ancestor walk.
            stage = "create-wrapper";
            hr = createObject(L"NameSpace#Package", &kNameSpaceId, wrapper.Out(), nullptr);
            if (SUCCEEDED(hr) && !wrapper.value) hr = E_POINTER;
        }
        if (SUCCEEDED(hr)) {
            stage = "mount-wrapper";
            MountParentScope scope;
            hr = Method<MountFn>(wrapper.value, 6)(wrapper.value, slash.value, package.value, 0);
        }
        if (SUCCEEDED(hr)) {
            stage = "mount";
            MountParentScope scope;
            hr = Method<MountFn>(target.value, 6)(target.value, slash.value, wrapper.value, --priority);
        }
        if (SUCCEEDED(hr)) {
            ++mounted;
            g_enumerationSources.push_back({part.target, package.value, false});
        }
        Logger::WriteFormat("[WzAutoMount] file=%s target=%s stage=%s priority=%d HRESULT=0x%08lX\r\n",
            Utf8(part.file.name).c_str(), Utf8(part.target).c_str(), stage, priority, static_cast<DWORD>(hr));
    }
    Logger::WriteFormat("[WzAutoMount] mounted=%lu candidates=%lu\r\n",
        static_cast<DWORD>(mounted), static_cast<DWORD>(parts.size()));
    g_enumerationEnabled = mounted != 0;
    return mounted;
}

void MountForClient() {
#if defined(_M_IX86)
    wchar_t executable[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (!length || length >= MAX_PATH) {
        Logger::WriteFormat("[WzAutoMount] executablePathFailed error=%lu\r\n", GetLastError());
        return;
    }
    std::wstring directory(executable);
    const size_t slash = directory.find_last_of(L"/\\");
    if (slash == std::wstring::npos) return;
    directory.resize(slash + 1);
    // These globals are populated by CWvsApp::InitializeResMan before this callback.
    auto root = *reinterpret_cast<IUnknown**>(0x00BF14E0);
    auto createObject = reinterpret_cast<CreateObjectFn>(*reinterpret_cast<void**>(0x00BF0CC0));
    Mount(root, createObject, directory.c_str(), ResolveClientTarget);
#endif
}
}
