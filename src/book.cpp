#include "ob/book.hpp"

#include <algorithm>
#include <limits>

namespace ob {
namespace {

Limits checked(Limits limits) {
    if (!limits.orders || !limits.levels || !limits.symbols || limits.symbols > 65'536 ||
        !limits.levels_per_side || limits.orders == UINT32_MAX || limits.levels == UINT32_MAX) {
        throw std::invalid_argument("invalid book capacities");
    }
    return limits;
}

} // namespace

Book::Book(Layout layout, Limits limits)
    : layout_(layout), limits_(checked(limits)), lanes_(std::size_t{limits.symbols} * 2),
      orders_(std::size_t{limits.orders} + 1), levels_(std::size_t{limits.levels} + 1),
      ids_(std::bit_ceil(std::size_t{limits.orders} * 2)),
      flat_(layout == Layout::array
                ? std::make_unique_for_overwrite<Index[]>(lanes_.size() * limits.levels_per_side)
                : nullptr) {
    for (Index i = 1; i < limits.orders; ++i) orders_[i].next = i + 1;
    for (Index i = 1; i < limits.levels; ++i) levels_[i].left = i + 1;
}

std::size_t Book::id_home(std::uint64_t id) const noexcept {
    // Mix high bits too: feed references and client-generated IDs can have structure.
    id ^= id >> 33;
    id *= 0xff51afd7ed558ccdULL;
    id ^= id >> 33;
    return static_cast<std::size_t>(id) & (ids_.size() - 1);
}

std::size_t Book::id_slot(std::uint64_t id) const noexcept {
    const auto mask = ids_.size() - 1;
    auto slot = id_home(id);
    while (ids_[slot].order && ids_[slot].id != id) slot = (slot + 1) & mask;
    return slot;
}

void Book::erase_id(std::size_t hole) noexcept {
    const auto mask = ids_.size() - 1;
    for (auto scan = (hole + 1) & mask; ids_[scan].order; scan = (scan + 1) & mask) {
        const auto home = id_home(ids_[scan].id);
        if (((hole - home) & mask) < ((scan - home) & mask)) {
            ids_[hole] = ids_[scan];
            hole = scan;
        }
    }
    ids_[hole] = {};
}

const Order* Book::find(std::uint64_t id) const noexcept {
    const auto index = ids_[id_slot(id)].order;
    return index ? &orders_[index] : nullptr;
}

Index* Book::lower_bound(std::uint16_t symbol, Side side, std::uint32_t price) const noexcept {
    auto* start = flat_entries(symbol, side);
    return std::lower_bound(start, start + lanes_[lane_of(symbol, side)].count, price,
                            [this](Index index, std::uint32_t value) {
                                return levels_[index].price < value;
                            });
}

Index Book::find_level(std::uint16_t symbol, Side side, std::uint32_t price) const noexcept {
    if (symbol >= limits_.symbols) return 0;
    const auto& lane = lanes_[lane_of(symbol, side)];
    if (layout_ == Layout::array) {
        const auto* found = lower_bound(symbol, side, price);
        return found != flat_entries(symbol, side) + lane.count && levels_[*found].price == price
                   ? *found : 0;
    }
    auto index = lane.root;
    while (index && levels_[index].price != price) {
        const auto& node = levels_[index];
        index = price < node.price ? node.left : node.right;
    }
    return index;
}

const Level* Book::best(std::uint16_t symbol, Side side) const noexcept {
    if (symbol >= limits_.symbols) return nullptr;
    const auto index = lanes_[lane_of(symbol, side)].best;
    return index ? &levels_[index] : nullptr;
}

const Level* Book::at(std::uint16_t symbol, Side side, std::uint32_t price) const noexcept {
    const auto index = find_level(symbol, side, price);
    return index ? &levels_[index] : nullptr;
}

void Book::set_height(Index root) noexcept {
    auto& node = levels_[root];
    node.height = static_cast<std::uint8_t>(1 + std::max(height(node.left), height(node.right)));
}

Index Book::rotate_left(Index root) noexcept {
    const auto pivot = levels_[root].right;
    levels_[root].right = levels_[pivot].left;
    levels_[pivot].left = root;
    set_height(root);
    set_height(pivot);
    return pivot;
}

Index Book::rotate_right(Index root) noexcept {
    const auto pivot = levels_[root].left;
    levels_[root].left = levels_[pivot].right;
    levels_[pivot].right = root;
    set_height(root);
    set_height(pivot);
    return pivot;
}

Index Book::balance(Index root) noexcept {
    set_height(root);
    auto& node = levels_[root];
    const auto difference = height(node.left) - height(node.right);
    if (difference > 1) {
        const auto& child = levels_[node.left];
        if (height(child.right) > height(child.left)) node.left = rotate_left(node.left);
        return rotate_right(root);
    }
    if (difference < -1) {
        const auto& child = levels_[node.right];
        if (height(child.left) > height(child.right)) node.right = rotate_right(node.right);
        return rotate_left(root);
    }
    return root;
}

Index Book::insert_tree(Index root, Index index) noexcept {
    if (!root) return index;
    auto& node = levels_[root];
    auto& child = levels_[index].price < node.price ? node.left : node.right;
    child = insert_tree(child, index);
    return balance(root);
}

Index Book::remove_min(Index root, Index& minimum) noexcept {
    auto& node = levels_[root];
    if (!node.left) {
        minimum = root;
        return node.right;
    }
    node.left = remove_min(node.left, minimum);
    return balance(root);
}

Index Book::erase_tree(Index root, std::uint32_t price) noexcept {
    auto& node = levels_[root];
    if (node.price != price) {
        auto& child = price < node.price ? node.left : node.right;
        child = erase_tree(child, price);
        return balance(root);
    }
    if (!node.left) return node.right;
    if (!node.right) return node.left;
    // Move the successor node itself so every resting order keeps its level index.
    Index successor = 0;
    const auto right = remove_min(node.right, successor);
    levels_[successor].left = node.left;
    levels_[successor].right = right;
    return balance(successor);
}

void Book::refresh_best(Lane& lane, std::uint16_t symbol, Side side) noexcept {
    if (layout_ == Layout::array) {
        lane.best = lane.count ? flat_entries(symbol, side)[side == Side::buy ? lane.count - 1 : 0] : 0;
        return;
    }
    lane.best = lane.root;
    while (lane.best) {
        const auto& level = levels_[lane.best];
        const auto next = side == Side::buy ? level.right : level.left;
        if (!next) break;
        lane.best = next;
    }
}

Index Book::make_level(std::uint16_t symbol, Side side, std::uint32_t price) noexcept {
    auto& lane = lanes_[lane_of(symbol, side)];
    const auto index = free_level_;
    free_level_ = levels_[index].left;
    levels_[index] = {.price = price, .symbol = symbol, .side = side};
    if (layout_ == Layout::array) {
        auto* position = lower_bound(symbol, side, price);
        auto* end = flat_entries(symbol, side) + lane.count;
        std::move_backward(position, end, end + 1);
        *position = index;
    } else {
        lane.root = insert_tree(lane.root, index);
    }
    ++lane.count;
    ++level_count_;
    if (!lane.best || (side == Side::buy ? price > levels_[lane.best].price
                                         : price < levels_[lane.best].price)) {
        lane.best = index;
    }
    return index;
}

void Book::erase_level(Index index) noexcept {
    auto& level = levels_[index];
    auto& lane = lanes_[lane_of(level.symbol, level.side)];
    if (layout_ == Layout::array) {
        auto* position = lower_bound(level.symbol, level.side, level.price);
        std::move(position + 1, flat_entries(level.symbol, level.side) + lane.count, position);
    } else {
        lane.root = erase_tree(lane.root, level.price);
    }
    --lane.count;
    --level_count_;
    if (lane.best == index) refresh_best(lane, level.symbol, level.side);
    level.left = free_level_;
    free_level_ = index;
}

Status Book::add(std::uint16_t symbol, Side side, std::uint64_t id,
                 std::uint32_t price, std::uint32_t quantity, std::uint32_t owner) noexcept {
    if (!quantity || symbol >= limits_.symbols || (side != Side::buy && side != Side::sell)) {
        return Status::invalid;
    }
    const auto slot = id_slot(id);
    if (ids_[slot].order) return Status::duplicate;
    if (!free_order_) return Status::capacity;
    auto level_index = find_level(symbol, side, price);
    if (!level_index) {
        if (!free_level_ || (layout_ == Layout::array &&
                            lanes_[lane_of(symbol, side)].count == limits_.levels_per_side)) {
            return Status::capacity;
        }
        level_index = make_level(symbol, side, price);
    }
    auto& level = levels_[level_index];
    const auto index = free_order_;
    free_order_ = orders_[index].next;
    orders_[index] = {id, ++arrival_, quantity, owner, level_index, level.tail, 0};
    if (level.tail) orders_[level.tail].next = index;
    else level.head = index;
    level.tail = index;
    level.quantity += quantity;
    ids_[slot] = {id, index};
    ++size_;
    return Status::ok;
}

void Book::erase_order(std::size_t slot) noexcept {
    const auto index = ids_[slot].order;
    auto& order = orders_[index];
    auto& level = levels_[order.level];
    if (order.previous) orders_[order.previous].next = order.next;
    else level.head = order.next;
    if (order.next) orders_[order.next].previous = order.previous;
    else level.tail = order.previous;
    level.quantity -= order.quantity;
    if (!level.head) erase_level(order.level);
    erase_id(slot);
    order.next = free_order_;
    free_order_ = index;
    --size_;
}

Status Book::reduce(std::uint16_t symbol, std::uint64_t id, std::uint32_t quantity) noexcept {
    const auto slot = id_slot(id);
    const auto index = ids_[slot].order;
    if (!index) return Status::missing;
    auto& order = orders_[index];
    auto& level = levels_[order.level];
    if (level.symbol != symbol || !quantity || quantity > order.quantity) return Status::invalid;
    if (quantity == order.quantity) erase_order(slot);
    else {
        order.quantity -= quantity;
        level.quantity -= quantity;
    }
    return Status::ok;
}

Status Book::remove(std::uint16_t symbol, std::uint64_t id) noexcept {
    const auto slot = id_slot(id);
    const auto index = ids_[slot].order;
    if (!index) return Status::missing;
    if (levels_[orders_[index].level].symbol != symbol) return Status::invalid;
    erase_order(slot);
    return Status::ok;
}

Status Book::replace(const Event& event) noexcept {
    const auto slot = id_slot(event.id);
    const auto index = ids_[slot].order;
    if (!index) return Status::missing;
    const auto& old = orders_[index];
    const auto& level = levels_[old.level];
    if (level.symbol != event.symbol || !event.quantity) return Status::invalid;
    if (find(event.replacement)) return Status::duplicate;
    const auto side = level.side;
    if (!find_level(event.symbol, side, event.price) && level.head != level.tail) {
        if (!free_level_ || (layout_ == Layout::array &&
                            lanes_[lane_of(event.symbol, side)].count == limits_.levels_per_side)) {
            return Status::capacity;
        }
    }
    const auto owner = old.owner;
    erase_order(slot);
    return add(event.symbol, side, event.replacement, event.price, event.quantity, owner);
}

Status Book::apply(const Event& event) noexcept {
    switch (event.action) {
    case Action::ignore: return Status::ok;
    case Action::add: return add(event.symbol, event.side, event.id, event.price, event.quantity);
    case Action::execute: case Action::cancel: return reduce(event.symbol, event.id, event.quantity);
    case Action::remove: return remove(event.symbol, event.id);
    case Action::replace: return replace(event);
    }
    return Status::invalid;
}

} // namespace ob
