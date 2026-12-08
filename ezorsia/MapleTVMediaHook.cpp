#include "stdafx.h"
#include "MapleTVMediaHook.h"
#include "Logger.h"

namespace {
constexpr uintptr_t kMapleTVConnectAddress = 0x00635142;
const BYTE kExpectedMapleTVConnectEntry[] = {
    0x56, 0x57, 0x33, 0xFF, 0x57, 0x57, 0x57, 0x57, 0x68
};

using GetProcAddressFn = decltype(&GetProcAddress);
using MapleTVConnectFn = int(__thiscall*)(void* self);

GetProcAddressFn g_getProcAddress = GetProcAddress;
MapleTVConnectFn g_mapleTVConnect =
    reinterpret_cast<MapleTVConnectFn>(kMapleTVConnectAddress);
bool g_getProcAddressHookInstalled = false;
bool g_downloadHookInstalled = false;
bool g_disableMedia = false;

// Gr2D's shutdown calls the same Flash cleanup twice. The first call unloads
// WzFlashRenderer; the second calls its stale ReleaseFlash pointer. Keep the
// first cleanup and remove only the duplicate call, relative to the loaded DLL.
constexpr uintptr_t kFlashCleanupSequenceOffset = 0x35DF;
constexpr size_t kDuplicateCleanupCallOffset = 17;
const BYTE kExpectedFlashCleanupSequence[] = {
    0x8D, 0x9E, 0x28, 0x01, 0x00, 0x00, // lea ebx, [esi+128h]
    0x8B, 0xCB,                         // mov ecx, ebx
    0x89, 0x38,                         // mov [eax], edi
    0xE8, 0x5E, 0x45, 0x00, 0x00,       // call Flash cleanup
    0x8B, 0xCB,                         // mov ecx, ebx
    0xE8, 0x57, 0x45, 0x00, 0x00        // call Flash cleanup again
};
const BYTE kCleanupCallNops[] = { 0x90, 0x90, 0x90, 0x90, 0x90 };

bool PatchDuplicateFlashCleanup() {
    const HMODULE module = GetModuleHandleA("Gr2D_DX8.dll");
    if (!module) {
        Logger::WriteFormat("[FlashCleanup] Gr2D_DX8.dll not loaded\r\n");
        return false;
    }

    __try {
        auto* sequence = reinterpret_cast<BYTE*>(module) + kFlashCleanupSequenceOffset;
        auto* call = sequence + kDuplicateCleanupCallOffset;
        if (memcmp(sequence, kExpectedFlashCleanupSequence,
                kDuplicateCleanupCallOffset) == 0 &&
            memcmp(call, kCleanupCallNops, sizeof(kCleanupCallNops)) == 0) {
            return true;
        }
        if (memcmp(sequence, kExpectedFlashCleanupSequence,
                sizeof(kExpectedFlashCleanupSequence)) != 0) {
            Logger::WriteFormat(
                "[FlashCleanup] unsupported Gr2D_DX8.dll; patch not installed\r\n");
            return false;
        }

        DWORD oldProtect = 0;
        if (!VirtualProtect(call, sizeof(kCleanupCallNops),
                PAGE_EXECUTE_READWRITE, &oldProtect)) {
            Logger::WriteFormat("[FlashCleanup] VirtualProtect failed error=%lu\r\n",
                GetLastError());
            return false;
        }
        memcpy(call, kCleanupCallNops, sizeof(kCleanupCallNops));
        DWORD ignored = 0;
        const BOOL restored = VirtualProtect(
            call, sizeof(kCleanupCallNops), oldProtect, &ignored);
        const BOOL flushed = FlushInstructionCache(
            GetCurrentProcess(), call, sizeof(kCleanupCallNops));
        Logger::WriteFormat(
            "[FlashCleanup] duplicateCall=REMOVED offset=0x35F0 "
            "protectRestored=%d cacheFlushed=%d\r\n", restored, flushed);
        return restored && flushed;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Logger::WriteFormat("[FlashCleanup] patch failed: invalid module memory\r\n");
        return false;
    }
}

bool IsNamedExport(LPCSTR procName, const char* expectedName) {
    return reinterpret_cast<uintptr_t>(procName) > 0xFFFFu &&
        strcmp(procName, expectedName) == 0;
}

bool IsWzFlashRenderer(HMODULE module) {
    char modulePath[MAX_PATH]{};
    if (!module || !GetModuleFileNameA(module, modulePath, ARRAYSIZE(modulePath))) {
        return false;
    }

    const char* moduleName = modulePath;
    for (const char* cursor = modulePath; *cursor; ++cursor) {
        if (*cursor == '\\' || *cursor == '/') {
            moduleName = cursor + 1;
        }
    }
    return _stricmp(moduleName, "WzFlashRenderer.dll") == 0;
}

bool IsSupportedClientBuild() {
    __try {
        return memcmp(
            reinterpret_cast<const void*>(kMapleTVConnectAddress),
            kExpectedMapleTVConnectEntry,
            sizeof(kExpectedMapleTVConnectEntry)) == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int __fastcall MapleTVConnectHook(void* self, void*) {
    UNREFERENCED_PARAMETER(self);
    return 0;
}

int __cdecl RenderFlashDisabled(int x, int y, int currentTime) {
    UNREFERENCED_PARAMETER(x);
    UNREFERENCED_PARAMETER(y);
    UNREFERENCED_PARAMETER(currentTime);
    return 1;
}

FARPROC WINAPI GetProcAddressHook(HMODULE module, LPCSTR procName) {
    FARPROC proc = g_getProcAddress(module, procName);
    if (proc && IsNamedExport(procName, "ReleaseFlash") &&
        IsWzFlashRenderer(module)) {
        // Exports are resolved during Flash initialization, before shutdown can
        // reach either cleanup call. This fix also applies when media is enabled.
        PatchDuplicateFlashCleanup();
    }
    if (g_disableMedia && proc && IsNamedExport(procName, "RenderFlash") &&
        IsWzFlashRenderer(module)) {
        Logger::WriteFormat(
            "[MapleTVMedia] WzFlashRenderer RenderFlash disabled\r\n");
        return reinterpret_cast<FARPROC>(RenderFlashDisabled);
    }
    return proc;
}
} // namespace

bool HookMapleTVMedia(bool disable) {
#if defined(_M_IX86)
    if (!IsSupportedClientBuild()) {
        Logger::WriteFormat(
            "[MapleTVMedia] unsupported client build; media was not disabled\r\n");
        return false;
    }

    g_disableMedia = disable;
    if (disable && !g_downloadHookInstalled) {
        g_downloadHookInstalled = Memory::SetHook(
            true,
            reinterpret_cast<void**>(&g_mapleTVConnect),
            reinterpret_cast<void*>(MapleTVConnectHook));
    }
    if (!g_getProcAddressHookInstalled) {
        g_getProcAddressHookInstalled = Memory::SetHook(
            true,
            reinterpret_cast<void**>(&g_getProcAddress),
            reinterpret_cast<void*>(GetProcAddressHook));
    }

    Logger::WriteFormat(
        "[MapleTVMedia] download=%s render=%s\r\n",
        disable ? (g_downloadHookInstalled ? "DISABLED" : "HOOK_FAILED") : "ENABLED",
        disable ? (g_getProcAddressHookInstalled ? "DISABLED" : "HOOK_FAILED") : "ENABLED");
    Logger::WriteFormat("[FlashCleanup] exportHook=%s\r\n",
        g_getProcAddressHookInstalled ? "OK" : "FAILED");
    return (!disable || g_downloadHookInstalled) && g_getProcAddressHookInstalled;
#else
    UNREFERENCED_PARAMETER(disable);
    return false;
#endif
}
