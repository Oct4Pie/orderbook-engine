#pragma once

#include "ob/book.hpp"

#include <array>
#include <cstdlib>
#include <random>
#include <vector>

namespace ob::bench {

// One busy symbol, resting bid levels spaced one cent apart. Mix existing-level
// queue activity with new-price creation/removal throughout the ladder.
class Workload {
public:
    explicit Workload(std::uint32_t depth, std::uint32_t cycles = 4096)
        : depth_(depth) {
        std::mt19937 random(90);
        bytes_.reserve(static_cast<std::size_t>(cycles) * 7 * 42);
        for (std::uint32_t i = 0; i < cycles; ++i) {
            const auto at = price(static_cast<std::uint32_t>(random()) % depth);
            const auto id = std::uint64_t{depth} + 1 + std::uint64_t{i % 4096} * 2;
            add('A', id, at + 25, 100);
            frame('E', id);
            append(10, 4);
            append(i, 8);
            frame('X', id);
            append(20, 4);
            frame('U', id);
            append(id + 1, 8);
            append(60, 4);
            append(at + 50, 4);
            frame('D', id + 1);
            add('F', id, at, 100);
            frame('D', id);
        }
    }

    [[nodiscard]] Limits limits() const noexcept {
        return {depth_ + 4, depth_ + 4, 1, depth_ + 4};
    }

    void seed(Book& book) const {
        for (std::uint32_t i = 0; i < depth_; ++i) {
            if (book.add(0, Side::buy, std::uint64_t{i} + 1, price(i), 100) != Status::ok) std::abort();
        }
    }

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return bytes_; }

private:
    std::uint32_t depth_;
    std::vector<std::byte> bytes_;

    static std::uint32_t price(std::uint32_t level) noexcept { return 1'000'000 + 100 * level; }

    void append(std::uint64_t value, unsigned size) {
        for (unsigned i = size; i > 0; --i) {
            bytes_.push_back(static_cast<std::byte>((value >> (8 * (i - 1))) & 255));
        }
    }

    void frame(char type, std::uint64_t id) {
        append(payload_size(type), 2);
        append(static_cast<unsigned char>(type), 1);
        append(0, 8); // Locate, tracking number and first four timestamp bytes.
        append(0, 2);
        append(id, 8);
    }

    void add(char type, std::uint64_t id, std::uint32_t at, std::uint32_t quantity) {
        frame(type, id);
        append('B', 1);
        append(quantity, 4);
        append(0, 8);
        append(at, 4);
        if (type == 'F') append(0, 4);
    }
};

template <bool Apply>
inline void next(std::span<const std::byte>& input, Event& event, Book* book) {
    if (next_frame(input, event) != Decode::ok) std::abort();
    if constexpr (Apply) {
        if (book->apply(event) != Status::ok) std::abort();
    }
}

} // namespace ob::bench
