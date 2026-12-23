#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace PacketDiagnostics {
constexpr size_t kMaximumPacketBytes = 0xFFFF;

enum class CaptureStatus { Complete, NullPacket, InvalidBounds, Unreadable };

struct PacketSnapshot {
    uint32_t sequence = 0;
    uint32_t tick = 0;
    uint32_t threadId = 0;
    uintptr_t packetAddress = 0;
    size_t bufferSize = 0;
    size_t packetLength = 0;
    size_t startOffset = 0;
    size_t capturedBytes = 0;
    uint16_t opcode = 0;
    bool hasOpcode = false;
    CaptureStatus status = CaptureStatus::Unreadable;
    unsigned char bytes[kMaximumPacketBytes]{};
};

// 写入备用槽完成后才发布，异常发生在复制过程中时仍可读取上一份完整快照。
class PacketSnapshotStore {
public:
    PacketSnapshot* BeginWrite() {
        bool expected = false;
        if (!writing_.compare_exchange_strong(expected, true, std::memory_order_acquire)) {
            return nullptr;
        }
        const int current = published_.load(std::memory_order_acquire);
        writeIndex_ = current == 0 ? 1 : 0;
        int available = 0;
        if (!slots_[writeIndex_].access.compare_exchange_strong(
                available, -1, std::memory_order_acquire)) {
            writing_.store(false, std::memory_order_release);
            return nullptr;
        }
        return &slots_[writeIndex_].snapshot;
    }

    void Publish() {
        slots_[writeIndex_].access.store(0, std::memory_order_release);
        published_.store(writeIndex_, std::memory_order_release);
        writing_.store(false, std::memory_order_release);
    }

    const PacketSnapshot* LockLatest() {
        // 不等待收包线程，避免它正停在异常分发器中时互相阻塞。
        for (int attempt = 0; attempt < 3; ++attempt) {
            const int index = published_.load(std::memory_order_acquire);
            if (index < 0) {
                return nullptr;
            }
            int available = 0;
            if (slots_[index].access.compare_exchange_strong(
                    available, 1, std::memory_order_acquire)) {
                if (published_.load(std::memory_order_acquire) == index) {
                    return &slots_[index].snapshot;
                }
                slots_[index].access.store(0, std::memory_order_release);
            }
        }
        return nullptr;
    }

    void Unlock(const PacketSnapshot* snapshot) {
        const int index = snapshot == &slots_[0].snapshot ? 0 : 1;
        slots_[index].access.store(0, std::memory_order_release);
    }

private:
    struct Slot {
        std::atomic<int> access{0};
        PacketSnapshot snapshot;
    };
    Slot slots_[2];
    std::atomic<bool> writing_{false};
    std::atomic<int> published_{-1};
    int writeIndex_ = 0;
};
} // namespace PacketDiagnostics
