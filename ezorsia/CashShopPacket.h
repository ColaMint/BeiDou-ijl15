#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace CashShopPacket {
constexpr uint16_t kCharacter = 0x169;
constexpr uint16_t kShop = 0x16A;
constexpr uint16_t kLegacy = 0x7F;

// Only the immediately following packet on the same socket can complete a pair.
template<class Packet>
class Receiver {
    std::unique_ptr<Packet> pending_;
    void* socket_ = nullptr;
    uint32_t received_ = 0;
    Packet* shop_ = nullptr;
    Packet* character_ = nullptr;

    struct Binding {
        Receiver& receiver;
        Packet* previousShop;
        Packet* previousCharacter;
        ~Binding() {
            receiver.shop_ = previousShop;
            receiver.character_ = previousCharacter;
        }
    };

public:
    Packet* CharacterSource(Packet* original) const {
        return shop_ && original == shop_ ? character_ : original;
    }

    enum class Result { Pass, Handled, Invalid };

    template<class Dispatch>
    Result Process(void* socket, uint16_t opcode, Packet& packet, uint32_t now, Dispatch dispatch) {
        auto character = std::move(pending_);
        if (opcode != kCharacter && opcode != kShop) return Result::Pass;

        const auto offset = packet.GetOffset();
        const auto length = packet.GetLength();
        if (length > packet.GetBufferSize() || offset > length || length - offset < 2)
            return Result::Invalid;
        const auto payload = length - offset - 2;
        const auto* data = packet.GetBufferData() + offset + 2;
        if (opcode == kCharacter) {
            // Full CharacterData begins with the all-fields mask and a flag.
            if (payload < 9 + 4 + 13) return Result::Invalid;
            for (int i = 0; i < 8; ++i)
                if (data[i] != 0xFF) return Result::Invalid;
            auto copy = std::make_unique<Packet>();
            copy->CopyForDispatch(packet, kCharacter);
            copy->SetOffset(offset + 2);
            pending_ = std::move(copy);
            socket_ = socket;
            received_ = now;
            return Result::Handled;
        }

        // flag + account string + reserved int + item count + fixed tables + footer
        constexpr std::size_t minimum = 1 + 2 + 4 + 2 + 121 + 8 * 2 * 5 * 12 + 11;
        if (!character || socket_ != socket || now - received_ > 10000 ||
            payload < minimum || data[0] != 1 ||
            static_cast<std::size_t>(data[1] | (data[2] << 8)) > payload - minimum)
            return Result::Invalid;

        // Dispatch a private copy through v83's original stage handler. Its cursor
        // stays at the account flag while the separate character buffer is read.
        Packet shop;
        shop.CopyForDispatch(packet, kLegacy);
        Binding restore{*this, shop_, character_};
        shop_ = &shop;
        character_ = character.get();
        dispatch(&shop);
        return Result::Handled;
    }
};
} // namespace CashShopPacket
