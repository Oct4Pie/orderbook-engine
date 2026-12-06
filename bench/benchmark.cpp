#include "workload.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>

namespace {

using namespace ob;

void measure_parse(benchmark::State& state, std::span<const std::byte> bytes) {
    std::int64_t messages{};
    for (auto iteration : state) {
        static_cast<void>(iteration);
        auto input = bytes;
        while (!input.empty()) {
            Event event;
            bench::next<false>(input, event, nullptr);
            benchmark::DoNotOptimize(event);
            ++messages;
        }
    }
    state.SetItemsProcessed(messages);
    state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
                            static_cast<std::int64_t>(bytes.size()));
}

void parse_only(benchmark::State& state) {
    const bench::Workload workload(512);
    measure_parse(state, workload.bytes());
}

template <bool Shuffle>
void parse_dispatch(benchmark::State& state) {
    const bench::Workload workload(512);
    auto remaining = workload.bytes();
    std::vector<std::span<const std::byte>> frames;
    while (!remaining.empty()) {
        const auto size = static_cast<std::size_t>(big_endian<2>(remaining.data())) + 2;
        frames.push_back(remaining.first(size));
        remaining = remaining.subspan(size);
    }
    if constexpr (Shuffle) {
        std::mt19937 random(27);
        std::shuffle(frames.begin(), frames.end(), random);
    } else {
        std::sort(frames.begin(), frames.end(), [](auto left, auto right) {
            return left[2] < right[2];
        });
    }
    std::vector<std::byte> bytes;
    bytes.reserve(workload.bytes().size());
    for (const auto frame : frames) bytes.insert(bytes.end(), frame.begin(), frame.end());
    measure_parse(state, bytes);
}

template <Layout BookLayout>
void parse_apply(benchmark::State& state) {
    const bench::Workload workload(static_cast<std::uint32_t>(state.range(0)));
    Book book(BookLayout, workload.limits());
    workload.seed(book);
    std::int64_t messages{};
    for (auto iteration : state) {
        static_cast<void>(iteration);
        auto input = workload.bytes();
        while (!input.empty()) {
            Event event;
            bench::next<true>(input, event, &book);
            ++messages;
        }
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(messages);
}

BENCHMARK(parse_only);
BENCHMARK_TEMPLATE(parse_dispatch, false);
BENCHMARK_TEMPLATE(parse_dispatch, true);
BENCHMARK_TEMPLATE(parse_apply, Layout::array)->Arg(32)->Arg(512)->Arg(4096);
BENCHMARK_TEMPLATE(parse_apply, Layout::tree)->Arg(32)->Arg(512)->Arg(4096);

} // namespace
