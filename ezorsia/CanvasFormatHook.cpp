#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>
#include <cstdint>
#include <cstring>
#include <new>
#include "CanvasFormatHook.h"
#include "WzCanvasCodec.h"
#include "Memory.h"
#include "Logger.h"
#include "detours.h"

namespace {
using SerializeFn = HRESULT(__stdcall*)(void*, void*);
using ReadIntFn = int(__thiscall*)(void*, int*);
using PixelStreamFn = void(__thiscall*)(void*, void*, int, int);
using StreamReadFn = int(__thiscall*)(void*, void*, unsigned);
using CreateInflatorFn = void*(__cdecl*)(int, void*, unsigned);
using CloseFilterFn = void(__cdecl*)(void*);

SerializeFn g_serialize = nullptr;
ReadIntFn g_readInt = nullptr;
PixelStreamFn g_pixelStream = nullptr;
CreateInflatorFn g_createInflator = nullptr;
CloseFilterFn g_closeFilter = nullptr;
decltype(&GetProcAddress) g_getProcAddress = GetProcAddress;
SRWLOCK g_installLock = SRWLOCK_INIT;
HMODULE g_attemptedModule = nullptr;
bool g_installed = false;
bool g_exportHook = false;
LONG g_converted = 0;
thread_local bool g_installing = false;

// A stack of contexts matters: a Canvas property may contain another Canvas.
struct Context;
thread_local Context* g_context = nullptr;
struct Context {
    void* canvas;
    uint32_t headerFormat = 0;
    int headerSecond = 0;
    uint32_t sourceFormat = 0;
    WzCanvasCodec::SplitCandidate split;
    bool processingPixels = false;
    Context* previous;
    explicit Context(void* value) : canvas(value), previous(g_context) { g_context = this; }
    ~Context() { g_context = previous; }
};

uint32_t Field(void* canvas, size_t offset) {
    return *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(canvas) + offset);
}

WzCanvasCodec::Layout GetLayout(const Context& context) {
    return WzCanvasCodec::GetLayout(context.sourceFormat,
        Field(context.canvas, 0x28), Field(context.canvas, 0x2C),
        static_cast<int>(Field(context.canvas, 0x1C)));
}

int ReadStream(void* stream, void* dest, unsigned bytes) {
    auto table = *static_cast<void***>(stream);
    return reinterpret_cast<StreamReadFn>(table[1])(stream, dest, bytes);
}

void ReadExactly(void* stream, void* dest, size_t bytes) {
    auto output = static_cast<uint8_t*>(dest);
    while (bytes) {
        const int count = ReadStream(stream, output, static_cast<unsigned>(bytes));
        if (count <= 0 || static_cast<size_t>(count) > bytes) {
            throw WzCanvasCodec::Error{"truncated canvas pixel stream"};
        }
        output += count;
        bytes -= count;
    }
}

// ZIStream is a legacy MSVC interface, NOT COM. Use an explicit vtable so
// destructor slots and thiscall ABI do not depend on our C++ compiler's ABI.
struct InputStream {
    const void* const* table;
    const uint8_t* data;
    size_t size, position = 0;

    static void* __fastcall Destroy(InputStream* self, void*, unsigned) { return self; }
    static int __fastcall Read(InputStream* self, void*, void* dest, unsigned bytes) {
        const size_t count = (std::min)(self->size - self->position, size_t{bytes});
        if (count) std::memcpy(dest, self->data + self->position, count);
        self->position += count;
        return static_cast<int>(count);
    }
    static int __fastcall Write(InputStream*, void*, const void*, unsigned) { return 0; }
    static int __fastcall Status(InputStream*, void*, int, int, int) { return 0; }
    static int __fastcall Flush(InputStream*, void*, int) { return 0; }
    static int __fastcall Copy(InputStream*, void*, void*, unsigned) {
        throw WzCanvasCodec::Error{"unsupported canvas memory stream operation"};
    }

    InputStream(const uint8_t* bytes, size_t length) : data(bytes), size(length) {
        static const void* const methods[] = {
            reinterpret_cast<const void*>(&Destroy), reinterpret_cast<const void*>(&Read),
            reinterpret_cast<const void*>(&Write), reinterpret_cast<const void*>(&Status),
            reinterpret_cast<const void*>(&Flush), reinterpret_cast<const void*>(&Read),
            reinterpret_cast<const void*>(&Write), reinterpret_cast<const void*>(&Copy),
            reinterpret_cast<const void*>(&Copy)
        };
        table = methods;
    }
};

struct Inflator {
    void* stream;
    Inflator(int key, InputStream& source, unsigned bytes)
        : stream(g_createInflator(key, &source, bytes)) {
        if (!stream) throw std::bad_alloc{};
    }
    ~Inflator() { g_closeFilter(stream); }
};

struct NativeFailure { HRESULT result; };

std::vector<uint8_t> Decode(const std::vector<uint8_t>& compressed, int key, size_t limit) {
    InputStream input(compressed.data() + 1, compressed.size() - 1);
    Inflator inflator(key, input, static_cast<unsigned>(compressed.size() - 1));
    std::vector<uint8_t> pixels;
    for (;;) {
        const size_t before = pixels.size();
        const size_t want = (std::min)(size_t{65536}, limit - before + 1);
        pixels.resize(before + want);
        const int count = ReadStream(inflator.stream, pixels.data() + before, static_cast<unsigned>(want));
        if (count < 0 || static_cast<size_t>(count) > want)
            throw WzCanvasCodec::Error{"invalid canvas decoder result"};
        pixels.resize(before + count);
        if (pixels.size() > limit) throw WzCanvasCodec::Error{"unexpected canvas pixel data length"};
        if (!count) return pixels;
    }
}

void Recreate(void* canvas, uint32_t format) {
    VARIANT mag{}, pixelFormat{};
    mag.vt = pixelFormat.vt = VT_I4;
    pixelFormat.lVal = format;
    using CreateFn = HRESULT(__stdcall*)(void*, UINT, UINT, VARIANT, VARIANT);
    auto create = reinterpret_cast<CreateFn>((*static_cast<void***>(canvas))[11]);
    const HRESULT result = create(canvas, Field(canvas, 0x28), Field(canvas, 0x2C), mag, pixelFormat);
    if (FAILED(result)) throw NativeFailure{result};
}

HRESULT __stdcall SerializeHook(void* canvas, void* archive) {
    Context context(canvas);
    try {
        return g_serialize(canvas, archive);
    } catch (const WzCanvasCodec::Error& error) {
        Logger::WriteFormat("[CanvasFormat] load=FAILED format=%u magLevel=%d reason=%s\r\n",
            context.sourceFormat, static_cast<int>(Field(canvas, 0x1C)), error.message);
        return HRESULT_FROM_WIN32(ERROR_FILE_CORRUPT);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const NativeFailure& error) {
        return error.result;
    }
}

int __fastcall ReadIntHook(void* stream, void*, int* output) {
    const int result = g_readInt(stream, output);
    Context* context = g_context;
    if (context && !context->processingPixels) {
        auto canvas = static_cast<uint8_t*>(context->canvas);
        if (reinterpret_cast<uint8_t*>(output) == canvas + 0x18) {
            context->headerFormat = static_cast<uint32_t>(*output);
            if (*output == 257 || *output == 517) {
                context->sourceFormat = static_cast<uint32_t>(*output);
                *output = *output == 257 ? 2 : 513;
            } else if (*output == 5) {
                // Split 0x205 is serialized as (5,2); 5 alone is not native.
                context->sourceFormat = 517;
                *output = 513;
            }
        } else if (reinterpret_cast<uint8_t*>(output) == canvas + 0x1C) {
            context->headerSecond = *output;
            if (context->headerFormat == 5) {
                if (*output != 2) throw WzCanvasCodec::Error{"unsupported split canvas format"};
                *output = 0;
            }
            if (context->sourceFormat) {
                // Validate before native Create allocates textures or shifts by magLevel.
                GetLayout(*context);
            } else {
                context->split = WzCanvasCodec::GetSplitCandidate(context->headerFormat, *output,
                    Field(context->canvas, 0x28), Field(context->canvas, 0x2C));
            }
        }
    }
    return result;
}

void __fastcall PixelStreamHook(void* canvas, void*, void* source, int length, int key) {
    Context* context = g_context;
    if (!context || context->canvas != canvas || (!context->sourceFormat && !context->split.format) ||
            context->processingPixels || length == 0) {
        g_pixelStream(canvas, source, length, key);
        return;
    }
    if (length < 9 || static_cast<size_t>(length) > WzCanvasCodec::kMaxBytes) {
        throw WzCanvasCodec::Error{"invalid canvas compressed data length"};
    }
    // Consume precisely the original payload. ZLZ may read ahead internally;
    // bounding its source prevents it from consuming the next WZ property.
    std::vector<uint8_t> payload;
    uint32_t format = context->sourceFormat;
    const bool splitHeader = context->split.format != 0;
    bool convertedImage = true;
    int replayKey = 0;
    {
        std::vector<uint8_t> compressed(static_cast<size_t>(length));
        ReadExactly(source, compressed.data(), compressed.size());
        if (compressed[0] != 0) throw WzCanvasCodec::Error{"invalid canvas payload flag"};
        const size_t limit = splitHeader ?
            (std::max)(context->split.nativeBytes, context->split.splitBytes) : GetLayout(*context).inputBytes;
        auto pixels = Decode(compressed, key, limit);
        if (splitHeader && pixels.size() == context->split.nativeBytes) {
            // A real magLevel image: retain its format, scale, key and payload.
            payload = std::move(compressed);
            replayKey = key;
            convertedImage = false;
        } else {
            if (splitHeader) {
                if (pixels.size() != context->split.splitBytes)
                    throw WzCanvasCodec::Error{"neither native nor split canvas data length matches"};
                format = context->split.format;
                Recreate(canvas, format == 257 ? 2 : format);
            }
            std::vector<uint8_t>().swap(compressed);
            if (format == 257 || format == 517) {
                auto layout = WzCanvasCodec::GetLayout(format, Field(canvas, 0x28),
                    Field(canvas, 0x2C), static_cast<int>(Field(canvas, 0x1C)));
                pixels = WzCanvasCodec::Convert(layout, pixels);
            }
            payload = WzCanvasCodec::MakeNativePayload(pixels);
        }
    }
    InputStream input(payload.data(), payload.size());
    struct Processing {
        Context& context;
        explicit Processing(Context& value) : context(value) { context.processingPixels = true; }
        ~Processing() { context.processingPixels = false; }
    } processing(*context);
    // The replacement is plain zlib. Original encrypted data used its original
    // key above; never apply that key a second time to this new stream.
    g_pixelStream(canvas, &input, static_cast<int>(payload.size()), replayKey);
    if (convertedImage && InterlockedIncrement(&g_converted) <= 8) {
        Logger::WriteFormat("[CanvasFormat] converted=%u->%u header=(%u,%d) logical=%ux%u "
            "magLevel=%d layout=%s\r\n", format, Field(canvas, 0x18),
            context->headerFormat, context->headerSecond, Field(canvas, 0x28), Field(canvas, 0x2C),
            static_cast<int>(Field(canvas, 0x1C)),
            splitHeader || context->headerFormat == 5 ? "split-format" : "native");
    }
}

bool IsCanvasModule(HMODULE module) {
    char path[MAX_PATH]{};
    if (!GetModuleFileNameA(module, path, MAX_PATH)) return false;
    const char* name = path;
    for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') name = p + 1;
    return _stricmp(name, "Canvas.dll") == 0;
}

bool CheckCode(const uint8_t* base, size_t rva, const uint8_t* bytes,
        size_t length, size_t handler = 0) {
    if (!handler) return std::memcmp(base + rva, bytes, length) == 0;
    // The first instruction loads a relocated EH handler address.
    uint32_t actual = 0;
    std::memcpy(&actual, base + rva + 1, sizeof(actual));
    return base[rva] == bytes[0] && actual == reinterpret_cast<uintptr_t>(base + handler) &&
        std::memcmp(base + rva + 5, bytes + 5, length - 5) == 0;
}

bool IsSupportedModule(const uint8_t* base) {
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 4096)
        return false;
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->FileHeader.TimeDateStamp != 0x4B7C13D3 || nt->OptionalHeader.SizeOfImage != 0x8A000)
        return false;
    const uint8_t serialize[] = {0xB8,0,0,0,0,0xE8,0x5E,0x2C,0,0,0x83,0xEC,0x6C,0x53,0x56,0x33};
    const uint8_t readInt[] = {0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x8B,0x06,0x6A,0x01,0x8D,0x4D,0xFF,0x51,0x8B};
    const uint8_t pixelStream[] = {0xB8,0,0,0,0,0xE8,0xBD,0x1F,0,0,0x83,0xEC,0x50,0x80,0x65,0xF3};
    return CheckCode(base, 0x10128, serialize, sizeof(serialize), 0x13B0C) &&
        CheckCode(base, 0x115F2, readInt, sizeof(readInt)) &&
        CheckCode(base, 0x10DC9, pixelStream, sizeof(pixelStream), 0x13BB0);
}

void InstallForModule(HMODULE module) {
    if (g_installing) return;
    struct Installation {
        Installation() { g_installing = true; AcquireSRWLockExclusive(&g_installLock); }
        ~Installation() { ReleaseSRWLockExclusive(&g_installLock); g_installing = false; }
    } installation;
    if (g_installed || g_attemptedModule == module) return;
    g_attemptedModule = module;
    auto base = reinterpret_cast<uint8_t*>(module);
    if (!IsSupportedModule(base)) {
        Logger::WriteFormat("[CanvasFormat] module=UNSUPPORTED; hooks skipped\r\n");
        return;
    }
    HMODULE zlz = GetModuleHandleA("ZLZ.dll");
    if (!zlz) return;
    g_createInflator = reinterpret_cast<CreateInflatorFn>(g_getProcAddress(zlz,
        "?ZLZCreateInflator@@YAPAUZIStream@@HPAU1@I@Z"));
    g_closeFilter = reinterpret_cast<CloseFilterFn>(g_getProcAddress(zlz,
        "?ZLZCloseFilter@@YAXPAUZIStream@@@Z"));
    if (!g_createInflator || !g_closeFilter) {
        Logger::WriteFormat("[CanvasFormat] ZLZ exports missing\r\n");
        return;
    }
    g_serialize = reinterpret_cast<SerializeFn>(base + 0x10128);
    g_readInt = reinterpret_cast<ReadIntFn>(base + 0x115F2);
    g_pixelStream = reinterpret_cast<PixelStreamFn>(base + 0x10DC9);
    // Pin the component before patching: PCOM must not unload hooked code.
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCSTR>(module), &pinned)) return;
    LONG result = DetourTransactionBegin();
    if (result != NO_ERROR) return;
    result = DetourUpdateThread(GetCurrentThread());
    if (result == NO_ERROR) result = DetourAttach(reinterpret_cast<void**>(&g_serialize),
        reinterpret_cast<void*>(SerializeHook));
    if (result == NO_ERROR) result = DetourAttach(reinterpret_cast<void**>(&g_readInt),
        reinterpret_cast<void*>(ReadIntHook));
    if (result == NO_ERROR) result = DetourAttach(reinterpret_cast<void**>(&g_pixelStream),
        reinterpret_cast<void*>(PixelStreamHook));
    if (result == NO_ERROR) result = DetourTransactionCommit();
    else DetourTransactionAbort();
    g_installed = result == NO_ERROR;
    Logger::WriteFormat("[CanvasFormat] hooks=%s formats=257,517 header=auto magLevel=native error=%ld\r\n",
        g_installed ? "OK" : "FAILED", result);
}

FARPROC WINAPI GetProcAddressHook(HMODULE module, LPCSTR name) {
    FARPROC result = g_getProcAddress(module, name);
    if (result && reinterpret_cast<uintptr_t>(name) > 0xFFFF &&
            std::strcmp(name, "DllGetClassObject") == 0 && IsCanvasModule(module)) {
        InstallForModule(module);
    }
    return result;
}
} // namespace

bool HookCanvasFormats() {
    static_assert(sizeof(void*) == 4, "Canvas format hooks require Win32");
    if (!g_exportHook) g_exportHook = Memory::SetHook(true,
        reinterpret_cast<void**>(&g_getProcAddress), reinterpret_cast<void*>(GetProcAddressHook));
    if (HMODULE module = GetModuleHandleA("Canvas.dll")) InstallForModule(module);
    Logger::WriteFormat("[CanvasFormat] exportHook=%s mode=always-on\r\n",
        g_exportHook ? "OK" : "FAILED");
    return g_exportHook;
}
