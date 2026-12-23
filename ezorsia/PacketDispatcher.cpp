#include "stdafx.h"
#include "PacketDispatcher.h"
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
    Logger::WriteFormat("[PacketDiagnostics] dispatcherHook=%s capture=%s maxPacketBytes=65535\r\n",
        installed ? "OK" : "FAILED", enable && Client::debug ? "ON" : "OFF");
}
