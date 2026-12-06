#include "workload.hpp"

#include <benchmark/benchmark.h>

namespace {

using namespace ob;

void parse_only(benchmark::State& state) {
    const bench::Workload workload(512);
    std::int64_t messages{};
    for (auto iteration : state) {
        static_cast<void>(iteration);
        auto input = workload.bytes();
        while (!input.empty()) {
            Event event;
            bench::next<false>(input, event, nullptr);
            benchmark::DoNotOptimize(event);
            ++messages;
        }
    }
    state.SetItemsProcessed(messages);
    state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
                            static_cast<std::int64_t>(workload.bytes().size()));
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
BENCHMARK_TEMPLATE(parse_apply, Layout::array)->Arg(32)->Arg(512)->Arg(4096);
BENCHMARK_TEMPLATE(parse_apply, Layout::tree)->Arg(32)->Arg(512)->Arg(4096);

} // namespace
