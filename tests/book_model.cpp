#include "ob/book.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <random>
#include <set>
#include <tuple>
#include <vector>

namespace {

using namespace ob;

constexpr Limits limits{24, 12, 2, 4};
constexpr std::array sides{Side::buy, Side::sell};
constexpr std::array<std::uint32_t, 8> prices{0, 1, 2, 3, 4, 5, UINT32_MAX - 1, UINT32_MAX};

struct Resting {
    std::uint64_t id;
    std::uint32_t price, quantity, owner;
    std::uint16_t symbol;
    Side side;
};

// Keep one vector in arrival order. Copy and validate the proposed state before
// committing, using no pooled indices, hash probing, or incremental level counts.
Status model_apply(std::vector<Resting>& state, const Event& event, std::uint32_t owner, Layout layout) {
    auto next = state;
    const auto by_id = [&](std::uint64_t id) {
        return std::ranges::find(next, id, &Resting::id);
    };
    const auto old = by_id(event.id);
    if (event.action == Action::add) {
        if (!event.quantity || event.symbol >= limits.symbols) return Status::invalid;
        if (old != next.end()) return Status::duplicate;
        next.push_back({event.id, event.price, event.quantity, owner, event.symbol, event.side});
    } else {
        if (old == next.end()) return Status::missing;
        if (old->symbol != event.symbol) return Status::invalid;
        if (event.action == Action::replace) {
            if (!event.quantity) return Status::invalid;
            if (by_id(event.replacement) != next.end()) return Status::duplicate;
            const Resting replacement{event.replacement, event.price, event.quantity,
                                      old->owner, old->symbol, old->side};
            next.erase(old);
            next.push_back(replacement);
        } else if (event.action == Action::remove || event.quantity == old->quantity) {
            next.erase(old);
        } else {
            if (!event.quantity || event.quantity > old->quantity) return Status::invalid;
            old->quantity -= event.quantity;
        }
    }

    std::set<std::tuple<std::uint16_t, Side, std::uint32_t>> levels;
    std::array<std::array<unsigned, 2>, limits.symbols> depth{};
    for (const auto& order : next) {
        if (levels.emplace(order.symbol, order.side, order.price).second &&
            ++depth[order.symbol][static_cast<unsigned>(order.side)] > limits.levels_per_side &&
            layout == Layout::array) {
            return Status::capacity;
        }
    }
    if (next.size() > limits.orders || levels.size() > limits.levels) return Status::capacity;
    state.swap(next);
    return Status::ok;
}

void check_state(const Book& book, const std::vector<Resting>& model) {
    ASSERT_EQ(book.size(), model.size());
    for (std::uint64_t id = 1; id <= 32; ++id) {
        EXPECT_EQ(book.find(id) != nullptr, std::ranges::find(model, id, &Resting::id) != model.end());
    }

    std::size_t level_count = 0;
    for (std::uint16_t symbol = 0; symbol < limits.symbols; ++symbol) {
        for (const auto side : sides) {
            std::vector<const Level*> actual;
            book.for_levels(symbol, side, [&](const Level& level) {
                actual.push_back(&level);
                return actual.size() <= limits.levels;
            });
            level_count += actual.size();
            std::size_t position = 0;
            for (std::size_t i = 0; i < prices.size(); ++i) {
                const auto price = prices[side == Side::buy ? prices.size() - 1 - i : i];
                std::vector<const Resting*> expected;
                for (const auto& order : model) {
                    if (order.symbol == symbol && order.side == side && order.price == price) {
                        expected.push_back(&order);
                    }
                }
                if (expected.empty()) {
                    EXPECT_EQ(book.at(symbol, side, price), nullptr);
                    continue;
                }
                ASSERT_LT(position, actual.size());
                const auto* level = actual[position++];
                EXPECT_EQ(level, book.at(symbol, side, price));
                EXPECT_EQ(level->price, price);
                EXPECT_EQ(level->side, side);
                EXPECT_EQ(level->symbol, symbol);
                std::uint64_t quantity = 0;
                Index previous = 0;
                auto index = level->head;
                for (const auto* expected_order : expected) {
                    ASSERT_GT(index, 0U);
                    ASSERT_LE(index, limits.orders);
                    const auto& order = book.order(index);
                    EXPECT_EQ(order.id, expected_order->id);
                    EXPECT_EQ(order.quantity, expected_order->quantity);
                    EXPECT_EQ(order.owner, expected_order->owner);
                    EXPECT_EQ(order.previous, previous);
                    ASSERT_LE(order.level, limits.levels);
                    EXPECT_EQ(&book.level(order.level), level);
                    EXPECT_EQ(book.find(expected_order->id), &order);
                    quantity += expected_order->quantity;
                    previous = index;
                    index = order.next;
                }
                EXPECT_EQ(index, 0U);
                EXPECT_EQ(level->tail, previous);
                EXPECT_EQ(level->quantity, quantity);
            }
            EXPECT_EQ(position, actual.size());
            EXPECT_EQ(book.best(symbol, side), actual.empty() ? nullptr : actual.front());
        }
    }
    EXPECT_EQ(book.level_count(), level_count);
}

class BookModel : public testing::TestWithParam<Layout> {};

TEST_P(BookModel, MixedMutationsMatchAnIndependentModelAfterEveryOperation) {
    constexpr std::array actions{Action::add, Action::add, Action::add, Action::cancel,
                                 Action::execute, Action::remove, Action::replace};
    for (const auto seed : {7U, 18U, 293U, 8080U}) {
        Book book(GetParam(), limits);
        std::vector<Resting> model;
        std::mt19937 rng(seed);
        for (unsigned step = 0; step < 2000; ++step) {
            SCOPED_TRACE(testing::Message() << "seed=" << seed << " step=" << step);
            Event event{.id = 1 + rng() % 32, .replacement = 1 + rng() % 32,
                        .price = prices[rng() % prices.size()],
                        .quantity = rng() % 4 == 0 ? UINT32_MAX : static_cast<std::uint32_t>(rng() % 8),
                        .symbol = static_cast<std::uint16_t>(rng() % limits.symbols),
                        .side = sides[rng() % sides.size()], .action = actions[rng() % actions.size()]};
            if (!model.empty() && event.action != Action::add && rng() % 4 != 0) {
                const auto& order = model[rng() % model.size()];
                event.id = order.id;
                if (rng() % 5 != 0) event.symbol = order.symbol;
                if (rng() % 4 == 0) event.quantity = order.quantity;
            }
            const auto owner = static_cast<std::uint32_t>(1 + rng() % 7);
            const auto expected = model_apply(model, event, owner, GetParam());
            const auto actual = event.action == Action::add
                ? book.add(event.symbol, event.side, event.id, event.price, event.quantity, owner)
                : book.apply(event);
            ASSERT_EQ(actual, expected);
            ASSERT_NO_FATAL_FAILURE(check_state(book, model));
        }
    }
}

INSTANTIATE_TEST_SUITE_P(BothBooks, BookModel, testing::Values(Layout::array, Layout::tree),
                         [](const testing::TestParamInfo<Layout>& parameter) {
                             return parameter.param == Layout::array ? "Array" : "Tree";
                         });

} // namespace
