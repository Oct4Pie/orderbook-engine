#include "ob/strategy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ob {

Strategy::Strategy(StrategyConfig config) : config_(config) {
  if (!config.order_size || config.order_size > config.max_inventory ||
      config.latency_ns > 86'400'000'000'000ULL ||
      !(config.threshold > 0.5 && config.threshold <= 1.0) ||
      !std::isfinite(config.fee_per_share) || config.fee_per_share < 0) {
    throw std::invalid_argument("invalid strategy configuration");
  }
}

bool Strategy::passive(Target target, const Book &book) const noexcept {
  const auto opposite = target.side == Side::buy ? Side::sell : Side::buy;
  const auto *level = book.best(config_.symbol, opposite);
  return level && (target.side == Side::buy ? target.price < level->price
                                            : target.price > level->price);
}

void Strategy::acknowledge(const Book &book) noexcept {
  if (!pending_ || pending_->due > now_)
    return;
  const auto target = pending_->target;
  pending_.reset();
  quote_.reset();
  if (!target || !active() || !passive(*target, book))
    return;
  const auto limit = static_cast<std::int64_t>(config_.max_inventory);
  const auto room = target->side == Side::buy ? limit - result_.inventory
                                              : limit + result_.inventory;
  const auto quantity = static_cast<std::uint32_t>(
      std::min<std::int64_t>(config_.order_size, room));
  if (!quantity)
    return;
  const auto *level = book.at(config_.symbol, target->side, target->price);
  quote_ = Quote{*target, level ? book.order(level->tail).arrival : 0,
                 level ? level->quantity : 0, quantity};
  ++result_.orders;
}

void Strategy::before(const Event &event, const Book &book) noexcept {
  now_ = std::max(now_, event.timestamp);
  if (event.type == 'S') {
    if (event.code == 'Q')
      market_open_ = true;
    if (event.code == 'M' || event.code == 'E' || event.code == 'C')
      market_open_ = false;
  }
  if (event.type == 'H' && event.symbol == config_.symbol)
    trading_ = event.code == 'T';
  if (event.type == 'W')
    trading_ = false;
  if (event.type == 'h' && event.symbol == config_.symbol) {
    if (event.code == 'H')
      operational_halt_ = true;
    if (event.code == 'T')
      operational_halt_ = false;
  }
  if (!active()) {
    quote_.reset();
    pending_.reset();
    return;
  }
  acknowledge(book);
  if (!quote_ || event.symbol != config_.symbol ||
      event.action == Action::ignore || event.action == Action::add)
    return;
  const auto *order = book.find(event.id);
  if (!order)
    return;
  const auto &level = book.level(order->level);
  auto &quote = *quote_;
  if (quote.target != Target{level.side, level.price})
    return;
  const auto removed =
      event.action == Action::remove || event.action == Action::replace
          ? order->quantity
          : event.quantity;
  if (order->arrival <= quote.cutoff) {
    quote.ahead -= std::min<std::uint64_t>(quote.ahead, removed);
    return;
  }
  // Use executions at the resting price only. C messages may print elsewhere.
  if (quote.ahead || event.type != 'E')
    return;
  const auto volume = std::min(quote.remaining, removed);
  const auto signed_volume = quote.target.side == Side::buy
                                 ? std::int64_t{volume}
                                 : -std::int64_t{volume};
  result_.inventory += signed_volume;
  result_.cash -=
      static_cast<double>(signed_volume) * quote.target.price / 10'000.0;
  result_.fees += volume * config_.fee_per_share;
  result_.shares += volume;
  ++result_.fills;
  quote.remaining -= volume;
  if (!quote.remaining)
    quote_.reset();
}

void Strategy::after(const Event &event, const Book &book) noexcept {
  if (event.symbol != config_.symbol || !active() ||
      event.action == Action::ignore)
    return;
  const auto *bid = book.best(config_.symbol, Side::buy);
  const auto *ask = book.best(config_.symbol, Side::sell);
  std::optional<Target> target;
  if (bid && ask && bid->price < ask->price) {
    result_.mark = (static_cast<double>(bid->price) + ask->price) / 20'000.0;
    const auto total = static_cast<double>(bid->quantity + ask->quantity);
    if (static_cast<double>(bid->quantity) / total >= config_.threshold &&
        result_.inventory < config_.max_inventory) {
      target = Target{Side::buy, bid->price};
    } else if (static_cast<double>(ask->quantity) / total >=
                   config_.threshold &&
               result_.inventory >
                   -static_cast<std::int64_t>(config_.max_inventory)) {
      target = Target{Side::sell, ask->price};
    }
  }
  if (quote_ && !passive(quote_->target, book))
    quote_.reset();
  if (pending_)
    return;
  const bool same_target =
      quote_ ? target && *target == quote_->target : !target;
  if (!same_target)
    pending_ = Pending{target, now_ + config_.latency_ns};
}

} // namespace ob
