#pragma once

#include "ob/book.hpp"

namespace ob {

struct Snapshot {
    std::uint64_t orders{}, levels{}, hash{14695981039346656037ULL};
};

inline Snapshot snapshot(const Book& book) {
    Snapshot result{book.size(), book.level_count()};
    const auto mix = [&](std::uint64_t word) { result.hash = (result.hash ^ word) * 1099511628211ULL; };
    for (std::uint32_t symbol = 0; symbol <= UINT16_MAX; ++symbol) {
        for (const auto side : {Side::buy, Side::sell}) {
            book.for_levels(static_cast<std::uint16_t>(symbol), side, [&](const Level& level) {
                for (auto index = level.head; index; index = book.order(index).next) {
                    const auto& order = book.order(index);
                    mix((std::uint64_t{symbol} << 33) |
                        (static_cast<std::uint64_t>(side) << 32) | level.price);
                    mix(order.id);
                    mix(order.quantity);
                }
                return true;
            });
        }
    }
    return result;
}

} // namespace ob
