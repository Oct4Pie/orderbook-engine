#pragma once

#include "ob/book.hpp"

#include <algorithm>
#include <type_traits>

namespace ob {

enum class Kind { limit, market, ioc, fok };
enum class Outcome { filled, resting, canceled, self_trade, rejected, capacity };

struct Command {
    std::uint64_t id{};
    std::uint32_t owner{}, price{}, quantity{};
    Side side{};
    Kind kind{};
};

struct Trade {
    std::uint64_t maker{}, taker{};
    std::uint32_t price{}, quantity{};
};

struct MatchResult {
    Outcome outcome{};
    std::uint32_t filled{}, remaining{};
};

class Matcher {
public:
    explicit Matcher(Layout layout, Limits limits = {100'000, 20'000, 1, 20'000})
        : book_(layout, limits) {}

    template <class Emit>
    MatchResult submit(const Command& command, Emit&& emit) noexcept {
        static_assert(std::is_nothrow_invocable_v<Emit&, const Trade&>);
        if (!command.id || !command.owner || !command.quantity || book_.find(command.id) ||
            (command.side != Side::buy && command.side != Side::sell) ||
            (command.kind != Kind::limit && command.kind != Kind::market &&
             command.kind != Kind::ioc && command.kind != Kind::fok) ||
            (command.kind == Kind::market ? command.price != 0 : command.price == 0)) {
            return {Outcome::rejected, 0, command.quantity};
        }
        const auto opposite = command.side == Side::buy ? Side::sell : Side::buy;
        if (command.kind == Kind::fok && !can_fill(command, opposite)) {
            return {Outcome::canceled, 0, command.quantity};
        }
        auto remaining = command.quantity;
        while (remaining) {
            const auto* level = book_.best(0, opposite);
            if (!level || !crosses(command, level->price)) break;
            const auto& maker = book_.order(level->head);
            if (command.owner == maker.owner) {
                return {Outcome::self_trade, command.quantity - remaining, remaining};
            }
            const Trade trade{maker.id, command.id, level->price, std::min(remaining, maker.quantity)};
            book_.reduce(0, trade.maker, trade.quantity);
            remaining -= trade.quantity;
            emit(trade);
        }
        auto outcome = Outcome::filled;
        if (remaining) {
            outcome = Outcome::canceled;
            if (command.kind == Kind::limit) {
                const auto status = book_.add(0, command.side, command.id, command.price,
                                              remaining, command.owner);
                outcome = status == Status::ok ? Outcome::resting : Outcome::capacity;
            }
        }
        return {outcome, command.quantity - remaining, remaining};
    }

    Status cancel(std::uint64_t id, std::uint32_t owner) noexcept {
        const auto* order = book_.find(id);
        if (!order) return Status::missing;
        return order->owner == owner ? book_.remove(0, id) : Status::invalid;
    }

    [[nodiscard]] const Book& book() const noexcept { return book_; }

private:
    enum class Scan { searching, blocked, complete };
    Book book_;

    static bool crosses(const Command& command, std::uint32_t price) noexcept {
        return command.kind == Kind::market ||
               (command.side == Side::buy ? command.price >= price : command.price <= price);
    }

    bool can_fill(const Command& command, Side opposite) const noexcept {
        auto needed = command.quantity;
        auto scan = Scan::searching;
        book_.for_levels(0, opposite, [&](const Level& level) {
            if (scan != Scan::searching) return false;
            if (!crosses(command, level.price)) return false;
            for (auto index = level.head; index; index = book_.order(index).next) {
                const auto& maker = book_.order(index);
                if (maker.owner == command.owner) {
                    scan = Scan::blocked;
                    return false;
                }
                if (maker.quantity >= needed) {
                    scan = Scan::complete;
                    return false;
                }
                needed -= maker.quantity;
            }
            return true;
        });
        return scan == Scan::complete;
    }
};

} // namespace ob
