#include "ob/match.hpp"
#include "ob/ring.hpp"
#include "ob/snapshot.hpp"
#include "ob/strategy.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

namespace {

using namespace ob;

constexpr Limits small{128, 128, 4, 128};

template <std::size_t Bytes> void put(std::byte *target, std::uint64_t value) {
  for (std::size_t i = 0; i < Bytes; ++i) {
    target[Bytes - 1 - i] = static_cast<std::byte>(value & 0xff);
    value >>= 8;
  }
}

TEST(ITCH, AddFrameAndEveryTruncation) {
  std::array<std::byte, 42> bytes{};
  put<2>(bytes.data(), 40);
  auto *body = bytes.data() + 2;
  body[0] = std::byte{'F'};
  put<2>(body + 1, 65500);
  put<6>(body + 5, 0x010203040506ULL);
  put<8>(body + 11, 0xf0a1b2c3d4e5f607ULL);
  body[19] = std::byte{'S'};
  put<4>(body + 20, 0xfefdfcfb);
  put<4>(body + 32, 77);
  for (std::size_t n = 0; n < bytes.size(); ++n) {
    std::span<const std::byte> truncated(bytes.data(), n);
    Event event{.id = 41};
    EXPECT_EQ(next_frame(truncated, event), Decode::short_frame);
    EXPECT_EQ(truncated.size(), n);
    EXPECT_EQ(event.id, 41U);
  }
  std::span<const std::byte> cursor(bytes);
  Event event;
  ASSERT_EQ(next_frame(cursor, event), Decode::ok);
  EXPECT_TRUE(cursor.empty());
  EXPECT_EQ(event.action, Action::add);
  EXPECT_EQ(event.side, Side::sell);
  EXPECT_EQ(event.symbol, 65500);
  EXPECT_EQ(event.timestamp, 0x010203040506ULL);
  EXPECT_EQ(event.id, 0xf0a1b2c3d4e5f607ULL);
  EXPECT_EQ(event.quantity, 0xfefdfcfbU);
  EXPECT_EQ(event.price, 77U);
  body[19] = std::byte{'?'};
  EXPECT_EQ(decode(std::span(bytes).subspan(2), event), Decode::invalid);
  body[0] = std::byte{'U'};
  EXPECT_EQ(decode(std::span(bytes).subspan(2), event), Decode::invalid);
  body[0] = std::byte{'?'};
  EXPECT_EQ(decode(std::span(bytes).subspan(2), event), Decode::invalid);
  put<2>(bytes.data(), 0);
  cursor = bytes;
  EXPECT_EQ(next_frame(cursor, event), Decode::invalid);
  put<2>(bytes.data(), 65535);
  EXPECT_EQ(next_frame(cursor, event), Decode::invalid);
}

TEST(ITCH, ReplacementAndExecutionFields) {
  std::array<std::byte, 36> body{};
  body[0] = std::byte{'U'};
  put<8>(body.data() + 11, 1);
  put<8>(body.data() + 19, 2);
  put<4>(body.data() + 27, 300);
  put<4>(body.data() + 31, 46000);
  Event event;
  ASSERT_EQ(decode(std::span(body).first(35), event), Decode::ok);
  EXPECT_EQ(event.action, Action::replace);
  EXPECT_EQ(event.id, 1U);
  EXPECT_EQ(event.replacement, 2U);
  EXPECT_EQ(event.quantity, 300U);
  EXPECT_EQ(event.price, 46000U);
  body[0] = std::byte{'C'};
  put<4>(body.data() + 19, 100);
  ASSERT_EQ(decode(body, event), Decode::ok);
  EXPECT_EQ(event.action, Action::execute);
  EXPECT_EQ(event.quantity, 100U);
}

TEST(Sequence, GapsDuplicatesAndExhaustion) {
  SequenceGate gate(UINT64_MAX - 1);
  EXPECT_EQ(gate.accept(UINT64_MAX), Sequence::gap);
  EXPECT_EQ(gate.accept(UINT64_MAX - 1), Sequence::accepted);
  EXPECT_EQ(gate.accept(UINT64_MAX - 1), Sequence::duplicate);
  EXPECT_EQ(gate.accept(UINT64_MAX), Sequence::accepted);
  EXPECT_EQ(gate.accept(0), Sequence::exhausted);
}

TEST(Ring, WrapAndTwoThreadOrdering) {
  Ring<int, 2> tiny;
  int out{};
  EXPECT_FALSE(tiny.pop(out));
  EXPECT_TRUE(tiny.push(1));
  EXPECT_TRUE(tiny.push(2));
  EXPECT_FALSE(tiny.push(3));
  EXPECT_TRUE(tiny.pop(out));
  EXPECT_EQ(out, 1);
  EXPECT_TRUE(tiny.push(3));
  EXPECT_TRUE(tiny.pop(out));
  EXPECT_EQ(out, 2);
  EXPECT_TRUE(tiny.pop(out));
  EXPECT_EQ(out, 3);
  EXPECT_FALSE(tiny.pop(out));

  Ring<std::uint64_t, 64> ring;
  constexpr std::uint64_t count = 250'000;
  std::jthread producer([&] {
    for (std::uint64_t i = 0; i < count; ++i) {
      while (!ring.push(i))
        std::this_thread::yield();
    }
  });
  for (std::uint64_t i = 0; i < count; ++i) {
    std::uint64_t value;
    while (!ring.pop(value))
      std::this_thread::yield();
    EXPECT_EQ(i, value);
  }
}

class LayoutTest : public testing::TestWithParam<Layout> {};

TEST_P(LayoutTest, FifoAfterCancelAndReplace) {
  Book book(GetParam(), small);
  ASSERT_EQ(book.add(1, Side::buy, 11, 101, 50), Status::ok);
  ASSERT_EQ(book.add(1, Side::buy, 12, 101, 40), Status::ok);
  ASSERT_EQ(book.add(2, Side::buy, 13, 103, 60), Status::ok);
  EXPECT_EQ(book.best(1, Side::buy)->quantity, 90U);
  EXPECT_EQ(book.best(2, Side::buy)->price, 103U);
  EXPECT_EQ(book.add(2, Side::sell, 11, 102, 10), Status::duplicate);
  EXPECT_EQ(book.reduce(2, 11, 10), Status::invalid);
  EXPECT_EQ(book.reduce(1, 11, 51), Status::invalid);
  ASSERT_EQ(book.reduce(1, 11, 20), Status::ok);
  EXPECT_EQ(book.best(1, Side::buy)->quantity, 70U);
  EXPECT_EQ(book.size(), 3U);
  ASSERT_EQ(book.replace({.id = 11,
                          .replacement = 14,
                          .price = 101,
                          .quantity = 20,
                          .symbol = 1}),
            Status::ok);
  const auto *level = book.best(1, Side::buy);
  EXPECT_EQ(book.order(level->head).id, 12U);
  EXPECT_EQ(book.order(level->tail).id, 14U);
  EXPECT_EQ(level->quantity, 60U);
  EXPECT_EQ(book.find(11), nullptr);
  EXPECT_EQ(book.remove(1, 14), Status::ok);
  EXPECT_EQ(book.reduce(1, 12, 40), Status::ok);
  EXPECT_EQ(book.best(1, Side::buy), nullptr);
  EXPECT_EQ(book.remove(2, 14), Status::missing);
}

TEST_P(LayoutTest, InvalidSideRejectsLookup) {
  Book book(GetParam(), {8, 8, 2, 8});
  ASSERT_EQ(book.add(1, Side::buy, 1, 100, 10), Status::ok);
  const auto invalid = static_cast<Side>(2);
  EXPECT_EQ(book.best(0, invalid), nullptr);
  EXPECT_EQ(book.at(0, invalid, 100), nullptr);
  book.for_levels(0, invalid, [](const Level &) {
    ADD_FAILURE() << "invalid side visited a valid lane";
    return false;
  });
}

TEST_P(LayoutTest, ReplacementIsAtomicAtCapacity) {
  Book book(GetParam(), {2, 1, 1, 1});
  ASSERT_EQ(book.add(0, Side::buy, 1, 10, 1), Status::ok);
  ASSERT_EQ(book.add(0, Side::buy, 2, 10, 1), Status::ok);
  EXPECT_EQ(book.add(0, Side::sell, 3, 10, 1), Status::capacity);
  const Event change{.id = 1, .replacement = 3, .price = 20, .quantity = 1};
  EXPECT_EQ(book.replace(change), Status::capacity);
  EXPECT_NE(book.find(1), nullptr);
  EXPECT_EQ(book.find(3), nullptr);
  EXPECT_EQ(
      book.replace({.id = 1, .replacement = 2, .price = 20, .quantity = 1}),
      Status::duplicate);
  ASSERT_EQ(book.remove(0, 2), Status::ok);
  ASSERT_EQ(book.replace(change), Status::ok);
  EXPECT_EQ(book.best(0, Side::buy)->price, 20U);
}

TEST_P(LayoutTest, LevelRemovalKeepsOrderReferences) {
  Book book(GetParam(), small);
  std::vector<std::uint32_t> prices(127);
  std::iota(prices.begin(), prices.end(), 1);
  std::mt19937 rng(27);
  std::shuffle(prices.begin(), prices.end(), rng);
  for (const auto price : prices) {
    ASSERT_EQ(book.add(0, Side::sell, std::uint64_t{price} << 32, price, price),
              Status::ok);
  }
  std::shuffle(prices.begin(), prices.end(), rng);
  for (const auto price : prices) {
    ASSERT_EQ(book.remove(0, std::uint64_t{price} << 32), Status::ok);
    std::uint32_t previous = 0;
    unsigned count = 0;
    book.for_levels(0, Side::sell, [&](const Level &level) {
      EXPECT_GT(level.price, previous);
      EXPECT_EQ(book.order(level.head).id, std::uint64_t{level.price} << 32);
      EXPECT_EQ(book.find(book.order(level.head).id), &book.order(level.head));
      EXPECT_EQ(level.quantity, level.price);
      previous = level.price;
      ++count;
      return true;
    });
    EXPECT_EQ(count, book.size());
  }
  EXPECT_EQ(book.best(0, Side::sell), nullptr);
}

TEST_P(LayoutTest, MatchTypesSelfTradeAndPriceTime) {
  Matcher engine(GetParam(), small);
  std::array<Trade, 16> trades{};
  std::size_t count = 0;
  auto emit = [&](const Trade &trade) noexcept { trades[count++] = trade; };
  EXPECT_EQ(
      engine.submit({1, 2, 102, 11, Side::sell, Kind::limit}, emit).outcome,
      Outcome::resting);
  EXPECT_EQ(
      engine.submit({2, 3, 100, 7, Side::sell, Kind::limit}, emit).outcome,
      Outcome::resting);
  EXPECT_EQ(
      engine.submit({3, 1, 100, 8, Side::sell, Kind::limit}, emit).outcome,
      Outcome::resting);
  EXPECT_EQ(
      engine.submit({4, 3, 101, 9, Side::sell, Kind::limit}, emit).outcome,
      Outcome::resting);
  const auto hash = snapshot(engine.book()).hash;
  EXPECT_EQ(engine.submit({5, 1, 102, 8, Side::buy, Kind::fok}, emit).outcome,
            Outcome::canceled);
  EXPECT_EQ(engine.submit({6, 9, 99, 1, Side::buy, Kind::fok}, emit).outcome,
            Outcome::canceled);
  EXPECT_EQ(count, 0U);
  EXPECT_EQ(snapshot(engine.book()).hash, hash);
  const auto stopped =
      engine.submit({7, 1, 0, 15, Side::buy, Kind::market}, emit);
  EXPECT_EQ(stopped.outcome, Outcome::self_trade);
  EXPECT_EQ(stopped.filled, 7U);
  EXPECT_EQ(stopped.remaining, 8U);
  EXPECT_EQ(trades[0].maker, 2U);
  EXPECT_EQ(engine.cancel(3, 2), Status::invalid);
  const auto filled =
      engine.submit({8, 9, 101, 17, Side::buy, Kind::fok}, emit);
  EXPECT_EQ(filled.outcome, Outcome::filled);
  EXPECT_EQ(filled.filled, 17U);
  EXPECT_EQ(trades[1].maker, 3U);
  EXPECT_EQ(trades[2].maker, 4U);
  EXPECT_EQ(trades[2].price, 101U);
  const auto ioc = engine.submit({9, 9, 102, 12, Side::buy, Kind::ioc}, emit);
  EXPECT_EQ(ioc.outcome, Outcome::canceled);
  EXPECT_EQ(ioc.remaining, 1U);
  EXPECT_EQ(trades[3].maker, 1U);
  EXPECT_EQ(engine.book().size(), 0U);
  EXPECT_EQ(
      engine.submit({10, 9, 103, 5, Side::buy, Kind::limit}, emit).outcome,
      Outcome::resting);
  EXPECT_EQ(engine.cancel(10, 9), Status::ok);
  EXPECT_EQ(engine.submit({0, 9, 103, 5, Side::buy, Kind::limit}, emit).outcome,
            Outcome::rejected);
  EXPECT_EQ(count, 4U);
}

TEST_P(LayoutTest, RejectedCommandsKeepPriority) {
  Matcher engine(GetParam(), small);
  std::array<Trade, 2> trades{};
  std::size_t count = 0;
  const auto emit = [&](const Trade &trade) noexcept {
    if (count < trades.size())
      trades[count] = trade;
    ++count;
  };
  ASSERT_EQ(
      engine.submit({1, 10, 100, 5, Side::buy, Kind::limit}, emit).outcome,
      Outcome::resting);
  ASSERT_EQ(
      engine.submit({2, 20, 100, 7, Side::buy, Kind::limit}, emit).outcome,
      Outcome::resting);
  for (int retry = 0; retry < 2; ++retry) {
    EXPECT_EQ(engine.cancel(1, 20), Status::invalid);
    EXPECT_EQ(
        engine.submit({1, 20, 100, 5, Side::sell, Kind::ioc}, emit).outcome,
        Outcome::rejected);
  }
  EXPECT_EQ(count, 0U);
  const auto result =
      engine.submit({3, 30, 100, 8, Side::sell, Kind::fok}, emit);
  EXPECT_EQ(result.outcome, Outcome::filled);
  EXPECT_EQ(result.filled, 8U);
  EXPECT_EQ(result.remaining, 0U);
  ASSERT_EQ(count, 2U);
  EXPECT_EQ(trades[0].maker, 1U);
  EXPECT_EQ(trades[0].quantity, 5U);
  EXPECT_EQ(trades[1].maker, 2U);
  EXPECT_EQ(trades[1].quantity, 3U);
  EXPECT_EQ(engine.cancel(1, 10), Status::missing);
  EXPECT_EQ(engine.cancel(2, 20), Status::ok);
  EXPECT_EQ(engine.cancel(2, 20), Status::missing);
  EXPECT_EQ(engine.book().size(), 0U);
}

TEST_P(LayoutTest, FullOrderPoolRecoversAfterCancel) {
  Matcher engine(GetParam(), {1, 2, 1, 2});
  unsigned fills = 0;
  const auto emit = [&](const Trade &) noexcept { ++fills; };
  ASSERT_EQ(engine.submit({1, 10, 90, 5, Side::buy, Kind::limit}, emit).outcome,
            Outcome::resting);
  const Command retry{2, 20, 100, 7, Side::sell, Kind::limit};
  const auto result = engine.submit(retry, emit);
  EXPECT_EQ(result.outcome, Outcome::capacity);
  EXPECT_EQ(result.filled, 0U);
  EXPECT_EQ(result.remaining, 7U);
  EXPECT_EQ(engine.book().find(2), nullptr);
  ASSERT_EQ(engine.cancel(1, 10), Status::ok);
  EXPECT_EQ(engine.submit(retry, emit).outcome, Outcome::resting);
  EXPECT_EQ(engine.book().best(0, Side::sell)->quantity, 7U);
  EXPECT_EQ(fills, 0U);
}

INSTANTIATE_TEST_SUITE_P(BothBooks, LayoutTest,
                         testing::Values(Layout::array, Layout::tree),
                         [](const testing::TestParamInfo<Layout> &parameter) {
                           return parameter.param == Layout::array ? "Array"
                                                                   : "Tree";
                         });

TEST(Match, PartialFillSurvivesCapacityError) {
  Matcher engine(Layout::array, {4, 4, 1, 1});
  Trade trade{};
  unsigned count = 0;
  const auto emit = [&](const Trade &fill) noexcept {
    trade = fill;
    ++count;
  };
  ASSERT_EQ(engine.submit({1, 10, 90, 2, Side::buy, Kind::limit}, emit).outcome,
            Outcome::resting);
  ASSERT_EQ(
      engine.submit({2, 20, 100, 3, Side::sell, Kind::limit}, emit).outcome,
      Outcome::resting);
  const auto result =
      engine.submit({3, 30, 110, 5, Side::buy, Kind::limit}, emit);
  EXPECT_EQ(result.outcome, Outcome::capacity);
  EXPECT_EQ(result.filled, 3U);
  EXPECT_EQ(result.remaining, 2U);
  ASSERT_EQ(count, 1U);
  EXPECT_EQ(trade.maker, 2U);
  EXPECT_EQ(trade.taker, 3U);
  EXPECT_EQ(trade.price, 100U);
  EXPECT_EQ(trade.quantity, 3U);
  EXPECT_EQ(engine.book().find(2), nullptr);
  EXPECT_EQ(engine.book().find(3), nullptr);
  ASSERT_NE(engine.book().best(0, Side::buy), nullptr);
  EXPECT_EQ(engine.book().best(0, Side::buy)->price, 90U);
  EXPECT_EQ(engine.book().best(0, Side::buy)->quantity, 2U);
}

TEST(Strategy, EntryLatencyQueuePositionAndFees) {
  Book book(Layout::tree, small);
  Strategy strategy({.symbol = 1,
                     .latency_ns = 10,
                     .order_size = 10,
                     .max_inventory = 20,
                     .threshold = 0.6,
                     .fee_per_share = 0.01});
  auto step = [&](const Event &event) {
    strategy.before(event, book);
    ASSERT_EQ(book.apply(event), Status::ok);
    strategy.after(event, book);
  };
  step({.timestamp = 99, .symbol = 1, .type = 'H', .code = 'T'});
  step({.timestamp = 100, .type = 'S', .code = 'Q'});
  step({.timestamp = 101,
        .id = 1,
        .price = 1'000'000,
        .quantity = 50,
        .symbol = 1,
        .side = Side::buy,
        .action = Action::add});
  step({.timestamp = 102,
        .id = 2,
        .price = 1'000'200,
        .quantity = 10,
        .symbol = 1,
        .side = Side::sell,
        .action = Action::add});
  step({.timestamp = 111,
        .id = 1,
        .quantity = 10,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().orders, 0U);
  step({.timestamp = 112,
        .id = 3,
        .price = 1'000'000,
        .quantity = 20,
        .symbol = 1,
        .side = Side::buy,
        .action = Action::add});
  EXPECT_EQ(strategy.ahead(), 40U);
  step({.timestamp = 113,
        .id = 3,
        .quantity = 1,
        .symbol = 1,
        .action = Action::cancel});
  EXPECT_EQ(strategy.ahead(), 40U);
  step({.timestamp = 114,
        .id = 1,
        .quantity = 40,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.ahead(), 0U);
  EXPECT_EQ(strategy.result().fills, 0U);
  step({.timestamp = 115,
        .id = 3,
        .quantity = 2,
        .symbol = 1,
        .action = Action::execute,
        .type = 'C'});
  EXPECT_EQ(strategy.result().fills, 0U);
  step({.timestamp = 116,
        .id = 3,
        .quantity = 6,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().fills, 1U);
  EXPECT_EQ(strategy.result().inventory, 6);
  EXPECT_DOUBLE_EQ(strategy.result().cash, -600.0);
  EXPECT_DOUBLE_EQ(strategy.result().fees, 0.06);
  EXPECT_NEAR(strategy.result().net(), 0.0, 1e-12);
  step({.timestamp = 117, .symbol = 1, .type = 'H', .code = 'H'});
  step({.timestamp = 118,
        .id = 3,
        .quantity = 6,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().fills, 1U);
}

TEST(Strategy, QuotesAtThreshold) {
  for (const auto side : {Side::buy, Side::sell}) {
    SCOPED_TRACE(static_cast<int>(side));
    Book book(Layout::tree, small);
    Strategy strategy({.symbol = 1, .latency_ns = 0, .threshold = 0.8});
    strategy.before({.symbol = 1, .type = 'H', .code = 'T'}, book);
    strategy.before({.type = 'S', .code = 'Q'}, book);
    ASSERT_EQ(book.add(1, Side::buy, 1, 100, side == Side::buy ? 16U : 4U),
              Status::ok);
    ASSERT_EQ(book.add(1, Side::sell, 2, 102, side == Side::sell ? 16U : 4U),
              Status::ok);
    strategy.after({.symbol = 1, .action = Action::add}, book);
    strategy.before({.timestamp = 1}, book);
    EXPECT_EQ(strategy.result().orders, 1U);
    EXPECT_EQ(strategy.ahead(), 16U);
  }
}

class StrategyTimeline : public testing::Test {
protected:
  Book book{Layout::tree, small};
  Strategy strategy{{.symbol = 1,
                     .latency_ns = 10,
                     .order_size = 10,
                     .max_inventory = 12,
                     .threshold = 0.6,
                     .fee_per_share = 0.01}};

  void step(const Event &event) {
    strategy.before(event, book);
    ASSERT_EQ(book.apply(event), Status::ok);
    strategy.after(event, book);
  }

  void open_with_sell_imbalance() {
    step({.symbol = 1, .type = 'H', .code = 'T'});
    step({.type = 'S', .code = 'Q'});
    step({.timestamp = 1,
          .id = 40,
          .price = 999'800,
          .quantity = 10,
          .symbol = 1,
          .side = Side::buy,
          .action = Action::add});
    step({.timestamp = 2,
          .id = 90,
          .price = 1'000'000,
          .quantity = 50,
          .symbol = 1,
          .side = Side::sell,
          .action = Action::add});
  }
};

TEST_F(StrategyTimeline,
       ReplacementRequeuesAheadOrderAndShortFillsStopAtInventoryLimit) {
  ASSERT_NO_FATAL_FAILURE(open_with_sell_imbalance());
  step({.timestamp = 12,
        .id = 90,
        .replacement = 3,
        .price = 1'000'000,
        .quantity = 50,
        .symbol = 1,
        .action = Action::replace,
        .type = 'U'});
  ASSERT_EQ(strategy.result().orders, 1U);
  EXPECT_EQ(strategy.ahead(), 0U);
  step({.timestamp = 13,
        .id = 3,
        .quantity = 10,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  ASSERT_EQ(strategy.result().inventory, -10);
  step({.timestamp = 23,
        .id = 90,
        .price = 1'000'000,
        .quantity = 50,
        .symbol = 1,
        .side = Side::sell,
        .action = Action::add});
  EXPECT_EQ(strategy.ahead(), 40U);
  step({.timestamp = 24,
        .id = 3,
        .quantity = 40,
        .symbol = 1,
        .action = Action::execute,
        .type = 'C'});
  EXPECT_EQ(strategy.ahead(), 0U);
  EXPECT_EQ(strategy.result().shares, 10U);
  step({.timestamp = 25,
        .id = 90,
        .quantity = 8,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().inventory, -12);
  EXPECT_EQ(strategy.result().fills, 2U);
  EXPECT_EQ(strategy.result().shares, 12U);
  EXPECT_DOUBLE_EQ(strategy.result().cash, 1200.0);
  EXPECT_DOUBLE_EQ(strategy.result().fees, 0.12);
  step({.timestamp = 36});
  EXPECT_EQ(strategy.result().orders, 2U);
}

TEST_F(StrategyTimeline, UnchangedTargetKeepsQueuePriority) {
  ASSERT_NO_FATAL_FAILURE(open_with_sell_imbalance());
  step({.timestamp = 12,
        .id = 2,
        .price = 1'000'000,
        .quantity = 10,
        .symbol = 1,
        .side = Side::sell,
        .action = Action::add});
  step({.timestamp = 22});
  EXPECT_EQ(strategy.result().orders, 1U);
  EXPECT_EQ(strategy.ahead(), 50U);
  step({.timestamp = 23, .id = 90, .symbol = 1, .action = Action::remove});
  step({.timestamp = 24,
        .id = 2,
        .quantity = 2,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().shares, 2U);
}

TEST_F(StrategyTimeline, CancelLatencyAndMarketCloseKeepTheirEventBoundaries) {
  ASSERT_NO_FATAL_FAILURE(open_with_sell_imbalance());
  step({.timestamp = 12,
        .id = 2,
        .price = 1'000'000,
        .quantity = 10,
        .symbol = 1,
        .side = Side::sell,
        .action = Action::add});
  step({.timestamp = 13,
        .id = 4,
        .price = 999'800,
        .quantity = 50,
        .symbol = 1,
        .side = Side::buy,
        .action = Action::add});
  step({.timestamp = 14, .id = 90, .symbol = 1, .action = Action::remove});
  step({.timestamp = 22,
        .id = 2,
        .quantity = 2,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().shares, 2U);
  step({.timestamp = 23,
        .id = 2,
        .quantity = 2,
        .symbol = 1,
        .action = Action::execute,
        .type = 'E'});
  EXPECT_EQ(strategy.result().shares, 2U);
  ASSERT_DOUBLE_EQ(strategy.result().mark, 99.99);
  step({.timestamp = 33, .type = 'S', .code = 'M'});
  step({.timestamp = 34,
        .id = 5,
        .price = 999'900,
        .quantity = 5,
        .symbol = 1,
        .side = Side::buy,
        .action = Action::add});
  EXPECT_EQ(strategy.result().orders, 1U);
  EXPECT_DOUBLE_EQ(strategy.result().mark, 99.99);
}

TEST_F(StrategyTimeline, PendingQuoteCannotLandOnACrossedTouch) {
  ASSERT_NO_FATAL_FAILURE(open_with_sell_imbalance());
  step({.timestamp = 11,
        .id = 5,
        .price = 1'000'000,
        .quantity = 12,
        .symbol = 1,
        .side = Side::buy,
        .action = Action::add});
  step({.timestamp = 12});
  EXPECT_EQ(strategy.result().orders, 0U);
  EXPECT_DOUBLE_EQ(strategy.result().mark, 99.99);
  step({.timestamp = 13, .id = 5, .symbol = 1, .action = Action::remove});
  step({.timestamp = 22});
  EXPECT_EQ(strategy.result().orders, 0U);
  step({.timestamp = 23});
  EXPECT_EQ(strategy.result().orders, 1U);
  EXPECT_EQ(strategy.ahead(), 50U);
}

TEST_F(StrategyTimeline,
       OperationalHaltDiscardsPendingQuoteEvenAtAcknowledgementTime) {
  ASSERT_NO_FATAL_FAILURE(open_with_sell_imbalance());
  step({.timestamp = 12, .symbol = 1, .type = 'h', .code = 'H'});
  EXPECT_EQ(strategy.result().orders, 0U);
  step({.timestamp = 13, .symbol = 1, .type = 'h', .code = 'T'});
  EXPECT_EQ(strategy.result().orders, 0U);
  step({.timestamp = 14,
        .id = 90,
        .quantity = 1,
        .symbol = 1,
        .action = Action::cancel});
  step({.timestamp = 24});
  EXPECT_EQ(strategy.result().orders, 1U);
  EXPECT_EQ(strategy.ahead(), 49U);
}

} // namespace
