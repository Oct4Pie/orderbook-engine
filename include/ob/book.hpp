#pragma once

#include "ob/itch.hpp"

#include <bit>
#include <memory>
#include <stdexcept>
#include <vector>

namespace ob {

using Index = std::uint32_t;
enum class Layout { array, tree };
enum class Status { ok, invalid, missing, duplicate, capacity };

struct Order {
  std::uint64_t id{}, arrival{};
  std::uint32_t quantity{}, owner{};
  Index level{}, previous{}, next{};
};

struct Level {
  std::uint64_t quantity{};
  std::uint32_t price{};
  Index head{}, tail{}, left{}, right{};
  std::uint16_t symbol{};
  Side side{};
  std::uint8_t height{1};
};

struct Limits {
  Index orders{2'500'000}, levels{1'000'000};
  std::uint32_t symbols{65'536}, levels_per_side{2048};
};

class Book {
public:
  explicit Book(Layout layout, Limits limits = {});
  Book(const Book &) = delete;
  Book &operator=(const Book &) = delete;

  Status add(std::uint16_t symbol, Side side, std::uint64_t id,
             std::uint32_t price, std::uint32_t quantity,
             std::uint32_t owner = 0) noexcept;
  Status reduce(std::uint16_t symbol, std::uint64_t id,
                std::uint32_t quantity) noexcept;
  Status remove(std::uint16_t symbol, std::uint64_t id) noexcept;
  Status replace(const Event &event) noexcept;
  Status apply(const Event &event) noexcept;

  [[nodiscard]] const Order *find(std::uint64_t id) const noexcept;
  [[nodiscard]] const Level *best(std::uint16_t symbol,
                                  Side side) const noexcept;
  [[nodiscard]] const Level *at(std::uint16_t symbol, Side side,
                                std::uint32_t price) const noexcept;
  [[nodiscard]] const Level &level(Index index) const noexcept {
    return levels_[index];
  }
  [[nodiscard]] const Order &order(Index index) const noexcept {
    return orders_[index];
  }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] std::size_t level_count() const noexcept {
    return level_count_;
  }

  template <class Visit>
  void for_levels(std::uint16_t symbol, Side side, Visit &&visit) const {
    if (!has_lane(symbol, side))
      return;
    const auto &lane = lanes_[lane_of(symbol, side)];
    if (layout_ == Layout::tree) {
      walk(lane.root, side, visit);
    } else {
      const auto *entries = flat_entries(symbol, side);
      for (Index i = lane.count; i > 0; --i) {
        if (!visit(levels_[entries[i - 1].level]))
          break;
      }
    }
  }

private:
  struct Lane {
    Index root{}, count{}, best{};
  };
  struct PriceEntry {
    std::uint32_t price;
    Index level;
  };
  struct Entry {
    std::uint64_t id{};
    Index order{};
  };
  Layout layout_;
  Limits limits_;
  std::vector<Lane> lanes_;
  std::vector<Order> orders_;
  std::vector<Level> levels_;
  std::vector<Entry> ids_;
  std::unique_ptr<PriceEntry[]> flat_;
  Index free_order_{1}, free_level_{1};
  std::size_t size_{}, level_count_{};
  std::uint64_t arrival_{};

  bool has_lane(std::uint16_t symbol, Side side) const noexcept {
    return symbol < limits_.symbols &&
           (side == Side::buy || side == Side::sell);
  }
  static std::size_t lane_of(std::uint16_t symbol, Side side) noexcept {
    return std::size_t{symbol} * 2 + static_cast<unsigned>(side);
  }
  PriceEntry *flat_entries(std::uint16_t symbol, Side side) const noexcept {
    return flat_.get() + lane_of(symbol, side) * limits_.levels_per_side;
  }
  std::size_t id_home(std::uint64_t id) const noexcept;
  std::size_t id_slot(std::uint64_t id) const noexcept;
  void erase_id(std::size_t hole) noexcept;
  static PriceEntry *lower_bound(PriceEntry *begin, PriceEntry *end, Side side,
                                 std::uint32_t price) noexcept;
  Index find_level(std::uint16_t symbol, Side side,
                   std::uint32_t price) const noexcept;
  Index make_level(std::uint16_t symbol, Side side,
                   std::uint32_t price) noexcept;
  void erase_level(Index index) noexcept;
  void erase_order(std::size_t slot) noexcept;

  int height(Index index) const noexcept {
    return index ? levels_[index].height : 0;
  }
  void set_height(Index root) noexcept;
  Index rotate_left(Index root) noexcept;
  Index rotate_right(Index root) noexcept;
  Index balance(Index root) noexcept;
  Index insert_tree(Index root, Index index) noexcept;
  Index remove_min(Index root, Index &minimum) noexcept;
  Index erase_tree(Index root, std::uint32_t price) noexcept;

  template <class Visit> bool walk(Index index, Side side, Visit &visit) const {
    if (!index)
      return true;
    const auto &current = levels_[index];
    return walk(side == Side::buy ? current.right : current.left, side,
                visit) &&
           visit(current) &&
           walk(side == Side::buy ? current.left : current.right, side, visit);
  }
};

} // namespace ob
