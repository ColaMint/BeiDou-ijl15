#pragma once

class CInPacket;

namespace ShopBuyback {
constexpr unsigned short kOpcodeMode = 0x168;
constexpr unsigned short kOpcodeOpenShop = 0x131;

void HandleModePacket(CInPacket* packet);
void OnBeforeOpenShop();
void ApplyHooks(bool enable);
}
