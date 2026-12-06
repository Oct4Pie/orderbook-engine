#include "ob/affinity.hpp"
#include "ob/ring.hpp"
#include "workload.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using namespace ob;
using Clock = std::chrono::steady_clock;
using Duration = std::chrono::nanoseconds;

void percentiles(std::string_view workload, std::string_view layout, std::uint32_t depth,
                 std::vector<std::int64_t>& samples) {
    std::sort(samples.begin(), samples.end());
    const auto at = [&](std::size_t per_mille) {
        return samples[(samples.size() * per_mille + 999) / 1000 - 1];
    };
    std::cout << workload << ',' << layout << ',' << depth << ',' << samples.size()
              << ',' << at(500) << ',' << at(990) << ',' << at(999) << '\n';
}

void decode_apply(Layout layout, std::uint32_t depth) {
    const bench::Workload workload(depth, 100'000);
    Book book(layout, workload.limits());
    workload.seed(book);
    auto input = workload.bytes();
    Event event;
    while (!input.empty()) bench::next<true>(input, event, &book);
    input = workload.bytes();
    std::vector<std::int64_t> samples;
    samples.reserve(700'000);
    while (!input.empty()) {
        const auto start = Clock::now();
        bench::next<true>(input, event, &book);
        const auto stop = Clock::now();
        samples.push_back(std::chrono::duration_cast<Duration>(stop - start).count());
    }
    percentiles("parse_apply", layout == Layout::array ? "array" : "tree", depth, samples);
}

void timer_floor() {
    std::vector<std::int64_t> samples;
    samples.reserve(700'000);
    for (std::size_t i = 0; i < 700'000; ++i) {
        const auto start = Clock::now();
        const auto stop = Clock::now();
        samples.push_back(std::chrono::duration_cast<Duration>(stop - start).count());
    }
    percentiles("timer_pair", "none", 0, samples);
}

template <std::size_t CursorAlignment>
void queue_hop(std::string_view layout, int producer_cpu, int consumer_cpu) {
    struct Stamp {
        Event event;
        Clock::time_point start;
    };
    constexpr std::size_t warmup = 10'000;
    constexpr std::size_t count = 250'000;
    Ring<Stamp, 1, CursorAlignment> queue;
    std::vector<std::int64_t> samples;
    samples.reserve(count);
    alignas(128) std::atomic<std::size_t> acknowledged{0};
    std::string_view producer_status, consumer_status;
    std::jthread consumer([&] {
        consumer_status = affinity(consumer_cpu);
        for (std::size_t i = 0; i < count + warmup; ++i) {
            Stamp stamp{};
            while (!queue.pop(stamp)) std::atomic_signal_fence(std::memory_order_acq_rel);
            const auto stop = Clock::now();
            if (stamp.event.id != i) std::abort();
            if (i >= warmup) samples.push_back(std::chrono::duration_cast<Duration>(stop - stamp.start).count());
            acknowledged.store(i + 1, std::memory_order_release);
        }
    });
    std::jthread producer([&] {
        producer_status = affinity(producer_cpu);
        for (std::size_t i = 0; i < count + warmup; ++i) {
            while (acknowledged.load(std::memory_order_acquire) != i) {
                std::atomic_signal_fence(std::memory_order_acq_rel);
            }
            if (!queue.push({Event{.id = i}, Clock::now()})) std::abort();
        }
    });
    producer.join();
    consumer.join();
    std::cerr << "queue " << layout << " producer_affinity=" << producer_status
              << " consumer_affinity=" << consumer_status << '\n';
    percentiles("queue_hop", layout, 0, samples);
}

int cpu(std::string_view input) {
    int value{};
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
    if (error != std::errc{} || end != input.data() + input.size() || value < 0) {
        throw std::invalid_argument("CPU index must be a nonnegative integer");
    }
    return value;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 1 && argc != 3) throw std::invalid_argument("usage: ob_latency [PRODUCER_CPU CONSUMER_CPU]");
        const auto producer = argc == 3 ? cpu(argv[1]) : -1;
        const auto consumer = argc == 3 ? cpu(argv[2]) : -1;
        std::cout << "workload,layout,depth,samples,p50_ns,p99_ns,p999_ns\n";
        timer_floor();
        for (const auto depth : {32U, 512U, 4096U}) {
            decode_apply(Layout::array, depth);
            decode_apply(Layout::tree, depth);
        }
        queue_hop<128>("padded", producer, consumer);
        queue_hop<alignof(std::atomic<std::size_t>)>("packed", producer, consumer);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
