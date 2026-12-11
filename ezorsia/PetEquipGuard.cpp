#include "stdafx.h"
#include "PetEquipGuard.h"
#include "Logger.h"

namespace {
constexpr uintptr_t kIsItemSuitedForPetAddress = 0x0046D408;
constexpr int kPetMaskBits = 128;
const BYTE kExpectedEntry[] = {
    0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x56, 0x8B,
    0xF1, 0x57, 0xFF, 0x76, 0x08, 0x56
};

using IsItemSuitedForPet = int(__thiscall*)(void* equipInfo, int petItemId);
IsItemSuitedForPet g_isItemSuitedForPet =
    reinterpret_cast<IsItemSuitedForPet>(kIsItemSuitedForPetAddress);
bool g_installed = false;

bool IsSupportedClientBuild() {
    __try {
        return memcmp(reinterpret_cast<const void*>(kIsItemSuitedForPetAddress),
            kExpectedEntry, sizeof(kExpectedEntry)) == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ExceedsPetMask(int petItemId) {
    // Match the stock function's pet category and remainder calculation exactly.
    // Other categories return before setBitNumber and need no interception.
    return petItemId / 10000 == 500 && petItemId % 1000 >= kPetMaskBits;
}

int __fastcall IsItemSuitedForPetHook(void* equipInfo, void*, int petItemId) {
    if (ExceedsPetMask(petItemId)) {
        // The stock function uses a UINT128 on the stack, then writes
        // words[index / 32] |= 1 << (31 - index % 32), without checking index.
        // For 5000470 this corrupts the caller's return address with bit 0x200.
        // Reject through IsAbleToEquip's normal failure path before that write.
        return 0;
    }
    return g_isItemSuitedForPet(equipInfo, petItemId);
}
} // namespace

bool HookPetEquipGuard(bool enable) {
#if defined(_M_IX86)
    if (!enable) {
        Logger::WriteFormat("[PetEquipGuard] guard=DISABLED\r\n");
        return true;
    }
    if (!g_installed) {
        if (!IsSupportedClientBuild()) {
            Logger::WriteFormat(
                "[PetEquipGuard] unsupported client build; guard not installed\r\n");
            return false;
        }
        g_installed = Memory::SetHook(true,
            reinterpret_cast<void**>(&g_isItemSuitedForPet),
            reinterpret_cast<void*>(IsItemSuitedForPetHook));
    }
    Logger::WriteFormat("[PetEquipGuard] guard=%s maskBits=%d\r\n",
        g_installed ? "OK" : "FAILED", kPetMaskBits);
    return g_installed;
#else
    UNREFERENCED_PARAMETER(enable);
    return false;
#endif
}
