#include "stdafx.h"
#include "PacketDispatcher.h"
#include "CashShopPacket.h"
#include "PacketDiagnostics.h"
#include "Logger.h"
#include "ShopBuyback.h"
#include "HpMpAlert.h"
#include "WeatherSystem.h"
#include "weather.h"
#include "lamps.h"
#include "wvs/packet.h"

namespace {
constexpr unsigned short kHpMpAlertOpcode = 0x1000;
constexpr unsigned short kWeatherSyncOpcode = 0x373D;
constexpr unsigned short kLampPreviewOpcode = 0x373F;
constexpr unsigned short kSetFieldOpcode = 0x7D;
constexpr DWORD kProcessPacketAddress = 0x004965F1;
constexpr DWORD kWvsContextAddress = 0x00BE7918;
constexpr size_t kCharacterDataOffset = 0x20B8;

using ProcessPacket = void(__thiscall*)(void*, CInPacket*);
ProcessPacket g_processPacket = reinterpret_cast<ProcessPacket>(kProcessPacketAddress);

using ShopReceiver = CashShopPacket::Receiver<CInPacket>;
thread_local ShopReceiver g_shop;
bool g_splitShopEnabled = false;

// v83 CStage::OnSetCashShop is the only call site we redirect. The original
// __thiscall passes CharacterData in ECX and two arguments on the stack.
constexpr uintptr_t kShopDecodeCall = 0x00776A7C;
constexpr uintptr_t kCharacterDecode = 0x004E592D;
using CharacterDecode = uint64_t(__thiscall*)(void*, CInPacket*, int);

uint64_t __fastcall DecodeShopCharacter(void* character, void*, CInPacket* packet, int flag) {
    auto decode = reinterpret_cast<CharacterDecode>(kCharacterDecode);
    return decode(character, g_shop.CharacterSource(packet), flag);
}

bool SetShopDecodeCall(bool enable) {
    auto* call = reinterpret_cast<unsigned char*>(kShopDecodeCall);
    const auto hook = reinterpret_cast<uintptr_t>(&DecodeShopCharacter);
    const uintptr_t target = enable ? hook : kCharacterDecode;
    uintptr_t displacement;
    static_assert(sizeof(displacement) == 4);
    memcpy(&displacement, call + 1, sizeof(displacement));
    const uintptr_t current = kShopDecodeCall + 5 + displacement;
    if (call[0] != 0xE8 || (current != kCharacterDecode && current != hook)) return false;
    if (current == target) return true;

    DWORD oldProtection;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &oldProtection)) return false;
    displacement = target - (kShopDecodeCall + 5);
    memcpy(call + 1, &displacement, sizeof(displacement));
    DWORD ignored;
    VirtualProtect(call, 5, oldProtection, &ignored);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return true;
}

bool HasCharacterData() {
    auto* context = *reinterpret_cast<char* volatile*>(kWvsContextAddress);
    return context != nullptr && *reinterpret_cast<void* volatile*>(context + kCharacterDataOffset) != nullptr;
}

void __fastcall ProcessPacketHook(void* self, void*, CInPacket* packet) {
    PacketDiagnostics::DispatchScope dispatch(packet);
    if (packet == nullptr) {
        g_processPacket(self, packet);
        return;
    }

    const unsigned short opcode = packet->Peek2Public();
    const bool splitPacket = opcode == CashShopPacket::kCharacter || opcode == CashShopPacket::kShop;
    if (g_splitShopEnabled) {
        const auto result = g_shop.Process(self, opcode, *packet, splitPacket ? GetTickCount() : 0,
            [self](CInPacket* shop) { g_processPacket(self, shop); });
        if (result == ShopReceiver::Result::Invalid)
            Logger::WriteFormat("[CashShop] rejected invalid or unpaired packet 0x%04X\r\n", opcode);
        if (result != ShopReceiver::Result::Pass) return;
    } else if (splitPacket) {
        return;
    }

    switch (opcode) {
    case ShopBuyback::kOpcodeMode:
        ShopBuyback::HandleModePacket(packet);
        return;
    case kHpMpAlertOpcode:
        HandleHpMpAlertPacket(packet);
        return;
    case kWeatherSyncOpcode:
        if (g_weatherSystemEnabled) {
            Weather_HandleWorldState(packet);
        }
        return;
    case kLampPreviewOpcode:
        if (g_weatherSystemEnabled) {
            Lamp_HandlePreviewPacket(packet);
        }
        return;
    default:
        break;
    }

    if (opcode == ShopBuyback::kOpcodeOpenShop) {
        ShopBuyback::OnBeforeOpenShop();
        g_processPacket(self, packet);
        return;
    }

    if (opcode >= 0x1D && opcode <= 0x7C && !HasCharacterData()) {
        return;
    }
    if (opcode == kSetFieldOpcode) {
        if (g_weatherSystemEnabled) {
            Weather_ExpectGameplayLoad();
        }
        g_processPacket(self, packet);
        return;
    }
    g_processPacket(self, packet);
}
} // namespace

void HookPacketDispatcher(bool enable) {
    const bool installed = Memory::SetHook(enable, reinterpret_cast<void**>(&g_processPacket), ProcessPacketHook);
    if (installed) {
        const bool patched = SetShopDecodeCall(enable);
        g_splitShopEnabled = enable && patched;
        Logger::WriteFormat("[CashShop] split packet hook=%s\r\n", patched ? (enable ? "ON" : "OFF") : "FAILED");
    }
    Logger::WriteFormat("[PacketDiagnostics] dispatcherHook=%s capture=%s maxPacketBytes=65535\r\n",
        installed ? "OK" : "FAILED", enable && Client::debug ? "ON" : "OFF");
}
