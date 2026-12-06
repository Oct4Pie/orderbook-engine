#include "ob/itch.hpp"

#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    auto cursor = std::as_bytes(std::span{data, size});
    ob::Event event{};
    // Exercise framing and bare datagrams independently.
    if (ob::decode(cursor, event) == ob::Decode::ok && size != ob::payload_size(event.type)) {
        std::abort();
    }
    while (!cursor.empty()) {
        const auto previous = cursor;
        const auto result = ob::next_frame(cursor, event);
        if (result != ob::Decode::ok) {
            if (cursor.size() != previous.size()) std::abort();
            break;
        }
        if (previous.size() - cursor.size() != ob::payload_size(event.type) + 2) std::abort();
    }
    return 0;
}
