#include "../ezorsia/PacketSnapshot.h"

#include <cassert>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using PacketDiagnostics::PacketSnapshotStore;

int main() {
    auto store = std::make_unique<PacketSnapshotStore>();
    assert(store->LockLatest() == nullptr);

    auto* first = store->BeginWrite();
    assert(first);
    first->sequence = 1;
    first->capturedBytes = PacketDiagnostics::kMaximumPacketBytes;
    std::memset(first->bytes, 0xA5, first->capturedBytes);
    store->Publish();

    // 复制下一包时发生异常，读取者仍能取得上一包，不等待写入完成。
    auto* second = store->BeginWrite();
    assert(second && second != first);
    second->sequence = 2;
    const auto* pinned = store->LockLatest();
    assert(pinned && pinned->sequence == 1);
    assert(pinned->bytes[PacketDiagnostics::kMaximumPacketBytes - 1] == 0xA5);
    assert(store->BeginWrite() == nullptr);
    store->Publish();

    // 日志持有旧槽时不能覆盖它，最新槽仍可单独读取。
    assert(store->BeginWrite() == nullptr);
    const auto* latest = store->LockLatest();
    assert(latest && latest->sequence == 2);
    store->Unlock(latest);
    store->Unlock(pinned);
    assert(store->BeginWrite());
    store->Publish();

    auto concurrent = std::make_unique<PacketSnapshotStore>();
    std::atomic<bool> finished{false};
    std::atomic<uint32_t> sequence{0};
    std::vector<std::thread> writers;
    for (int thread = 0; thread < 2; ++thread) {
        writers.emplace_back([&] {
            for (int index = 0; index < 20000; ++index) {
                auto* snapshot = concurrent->BeginWrite();
                if (!snapshot) {
                    std::this_thread::yield();
                    continue;
                }
                snapshot->sequence = sequence.fetch_add(1) + 1;
                snapshot->capturedBytes = 1024;
                std::memset(snapshot->bytes, snapshot->sequence & 0xFF, snapshot->capturedBytes);
                concurrent->Publish();
            }
        });
    }
    std::thread reader([&] {
        while (!finished.load()) {
            const auto* snapshot = concurrent->LockLatest();
            if (!snapshot) {
                std::this_thread::yield();
                continue;
            }
            for (size_t index = 0; index < snapshot->capturedBytes; ++index) {
                assert(snapshot->bytes[index] == (snapshot->sequence & 0xFF));
            }
            concurrent->Unlock(snapshot);
        }
    });
    for (auto& writer : writers) {
        writer.join();
    }
    finished.store(true);
    reader.join();
    assert(sequence.load() > 0);
}
