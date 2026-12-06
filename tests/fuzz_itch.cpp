#include "ob/itch.hpp"

#include <cstdlib>
#include <tuple>

namespace {

auto fields(const ob::Event& event) {
    return std::tie(event.timestamp, event.id, event.replacement, event.stock, event.price,
                    event.quantity, event.symbol, event.side, event.action, event.type, event.code);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    auto cursor = std::as_bytes(std::span{data, size});
    const ob::Event sentinel{42, UINT64_MAX, 7, 91, 22, 5, 65535, ob::Side::sell, ob::Action::replace, 'U', 'Q'};
    auto event = sentinel;
    // Exercise framing and bare datagrams independently.
    const auto bare = ob::decode(cursor, event);
    if (bare == ob::Decode::ok ? size != ob::payload_size(event.type) : fields(event) != fields(sentinel)) {
        std::abort();
    }
    event = sentinel;
    while (!cursor.empty()) {
        const auto previous = cursor;
        const auto previous_event = event;
        const auto result = ob::next_frame(cursor, event);
        if (result != ob::Decode::ok) {
            if (cursor.data() != previous.data() || cursor.size() != previous.size() ||
                fields(event) != fields(previous_event)) std::abort();
            break;
        }
        const auto consumed = ob::payload_size(event.type) + 2;
        if (consumed > previous.size() || cursor.size() != previous.size() - consumed ||
            cursor.data() != previous.data() + consumed) std::abort();
    }
    return 0;
}
