#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace ob {

enum class Side : std::uint8_t { buy, sell };
enum class Action : std::uint8_t { ignore, add, execute, cancel, remove, replace };

struct Event {
    std::uint64_t timestamp{}, id{}, replacement{}, stock{};
    std::uint32_t price{}, quantity{};
    std::uint16_t symbol{};
    Side side{};
    Action action{};
    char type{}, code{};
};

enum class Decode { ok, short_frame, invalid };

constexpr std::size_t payload_size(char type) noexcept {
    switch (type) {
    case 'S': return 12;
    case 'R': return 39;
    case 'H': return 25;
    case 'h': return 21;
    case 'Y': return 20;
    case 'L': return 26;
    case 'V': return 35;
    case 'W': return 12;
    case 'K': return 28;
    case 'J': return 35;
    case 'A': return 36;
    case 'F': return 40;
    case 'E': return 31;
    case 'C': return 36;
    case 'X': return 23;
    case 'D': return 19;
    case 'U': return 35;
    case 'P': return 44;
    case 'Q': return 40;
    case 'B': return 19;
    case 'I': return 50;
    case 'N': return 20;
    case 'O': return 48;
    default: return 0;
    }
}

template <std::size_t Bytes>
constexpr std::uint64_t big_endian(const std::byte* bytes) noexcept {
    static_assert(Bytes <= 8);
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < Bytes; ++i) {
        result = (result << 8) | std::to_integer<unsigned>(bytes[i]);
    }
    return result;
}

inline Decode decode(std::span<const std::byte> payload, Event& destination) noexcept {
    if (payload.empty()) return Decode::invalid;
    const auto* bytes = payload.data();
    Event event{};
    event.type = static_cast<char>(bytes[0]);
    if (payload.size() != payload_size(event.type)) return Decode::invalid;
    event.symbol = static_cast<std::uint16_t>(big_endian<2>(bytes + 1));
    event.timestamp = big_endian<6>(bytes + 5);
    switch (event.type) {
    case 'R':
        event.stock = big_endian<8>(bytes + 11);
        break;
    case 'S':
        event.code = static_cast<char>(bytes[11]);
        switch (event.code) {
        case 'O': case 'S': case 'Q': case 'M': case 'E': case 'C': break;
        default: return Decode::invalid;
        }
        break;
    case 'W':
        event.code = static_cast<char>(bytes[11]);
        break;
    case 'H':
        event.code = static_cast<char>(bytes[19]);
        break;
    case 'h':
        if (bytes[19] == std::byte{'Q'}) event.code = static_cast<char>(bytes[20]);
        break;
    case 'A': case 'F':
        event.action = Action::add;
        if (bytes[19] != std::byte{'B'} && bytes[19] != std::byte{'S'}) return Decode::invalid;
        event.side = bytes[19] == std::byte{'B'} ? Side::buy : Side::sell;
        event.price = static_cast<std::uint32_t>(big_endian<4>(bytes + 32));
        event.quantity = static_cast<std::uint32_t>(big_endian<4>(bytes + 20));
        break;
    case 'E': case 'C': case 'X':
        event.action = event.type == 'X' ? Action::cancel : Action::execute;
        event.quantity = static_cast<std::uint32_t>(big_endian<4>(bytes + 19));
        break;
    case 'D':
        event.action = Action::remove;
        break;
    case 'U':
        event.action = Action::replace;
        event.replacement = big_endian<8>(bytes + 19);
        event.quantity = static_cast<std::uint32_t>(big_endian<4>(bytes + 27));
        event.price = static_cast<std::uint32_t>(big_endian<4>(bytes + 31));
        break;
    default:
        break;
    }
    if (event.action != Action::ignore) event.id = big_endian<8>(bytes + 11);
    destination = event;
    return Decode::ok;
}

// A failed decode leaves both the input cursor and destination untouched.
inline Decode next_frame(std::span<const std::byte>& input, Event& event) noexcept {
    if (input.size() < 2) return Decode::short_frame;
    const auto size = big_endian<2>(input.data());
    if (size == 0 || size > 50) return Decode::invalid;
    if (input.size() < size + 2) return Decode::short_frame;
    const auto status = decode(input.subspan(2, size), event);
    if (status == Decode::ok) input = input.subspan(size + 2);
    return status;
}

enum class Sequence { accepted, duplicate, gap, exhausted };

class SequenceGate {
public:
    explicit SequenceGate(std::uint64_t first = 1) noexcept : expected_(first) {}
    Sequence accept(std::uint64_t sequence) noexcept {
        if (exhausted_) return Sequence::exhausted;
        if (sequence < expected_) return Sequence::duplicate;
        if (sequence > expected_) return Sequence::gap;
        if (expected_ == UINT64_MAX) exhausted_ = true;
        else ++expected_;
        return Sequence::accepted;
    }
    [[nodiscard]] std::uint64_t expected() const noexcept { return expected_; }

private:
    std::uint64_t expected_;
    bool exhausted_{};
};

} // namespace ob
