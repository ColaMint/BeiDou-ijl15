#include "stdafx.h"
#include "ShadowPartnerHook.h"
#include "Logger.h"

namespace {
constexpr DWORD kSelectionAddress = 0x0078DFB1;
constexpr DWORD kSelectionResumeAddress = 0x0078DFF4;
constexpr int kHermitShadowPartner = 4111002;
constexpr int kNightWalkerShadowPartner = 14111000;

// CalcDamage::PDamage: replace only the profession-based skill selection.
// The secure job read and the integer division before this block stay intact.
const BYTE kExpectedSelection[] = {
    0x83, 0xF8, 0x01, 0x75, 0x20, 0x8B, 0x0D, 0xDC, 0x78, 0xBE, 0x00,
    0x68, 0x60, 0x00, 0xBF, 0x00, 0x68, 0x18, 0x51, 0xD7, 0x00, 0x56,
    0xE8, 0x2A, 0x37, 0xFD, 0xFF, 0x89, 0x45, 0x90, 0xA1, 0x60, 0x00,
    0xBF, 0x00, 0xEB, 0x1E, 0x8B, 0x0D, 0xDC, 0x78, 0xBE, 0x00, 0x68,
    0x5C, 0x00, 0xBF, 0x00, 0x68, 0x9A, 0xBA, 0x3E, 0x00, 0x56, 0xE8,
    0x0A, 0x37, 0xFD, 0xFF, 0x89, 0x45, 0x90, 0xA1, 0x5C, 0x00, 0xBF,
    0x00
};
static_assert(sizeof(kExpectedSelection) ==
              kSelectionResumeAddress - kSelectionAddress);

using GetSkillLevel = int(__thiscall*)(
    void* skillInfo, const void* character, int skillId, const void** entry);
const GetSkillLevel g_getSkillLevel = reinterpret_cast<GetSkillLevel>(0x007616F6);
const DWORD g_selectionResumeAddress = kSelectionResumeAddress;
bool g_installed = false;

const void* __cdecl SelectShadowPartner(
    const void* character, int preferNightWalker, int* selectedLevel) {
    void* skillInfo = *reinterpret_cast<void**>(0x00BE78DC);
    // GetSkillLevel trusts a non-null output pointer as a cached skill entry.
    // Always query with separate, empty pointers so the two skills cannot alias.
    const void* hermitEntry = nullptr;
    const void* nightWalkerEntry = nullptr;
    int hermitLevel = g_getSkillLevel(
        skillInfo, character, kHermitShadowPartner, &hermitEntry);
    int nightWalkerLevel = g_getSkillLevel(
        skillInfo, character, kNightWalkerShadowPartner, &nightWalkerEntry);

    // The client's getter already clamps levels to the skill's maximum.
    if (!hermitEntry || hermitLevel < 0) hermitLevel = 0;
    if (!nightWalkerEntry || nightWalkerLevel < 0) nightWalkerLevel = 0;
    if (hermitLevel == 0 && nightWalkerLevel == 0) {
        *selectedLevel = 0;
        return nullptr;
    }
    if (nightWalkerLevel > hermitLevel ||
        (nightWalkerLevel == hermitLevel && preferNightWalker)) {
        *selectedLevel = nightWalkerLevel;
        return nightWalkerEntry;
    }
    *selectedLevel = hermitLevel;
    return hermitEntry;
}

__declspec(naked) void ShadowPartnerSelectionCave() {
    __asm {
        // EAX is job / 1000, ESI is CharacterData; EBX holds CalcDamage.
        lea edx, [ebp - 70h]
        push edx
        cmp eax, 1
        sete al
        movzx eax, al
        push eax
        push esi
        call SelectShadowPartner
        add esp, 0Ch
        test eax, eax
        jnz selected
        // PDamage's shadow-partner argument is [ebp+34h]. Without a learned
        // skill, skip its extra damage instead of passing level 0 to GetLevelData.
        mov dword ptr [ebp + 34h], 0
    selected:
        // Stock code stores EAX at [ebp-74h]; the level is already at [ebp-70h].
        jmp dword ptr [g_selectionResumeAddress]
    }
}
} // namespace

bool HookShadowPartnerHighestLevel() {
    if (g_installed) return true;
    BYTE* target = reinterpret_cast<BYTE*>(kSelectionAddress);
    if (memcmp(target, kExpectedSelection, sizeof(kExpectedSelection)) != 0) {
        Logger::WriteFormat("[ShadowPartner] hook=SKIPPED client bytes mismatch\r\n");
        return false;
    }

    BYTE patch[sizeof(kExpectedSelection)];
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xE9;
    const DWORD displacement = static_cast<DWORD>(
        reinterpret_cast<uintptr_t>(ShadowPartnerSelectionCave)) - kSelectionAddress - 5;
    memcpy(patch + 1, &displacement, sizeof(displacement));

    DWORD oldProtect;
    if (!VirtualProtect(target, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        Logger::WriteFormat("[ShadowPartner] hook=FAILED VirtualProtect error=%lu\r\n",
                            GetLastError());
        return false;
    }
    memcpy(target, patch, sizeof(patch));
    DWORD ignored;
    const BOOL restored = VirtualProtect(target, sizeof(patch), oldProtect, &ignored);
    const BOOL flushed = FlushInstructionCache(GetCurrentProcess(), target, sizeof(patch));
    g_installed = true;
    Logger::WriteFormat(
        "[ShadowPartner] hook=OK mode=highest-level skills=4111002/14111000 "
        "zeroLevel=skip-extra-damage protectRestored=%d cacheFlushed=%d\r\n",
        restored, flushed);
    return true;
}
