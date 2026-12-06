#include "ob/affinity.hpp"
#include "ob/ring.hpp"
#include "ob/snapshot.hpp"
#include "ob/strategy.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace ob;
using Clock = std::chrono::steady_clock;
constexpr std::string_view day_events = "OSQMEC";

template <class T>
T number(std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("invalid number " + std::string(text));
    }
    return value;
}

struct Options {
    const char* path{};
    Layout layout{Layout::tree};
    Limits limits{};
    std::uint64_t interval{25'000'000};
    bool threaded{}, require_day{};
    int producer_cpu{-1}, consumer_cpu{-1};
    std::optional<std::uint64_t> ticker{};
    StrategyConfig strategy{};
};

Options options(int argc, char** argv) {
    if (argc < 2) throw std::invalid_argument(
        "usage: itch_replay FILE [--tree|--array] [--threaded] [--require-day] "
        "[--checkpoint N] [--orders N] [--levels N] [--flat-depth N] "
        "[--producer-cpu N --consumer-cpu N] "
        "[--ticker NAME --latency-ns N --fee USD --size N --inventory N --threshold X]");
    Options config{.path = argv[1]};
    for (int i = 2; i < argc; ++i) {
        const std::string_view flag = argv[i];
        const auto value = [&] {
            if (++i == argc) throw std::invalid_argument("missing value for " + std::string(flag));
            return std::string_view(argv[i]);
        };
        if (flag == "--tree") config.layout = Layout::tree;
        else if (flag == "--array") config.layout = Layout::array;
        else if (flag == "--threaded") config.threaded = true;
        else if (flag == "--require-day") config.require_day = true;
        else if (flag == "--checkpoint") config.interval = number<std::uint64_t>(value());
        else if (flag == "--orders") config.limits.orders = number<Index>(value());
        else if (flag == "--levels") config.limits.levels = number<Index>(value());
        else if (flag == "--flat-depth") config.limits.levels_per_side = number<Index>(value());
        else if (flag == "--producer-cpu") config.producer_cpu = number<int>(value());
        else if (flag == "--consumer-cpu") config.consumer_cpu = number<int>(value());
        else if (flag == "--ticker") {
            const auto ticker = value();
            if (ticker.empty() || ticker.size() > 8) throw std::invalid_argument("ticker length must be 1–8");
            std::array<std::byte, 8> padded;
            padded.fill(std::byte{' '});
            std::memcpy(padded.data(), ticker.data(), ticker.size());
            config.ticker = big_endian<8>(padded.data());
        } else if (flag == "--latency-ns") config.strategy.latency_ns = number<std::uint64_t>(value());
        else if (flag == "--fee") config.strategy.fee_per_share = number<double>(value());
        else if (flag == "--size") config.strategy.order_size = number<std::uint32_t>(value());
        else if (flag == "--inventory") config.strategy.max_inventory = number<std::uint32_t>(value());
        else if (flag == "--threshold") config.strategy.threshold = number<double>(value());
        else throw std::invalid_argument("unknown option " + std::string(flag));
    }
    return config;
}

class Capture {
public:
    explicit Capture(const char* path) : file_(gzopen(path, "rb")) {
        if (!file_) throw std::runtime_error("cannot open capture");
        if (gzbuffer(file_, 256 * 1024) != 0) {
            gzclose(file_);
            throw std::runtime_error("cannot set gzip buffer");
        }
    }

    ~Capture() { gzclose(file_); }
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    bool read(Event& event) {
        auto status = next_frame(input_, event);
        if (status == Decode::short_frame) {
            const auto left = input_.size();
            if (left) std::memmove(buffer_.data(), input_.data(), left);
            const auto count = gzread(file_, buffer_.data() + left,
                                      static_cast<unsigned>(buffer_.size() - left));
            if (count < 0) throw std::runtime_error("gzip read failed");
            if (!count) {
                int error{};
                const auto* message = gzerror(file_, &error);
                if (error != Z_OK && error != Z_STREAM_END) throw std::runtime_error(message);
                if (!left) return false;
            }
            input_ = {buffer_.data(), left + static_cast<std::size_t>(count)};
            status = next_frame(input_, event);
        }
        if (status != Decode::ok) throw std::runtime_error("malformed or truncated ITCH frame");
        return true;
    }

private:
    gzFile file_;
    std::array<std::byte, 512 * 1024> buffer_{};
    std::span<const std::byte> input_;
};

class Replay {
public:
    explicit Replay(const Options& options)
        : options_(options), book_(options.layout, options.limits) {
        if (options.ticker) static_cast<void>(Strategy(options.strategy));
    }

    void apply(const Event& event, std::uint64_t sequence) {
        if (gate_.accept(sequence) != Sequence::accepted) throw std::runtime_error("sequence discontinuity");
        if (end_seen_) throw std::runtime_error("frame after End of Messages");
        if (options_.require_day) {
            if (sequence == 1 && (event.type != 'S' || event.code != 'O')) {
                throw std::runtime_error("capture must start with the full-day O event");
            }
            if (event.type == 'S') {
                if (event.code != day_events[day_stage_]) {
                    throw std::runtime_error("unexpected full-day event at frame " + std::to_string(sequence));
                }
                ++day_stage_;
            }
        }
        if (!strategy_ && options_.ticker && event.type == 'R' && event.stock == *options_.ticker) {
            auto config = options_.strategy;
            config.symbol = event.symbol;
            strategy_.emplace(config);
        }
        if (strategy_) strategy_->before(event, book_);
        const auto status = book_.apply(event);
        if (status != Status::ok) {
            throw std::runtime_error("book error " + std::to_string(static_cast<int>(status)) +
                                     " at frame " + std::to_string(sequence) + " type " + event.type +
                                     " id " + std::to_string(event.id) +
                                     " locate " + std::to_string(event.symbol));
        }
        if (strategy_) strategy_->after(event, book_);
        peak_orders_ = std::max(peak_orders_, book_.size());
        peak_levels_ = std::max(peak_levels_, book_.level_count());
        if (event.type == 'S') {
            if (event.code == 'C') end_seen_ = true;
            print(event.code, sequence);
        } else if (options_.interval && sequence % options_.interval == 0) {
            print('P', sequence);
        }
    }

    void finish() {
        const auto count = gate_.expected() - 1;
        if (options_.require_day && day_stage_ != day_events.size()) {
            throw std::runtime_error("capture lacks full-day OSQMEC events");
        }
        if (options_.ticker && !strategy_) throw std::runtime_error("ticker was not in the directory");
        if (strategy_ && !std::isfinite(strategy_->result().net())) {
            throw std::runtime_error("strategy accounting overflow");
        }
        print('F', count);
        std::cerr << "frames=" << count << " peak_orders=" << peak_orders_
                  << " peak_levels=" << peak_levels_ << '\n';
        if (strategy_) {
            const auto& result = strategy_->result();
            std::cerr << std::fixed << std::setprecision(4)
                      << "strategy orders=" << result.orders << " fills=" << result.fills
                      << " shares=" << result.shares << " inventory=" << result.inventory
                      << " cash=" << result.cash << " mark=" << result.mark
                      << " gross=" << result.gross() << " fees=" << result.fees
                      << " net=" << result.net() << '\n';
        }
    }

private:
    void print(char code, std::uint64_t sequence) const {
        const auto state = snapshot(book_);
        std::cout << code << ',' << sequence << ',' << state.orders << ',' << state.levels
                  << ',' << std::hex << state.hash << std::dec << std::endl;
        if (!std::cout) throw std::runtime_error("failed to write checkpoint");
    }

    const Options& options_;
    Book book_;
    SequenceGate gate_;
    std::optional<Strategy> strategy_;
    std::size_t peak_orders_{}, peak_levels_{};
    std::size_t day_stage_{};
    bool end_seen_{};
};

struct Packet {
    Event event;
    std::uint64_t sequence{};
    bool end{};
};

void threaded(Capture& input, Replay& replay, const Options& config) {
    Ring<Packet, 8192> queue;
    std::exception_ptr error;
    const auto consumer_affinity = affinity(config.consumer_cpu);
    std::string_view producer_affinity;
    std::jthread producer([&](std::stop_token stop) {
        producer_affinity = affinity(config.producer_cpu);
        const auto push = [&](const Packet& packet) {
            while (!stop.stop_requested()) {
                if (queue.push(packet)) return true;
                std::this_thread::yield();
            }
            return false;
        };
        try {
            Event event;
            for (std::uint64_t sequence = 1; !stop.stop_requested() && input.read(event); ++sequence) {
                if (!push({event, sequence, false})) return;
            }
        } catch (...) {
            error = std::current_exception();
        }
        push({{}, 0, true});
    });
    Packet packet;
    for (;;) {
        if (!queue.pop(packet)) {
            std::this_thread::yield();
            continue;
        }
        if (packet.end) break;
        replay.apply(packet.event, packet.sequence);
    }
    producer.join();
    if (error) std::rethrow_exception(error);
    std::cerr << "producer_affinity=" << producer_affinity
              << " consumer_affinity=" << consumer_affinity << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto config = options(argc, argv);
        Capture input(config.path);
        Replay replay(config);
        const auto start = Clock::now();
        if (config.threaded) threaded(input, replay, config);
        else {
            Event event;
            for (std::uint64_t sequence = 1; input.read(event); ++sequence) replay.apply(event, sequence);
        }
        replay.finish();
        std::cerr << "replay_seconds=" << std::chrono::duration<double>(Clock::now() - start).count() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
