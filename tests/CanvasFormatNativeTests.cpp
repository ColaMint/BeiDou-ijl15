// Win32 integration fixture for the user's original Canvas/PCOM/ZLZ DLLs.
// Build with MinGW; no generated WzLib headers or game EXE are required.
#include "../ezorsia/CanvasFormatHook.cpp"
#include <ole2.h>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <utility>

// Test-only detours for the THREE version-checked Canvas entries. Their first
// five bytes are whole instructions without relative operands. This is not a
// replacement for Detours in the plugin and never patches system APIs.
namespace {
std::vector<std::pair<void**, void*>> pending;
void PatchFive(void* target, void* destination) {
    DWORD old;
    assert(VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old));
    auto bytes = static_cast<uint8_t*>(target);
    bytes[0] = 0xE9;
    const uint32_t delta = reinterpret_cast<uintptr_t>(destination) -
        reinterpret_cast<uintptr_t>(target) - 5;
    std::memcpy(bytes + 1, &delta, 4);
    DWORD ignored;
    assert(VirtualProtect(target, 5, old, &ignored));
    assert(FlushInstructionCache(GetCurrentProcess(), target, 5));
}
}
extern "C" LONG WINAPI DetourTransactionBegin() { pending.clear(); return NO_ERROR; }
extern "C" LONG WINAPI DetourUpdateThread(HANDLE) { return NO_ERROR; }
extern "C" LONG WINAPI DetourAttach(void** target, void* hook) {
    const auto code = static_cast<const uint8_t*>(*target);
    assert(code[0] == 0xB8 ||
        (code[0] == 0x55 && code[1] == 0x8B && code[2] == 0xEC && code[3] == 0x51 && code[4] == 0x56));
    pending.emplace_back(target, hook);
    return NO_ERROR;
}
extern "C" LONG WINAPI DetourTransactionCommit() {
    assert(pending.size() == 3);
    for (auto entry : pending) {
        void* original = *entry.first;
        void* trampoline = VirtualAlloc(nullptr, 10, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        assert(trampoline);
        std::memcpy(trampoline, original, 5);
        PatchFive(static_cast<uint8_t*>(trampoline) + 5, static_cast<uint8_t*>(original) + 5);
        *entry.first = trampoline;
        PatchFive(original, entry.second);
    }
    pending.clear();
    return NO_ERROR;
}
extern "C" LONG WINAPI DetourTransactionAbort() { pending.clear(); return NO_ERROR; }
bool Memory::SetHook(bool, void**, void*) { return false; } // Not used by this fixture.
namespace Logger {
void WriteFormat(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
}
}

namespace {
const GUID kCanvasId = {0x7600DC6C,0x9328,0x4BFF,{0x96,0x24,0x5B,0x0F,0x5C,0x01,0x17,0x9E}};
const GUID kArchiveId = {0x3C39B9AA,0x18CC,0x408C,{0x87,0x16,0xC4,0xFB,0x21,0x17,0x26,0x6E}};
using CreateFn = HRESULT(__cdecl*)(const wchar_t*, const GUID*, void**, void*);
CreateFn createObject;

struct ArchiveInterface : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Loading(int*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Read(BYTE*, UINT, UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Write(BYTE*, UINT, UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetUOL(BSTR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetUOL(BSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE Position(UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetContext(VARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetContext(VARIANT) = 0;
};

struct Archive final : ArchiveInterface {
    std::vector<uint8_t> bytes;
    size_t position = 0;
    ULONG references = 1;
    bool loading = true;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, kArchiveId)) {
            *object = static_cast<ArchiveInterface*>(this); AddRef(); return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override { return --references; }
    HRESULT STDMETHODCALLTYPE Loading(int* value) override { *value = loading; return S_OK; }
    HRESULT STDMETHODCALLTYPE Read(BYTE* dest, UINT count, UINT* read) override {
        *read = static_cast<UINT>((std::min)(size_t{count}, bytes.size() - position));
        if (*read) std::memcpy(dest, bytes.data() + position, *read);
        position += *read;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(BYTE* src, UINT count, UINT* written) override {
        bytes.insert(bytes.end(), src, src + count); position += count; *written = count;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetUOL(BSTR* value) override {
        *value = SysAllocString(L"CanvasFormatTest.img/frame"); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetUOL(BSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Position(UINT* value) override { *value = static_cast<UINT>(position); return S_OK; }
    HRESULT STDMETHODCALLTYPE GetContext(VARIANT* value) override { VariantInit(value); return S_OK; }
    HRESULT STDMETHODCALLTYPE SetContext(VARIANT) override { return S_OK; }
    void Int(int value) {
        if (value >= -127 && value <= 127) bytes.push_back(static_cast<uint8_t>(value));
        else { bytes.push_back(0x80); Dword(static_cast<uint32_t>(value)); }
    }
    void Dword(uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<uint8_t>(value >> shift));
    }
};

template<class Fn> Fn Method(void* object, size_t index) {
    return reinterpret_cast<Fn>((*static_cast<void***>(object))[index]);
}
using GetIntFn = HRESULT(__stdcall*)(void*, int*);
using GetPixelFn = HRESULT(__stdcall*)(void*, int, int, UINT*);

Archive Fixture(unsigned format, int width, int height, int mag,
        const std::vector<uint8_t>& raw) {
    Archive archive;
    archive.bytes = {0, 0}; // Canvas flag, no property list.
    archive.Int(width); archive.Int(height); archive.Int(format); archive.Int(mag);
    for (int i = 0; i < 4; ++i) archive.Int(0);
    auto payload = WzCanvasCodec::MakeNativePayload(raw);
    archive.Dword(static_cast<uint32_t>(payload.size()));
    archive.bytes.insert(archive.bytes.end(), payload.begin(), payload.end());
    return archive;
}

void* NewCanvas() {
    void* canvas = nullptr;
    assert(SUCCEEDED(createObject(L"Canvas", &kCanvasId, &canvas, nullptr)) && canvas);
    return canvas;
}
void Release(void* object) { Method<ULONG(__stdcall*)(void*)>(object, 2)(object); }

void Check(unsigned format, int mag, int width = 64, int height = 64, bool split = false) {
    const unsigned storedWidth = (width + (1u << mag) - 1) >> mag;
    const unsigned storedHeight = (height + (1u << mag) - 1) >> mag;
    std::vector<uint8_t> raw;
    if (format == 257 || format == 1 || format == 513) {
        raw.resize(storedWidth * storedHeight * 2);
        const uint16_t value = format == 257 ? 0xFC00 : format == 1 ? 0xFF00 : 0xF800;
        for (size_t i = 0; i < raw.size(); i += 2) {
            raw[i] = static_cast<uint8_t>(value); raw[i + 1] = static_cast<uint8_t>(value >> 8);
        }
    } else if (format == 517) {
        raw.resize(((storedWidth + 15) / 16) * ((storedHeight + 15) / 16) * 2);
        for (size_t i = 0; i < raw.size(); i += 2) { raw[i] = 0; raw[i + 1] = 0xF8; }
    } else if (format == 1026) {
        raw.resize(storedWidth * storedHeight);
        for (size_t i = 0; i < raw.size(); i += 16) {
            std::memset(raw.data() + i, 255, 8);
            raw[i + 9] = 0xF8;
        }
    } else {
        raw.resize(storedWidth * storedHeight * 4);
        for (size_t i = 0; i < raw.size(); i += 4) { raw[i + 2] = 255; raw[i + 3] = 255; }
    }
    Archive archive = Fixture(split ? format & 255 : format, width, height,
        split ? int(format >> 8) : mag, raw);
    void* canvas = NewCanvas();
    HRESULT result = Method<SerializeFn>(canvas, 4)(canvas, &archive);
    std::printf("load format=%u mag=%d result=%08lX consumed=%u/%u\n", format, mag,
        static_cast<unsigned long>(result), unsigned(archive.position), unsigned(archive.bytes.size()));
    assert(SUCCEEDED(result) && archive.position == archive.bytes.size());
    assert(archive.references == 1 && !g_context);
    int value;
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 16)(canvas, &value)) && value == width);
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 18)(canvas, &value)) && value == height);
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 20)(canvas, &value)) &&
        unsigned(value) == (format == 257 ? 2u : format == 517 ? 513u : format));
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 22)(canvas, &value)) && value == mag);
    for (auto point : {std::pair<int,int>{0, 0}, {width - 1, height - 1}}) {
        // DIB Getpixel is not the GPU DXT3 decoder. Exercise DXT3 loading and
        // serialization below without assuming its CPU Getpixel semantics.
        if (format == 1026) continue;
        UINT color = 0;
        assert(SUCCEEDED(Method<GetPixelFn>(canvas, 34)(canvas, point.first, point.second, &color)));
        // Original RGB565 Getpixel shifts five-bit red to eight bits (248).
        assert(color == (format == 513 || format == 517 ? 0xFFF80000u : 0xFFFF0000u));
    }
    // Saving uses the normalized format with the same magLevel and original
    // engine writer. Reload that result through the unmodified-format path.
    Archive saved;
    saved.loading = false;
    assert(SUCCEEDED(Method<SerializeFn>(canvas, 4)(canvas, &saved)));
    Release(canvas);
    saved.loading = true; saved.position = 0;
    canvas = NewCanvas();
    assert(SUCCEEDED(Method<SerializeFn>(canvas, 4)(canvas, &saved)));
    assert(saved.position == saved.bytes.size() && !g_context);
    Release(canvas);
}

void CheckActualIcon(const char* path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    std::vector<uint8_t> pixels((std::istreambuf_iterator<char>(file)), {});
    assert(pixels.size() == 26 * 31 * 2);
    auto archive = Fixture(1, 26, 31, 1, pixels);
    void* canvas = NewCanvas();
    assert(SUCCEEDED(Method<SerializeFn>(canvas, 4)(canvas, &archive)));
    int value;
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 20)(canvas, &value)) && value == 2);
    assert(SUCCEEDED(Method<GetIntFn>(canvas, 22)(canvas, &value)) && value == 0);
    const auto expected = WzCanvasCodec::Convert(WzCanvasCodec::GetLayout(257, 26, 31, 0), pixels);
    using GetRawFn = HRESULT(__stdcall*)(void*, int, int, void**);
    using LockFn = HRESULT(__stdcall*)(void*, int*, VARIANT*);
    using UnlockFn = HRESULT(__stdcall*)(void*, RECT*);
    void* raw = nullptr;
    assert(SUCCEEDED(Method<GetRawFn>(canvas, 13)(canvas, 0, 0, &raw)) && raw);
    int pitch = 0;
    VARIANT address{};
    assert(SUCCEEDED(Method<LockFn>(raw, 7)(raw, &pitch, &address)) && pitch >= 26 * 4);
    const auto bytes = static_cast<const uint8_t*>(address.byref);
    assert(bytes);
    for (size_t y = 0; y < 31; ++y)
        assert(std::memcmp(bytes + y * pitch, expected.data() + y * 26 * 4, 26 * 4) == 0);
    assert(SUCCEEDED(Method<UnlockFn>(raw, 8)(raw, nullptr)));
    Release(raw);
    Release(canvas);
    assert(!g_context);
    std::puts("Actual 1050480 iconRaw: all 806 pixels match ARGB1555 conversion; magLevel=0");
}

struct OutputStream {
    InputStream input{nullptr, 0};
    const void* methods[9];
    std::vector<uint8_t> bytes;
    static int __fastcall Write(OutputStream* self, void*, const void* data, unsigned length) {
        auto first = static_cast<const uint8_t*>(data);
        self->bytes.insert(self->bytes.end(), first, first + length);
        return static_cast<int>(length);
    }
    OutputStream() {
        std::memcpy(methods, input.table, sizeof(methods));
        methods[2] = methods[6] = reinterpret_cast<const void*>(&Write);
        input.table = methods;
    }
};

void CheckEncrypted(unsigned format, int mag, int key) {
    // Native ZLZ produces its own encrypted blocks. Feed them to the conversion
    // hook with the same key that Canvas's path lookup would normally supply.
    auto layout = WzCanvasCodec::GetLayout(format, 512, 512, mag);
    std::vector<uint8_t> raw(layout.inputBytes);
    uint32_t random = 0x12345678;
    for (auto& byte : raw) {
        random ^= random << 13; random ^= random >> 17; random ^= random << 5;
        byte = static_cast<uint8_t>(random);
    }
    raw[raw.size() - 2] = 0;
    raw[raw.size() - 1] = format == 257 ? 0xFC : 0xF8;
    HMODULE zlz = GetModuleHandleA("ZLZ.dll");
    auto deflate = reinterpret_cast<void*(__cdecl*)(int, void*, int)>(
        GetProcAddress(zlz, "?ZLZCreateDeflator@@YAPAUZIStream@@HPAU1@H@Z"));
    assert(deflate);
    OutputStream output;
    void* filter = deflate(key, &output, -1);
    assert(filter);
    using WriteFn = int(__thiscall*)(void*, const void*, unsigned);
    assert(Method<WriteFn>(filter, 2)(filter, raw.data(), static_cast<unsigned>(raw.size())) == int(raw.size()));
    g_closeFilter(filter);
    assert(!output.bytes.empty());
    output.bytes.insert(output.bytes.begin(), 0);
    void* canvas = NewCanvas();
    VARIANT vMag, vFormat;
    VariantInit(&vMag); VariantInit(&vFormat);
    vMag.vt = vFormat.vt = VT_I4;
    vMag.lVal = mag; vFormat.lVal = layout.nativeFormat;
    using CreateCanvasFn = HRESULT(__stdcall*)(void*, UINT, UINT, VARIANT, VARIANT);
    assert(SUCCEEDED(Method<CreateCanvasFn>(canvas, 11)(canvas, 512, 512, vMag, vFormat)));
    {
        Context context(canvas);
        context.sourceFormat = format;
        InputStream input(output.bytes.data(), output.bytes.size());
        PixelStreamHook(canvas, nullptr, &input, int(output.bytes.size()), key);
        assert(input.position == input.size);
        assert(!context.processingPixels);
    }
    UINT color = 0;
    assert(SUCCEEDED(Method<GetPixelFn>(canvas, 34)(canvas, 511, 511, &color)));
    assert(color == (format == 257 ? 0xFFFF0000u : 0xFFF80000u));
    Release(canvas);
    std::printf("ZLZ encrypted load format=%u mag=%d key=%d passed\n", format, mag, key);
}
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    HMODULE pcom = LoadLibraryA("PCOM.dll");
    assert(pcom);
    auto init = reinterpret_cast<int(__cdecl*)()>(GetProcAddress(pcom, "PcInitModule"));
    createObject = reinterpret_cast<CreateFn>(GetProcAddress(pcom, "PcCreateObject"));
    assert(init && createObject && init() >= 0);
    HMODULE canvas = LoadLibraryA("Canvas.dll");
    assert(canvas && IsSupportedModule(reinterpret_cast<uint8_t*>(canvas)));
    InstallForModule(canvas);
    assert(g_installed);
    for (int repeat = 0; repeat < 2; ++repeat) {
        for (unsigned format : {1u, 2u, 257u, 513u, 517u, 1026u}) {
            for (int mag : {0, 1, 2, 4}) Check(format, mag);
        }
    }
    for (unsigned format : {257u, 517u}) {
        for (int mag : {0, 1, 2, 4}) Check(format, mag, 65, 69);
        for (int mag : {0, 2, 4}) CheckEncrypted(format, mag, 1);
    }
    for (unsigned format : {257u, 513u, 517u, 1026u}) Check(format, 0, 64, 64, true);
    if (argc > 1) CheckActualIcon(argv[1]);
    std::puts("Canvas native integration: format conversion, magLevel, save/reload and original formats passed");
}
