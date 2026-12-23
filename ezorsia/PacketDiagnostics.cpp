#include "stdafx.h"
#include "PacketDiagnostics.h"
#include "PacketSnapshot.h"
#include "Logger.h"
#include "wvs/packet.h"

namespace PacketDiagnostics {
namespace {
PacketSnapshotStore g_snapshots;
std::atomic<bool> g_enabled{false};
std::atomic<uint32_t> g_sequence{0};
std::atomic<uint32_t> g_lastDumpedSequence{0};
thread_local const CInPacket* g_activePacket = nullptr;
thread_local uint32_t g_activeSequence = 0;

void Capture(const CInPacket* packet, uint32_t sequence) {
    PacketSnapshot* snapshot = g_snapshots.BeginWrite();
    if (!snapshot) {
        return;
    }
    snapshot->sequence = sequence;
    snapshot->tick = GetTickCount();
    snapshot->threadId = GetCurrentThreadId();
    snapshot->packetAddress = reinterpret_cast<uintptr_t>(packet);
    snapshot->bufferSize = 0;
    snapshot->packetLength = 0;
    snapshot->startOffset = 0;
    snapshot->capturedBytes = 0;
    snapshot->opcode = 0;
    snapshot->hasOpcode = false;
    snapshot->status = CaptureStatus::Unreadable;

    // 诊断不能改变客户端的读取游标，损坏的包对象也不能让记录代码再次崩溃。
    __try {
        if (!packet) {
            snapshot->status = CaptureStatus::NullPacket;
        } else {
            snapshot->packetLength = packet->GetLength();
            snapshot->startOffset = packet->GetOffset();
            snapshot->bufferSize = packet->GetBufferSize();
            if (snapshot->startOffset > snapshot->packetLength ||
                snapshot->packetLength > snapshot->bufferSize) {
                snapshot->status = CaptureStatus::InvalidBounds;
            } else {
                const size_t length = snapshot->packetLength - snapshot->startOffset;
                if (length) {
                    memcpy(snapshot->bytes, packet->GetBufferData() + snapshot->startOffset, length);
                }
                snapshot->capturedBytes = length;
                if (length >= sizeof(uint16_t)) {
                    memcpy(&snapshot->opcode, snapshot->bytes, sizeof(snapshot->opcode));
                    snapshot->hasOpcode = true;
                }
                snapshot->status = CaptureStatus::Complete;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        snapshot->status = CaptureStatus::Unreadable;
        snapshot->capturedBytes = 0;
        snapshot->hasOpcode = false;
    }
    g_snapshots.Publish();
}

bool ReadActiveOffset(size_t* offset) {
    __try {
        *offset = g_activePacket->GetOffset();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void WriteSnapshot(HANDLE file, const PacketSnapshot& snapshot, bool repeatPayload) {
    const DWORD threadId = GetCurrentThreadId();
    const bool sameThread = threadId == snapshot.threadId;
    const bool active = sameThread && g_activeSequence == snapshot.sequence && g_activePacket &&
        reinterpret_cast<uintptr_t>(g_activePacket) == snapshot.packetAddress;
    Logger::WriteFormat(file,
        "Last received packet: sequence=%lu recvTID=%lu sameThread=%s active=%s ageMs=%lu "
        "packet=0x%p bufferSize=%lu packetLength=%lu startOffset=%lu capturedBytes=%lu\r\n",
        static_cast<unsigned long>(snapshot.sequence), snapshot.threadId,
        sameThread ? "yes" : "no", active ? "yes" : "no", GetTickCount() - snapshot.tick,
        reinterpret_cast<const void*>(snapshot.packetAddress), static_cast<unsigned long>(snapshot.bufferSize),
        static_cast<unsigned long>(snapshot.packetLength), static_cast<unsigned long>(snapshot.startOffset),
        static_cast<unsigned long>(snapshot.capturedBytes));
    if (snapshot.hasOpcode) {
        Logger::WriteFormat(file, "Packet opcode: 0x%04X (%u)\r\n", snapshot.opcode, snapshot.opcode);
    } else {
        Logger::WriteText(file, "Packet opcode: unavailable\r\n");
    }
    if (active) {
        size_t offset = 0;
        if (ReadActiveOffset(&offset)) {
            Logger::WriteFormat(file, "Packet read offset: %lu", static_cast<unsigned long>(offset));
            if (offset >= snapshot.startOffset && offset <= snapshot.packetLength) {
                Logger::WriteFormat(file, " consumed=%lu remaining=%lu\r\n",
                    static_cast<unsigned long>(offset - snapshot.startOffset),
                    static_cast<unsigned long>(snapshot.packetLength - offset));
            } else {
                Logger::WriteText(file, " (outside captured packet bounds)\r\n");
            }
        } else {
            Logger::WriteText(file, "Packet read offset: unavailable\r\n");
        }
    } else {
        Logger::WriteText(file, "Packet context: latest received packet; not proof of the exception's cause.\r\n");
    }
    if (sameThread && g_activeSequence && g_activeSequence != snapshot.sequence) {
        Logger::WriteFormat(file, "Active dispatch sequence: %lu (different from saved snapshot)\r\n",
            static_cast<unsigned long>(g_activeSequence));
    }
    if (snapshot.status != CaptureStatus::Complete) {
        const char* reason = snapshot.status == CaptureStatus::NullPacket ? "null packet" :
            snapshot.status == CaptureStatus::InvalidBounds ? "invalid packet bounds" : "unreadable packet memory";
        Logger::WriteFormat(file, "Packet capture unavailable: %s\r\n", reason);
        return;
    }
    if (!repeatPayload && g_lastDumpedSequence.load(std::memory_order_relaxed) == snapshot.sequence) {
        Logger::WriteFormat(file, "Packet hex: already logged for sequence=%lu\r\n",
            static_cast<unsigned long>(snapshot.sequence));
        return;
    }

    Logger::WriteText(file, "Packet hex (offset 0000 starts at opcode; includes opcode):\r\n");
    constexpr char hex[] = "0123456789ABCDEF";
    for (size_t offset = 0; offset < snapshot.capturedBytes; offset += 16) {
        char line[80]{};
        StringCchPrintfA(line, ARRAYSIZE(line), "  %04lX: ", static_cast<unsigned long>(offset));
        size_t cursor = strlen(line);
        const size_t count = (std::min)(size_t{16}, snapshot.capturedBytes - offset);
        for (size_t index = 0; index < count; ++index) {
            const unsigned char value = snapshot.bytes[offset + index];
            line[cursor++] = hex[value >> 4];
            line[cursor++] = hex[value & 15];
            line[cursor++] = ' ';
        }
        line[cursor++] = '\r';
        line[cursor++] = '\n';
        line[cursor] = '\0';
        Logger::WriteText(file, line);
    }
    g_lastDumpedSequence.store(snapshot.sequence, std::memory_order_relaxed);
}
} // namespace

void SetEnabled(bool enabled) {
    g_enabled.store(enabled, std::memory_order_relaxed);
}

DispatchScope::DispatchScope(const CInPacket* packet) {
    enabled_ = g_enabled.load(std::memory_order_relaxed);
    if (!enabled_) {
        return;
    }
    const DWORD error = GetLastError();
    previousPacket_ = g_activePacket;
    previousSequence_ = g_activeSequence;
    g_activePacket = packet;
    g_activeSequence = g_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
    Capture(packet, g_activeSequence);
    SetLastError(error);
}

DispatchScope::~DispatchScope() {
    if (enabled_) {
        g_activePacket = previousPacket_;
        g_activeSequence = previousSequence_;
    }
}

void WriteLastReceivedPacket(HANDLE file, bool repeatPayload) {
    const DWORD error = GetLastError();
    const PacketSnapshot* snapshot = g_snapshots.LockLatest();
    if (!snapshot) {
        Logger::WriteText(file, "Last received packet: unavailable (none captured or snapshot busy).\r\n");
        SetLastError(error);
        return;
    }
    __try {
        WriteSnapshot(file, *snapshot, repeatPayload);
    }
    __finally {
        g_snapshots.Unlock(snapshot);
        SetLastError(error);
    }
}
} // namespace PacketDiagnostics
