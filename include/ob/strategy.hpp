#pragma once

#include "ob/book.hpp"

#include <cstdint>
#include <optional>

namespace ob {

struct StrategyConfig {
    std::uint16_t symbol{};
    std::uint64_t latency_ns{250'000};
    std::uint32_t order_size{100}, max_inventory{500};
    double threshold{0.60}, fee_per_share{0.003};
};

struct StrategyResult {
    std::uint64_t shares{}, fills{}, orders{};
    std::int64_t inventory{};
    double cash{}, fees{}, mark{};
    [[nodiscard]] double gross() const noexcept { return cash + static_cast<double>(inventory) * mark; }
    [[nodiscard]] double net() const noexcept { return gross() - fees; }
};

class Strategy {
public:
    explicit Strategy(StrategyConfig config);
    // Call before and after applying each validated event to the historical book.
    void before(const Event& event, const Book& book) noexcept;
    void after(const Event& event, const Book& book) noexcept;
    [[nodiscard]] const StrategyResult& result() const noexcept { return result_; }
    [[nodiscard]] std::uint64_t ahead() const noexcept { return quote_ ? quote_->ahead : 0; }

private:
    struct Target {
        Side side{};
        std::uint32_t price{};
        friend bool operator==(const Target&, const Target&) = default;
    };
    struct Quote {
        Target target;
        std::uint64_t cutoff{}, ahead{};
        std::uint32_t remaining{};
    };
    struct Pending {
        std::optional<Target> target;
        std::uint64_t due{};
    };

    StrategyConfig config_;
    StrategyResult result_;
    std::optional<Quote> quote_;
    std::optional<Pending> pending_;
    std::uint64_t now_{};
    bool market_open_{}, trading_{}, operational_halt_{};

    [[nodiscard]] bool active() const noexcept { return market_open_ && trading_ && !operational_halt_; }

    [[nodiscard]] bool passive(Target target, const Book& book) const noexcept;
    void acknowledge(const Book& book) noexcept;
};

} // namespace ob
