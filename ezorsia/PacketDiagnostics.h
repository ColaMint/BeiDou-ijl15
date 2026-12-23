#pragma once

#include <cstdint>

class CInPacket;

namespace PacketDiagnostics {
void SetEnabled(bool enabled);
void WriteLastReceivedPacket(HANDLE file, bool repeatPayload = false);

class DispatchScope {
public:
    explicit DispatchScope(const CInPacket* packet);
    ~DispatchScope();
    DispatchScope(const DispatchScope&) = delete;
    DispatchScope& operator=(const DispatchScope&) = delete;

private:
    bool enabled_ = false;
    const CInPacket* previousPacket_ = nullptr;
    uint32_t previousSequence_ = 0;
};
} // namespace PacketDiagnostics
