#include "ob/match.hpp"
#include "ob/snapshot.hpp"

#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace ob;

template <class T>
T field(std::istringstream& input) {
    std::string token;
    T value{};
    if (!(input >> token)) throw std::runtime_error("missing numeric field");
    const auto end = token.data() + token.size();
    const auto result = std::from_chars(token.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) throw std::runtime_error("invalid numeric field");
    return value;
}

Kind parse_kind(const std::string& kind) {
    if (kind == "LIMIT") return Kind::limit;
    if (kind == "MARKET") return Kind::market;
    if (kind == "IOC") return Kind::ioc;
    if (kind == "FOK") return Kind::fok;
    throw std::runtime_error("invalid order type");
}

void end_of_line(std::istringstream& input) {
    std::string extra;
    if (input >> extra) throw std::runtime_error("unexpected trailing field");
}

} // namespace

int main(int argc, char** argv) {
    std::size_t line_number = 0;
    try {
        if (argc != 2) throw std::runtime_error("usage: match_log FILE");
        std::ifstream input(argv[1]);
        if (!input) throw std::runtime_error("cannot open command log");
        Matcher matcher(Layout::tree);
        // All command fields at their maximum width fit well below this limit.
        std::array<char, 257> line{};
        while (input.getline(line.data(), static_cast<std::streamsize>(line.size()))) {
            ++line_number;
            const auto length = static_cast<std::size_t>(input.gcount() - (input.eof() ? 0 : 1));
            std::istringstream fields(std::string(line.data(), length));
            std::string action;
            if (!(fields >> action) || action.starts_with('#')) continue;
            const auto id = field<std::uint64_t>(fields);
            const auto owner = field<std::uint32_t>(fields);
            if (action == "CANCEL") {
                end_of_line(fields);
                std::cout << "cancel," << id << ',' << static_cast<int>(matcher.cancel(id, owner)) << '\n';
                continue;
            }
            std::string side;
            if (!(fields >> side) || (side != "B" && side != "S")) throw std::runtime_error("invalid side");
            const auto price = field<std::uint32_t>(fields);
            const auto quantity = field<std::uint32_t>(fields);
            end_of_line(fields);
            const auto result = matcher.submit(
                {id, owner, price, quantity, side == "B" ? Side::buy : Side::sell, parse_kind(action)},
                [](const Trade& trade) noexcept {
                    std::cout << "trade," << trade.maker << ',' << trade.taker << ','
                              << trade.price << ',' << trade.quantity << '\n';
                });
            std::cout << "order," << id << ',' << static_cast<int>(result.outcome)
                      << ',' << result.filled << ',' << result.remaining << '\n';
        }
        if (input.bad()) throw std::runtime_error("failed to read command log");
        if (!input.eof()) {
            ++line_number;
            throw std::runtime_error("command line exceeds 256 bytes");
        }
        const auto final = snapshot(matcher.book());
        std::cout << "final," << final.orders << ',' << final.levels << ',' << std::hex << final.hash << '\n';
        if (!std::cout.flush()) throw std::runtime_error("failed to write matching output");
    } catch (const std::exception& error) {
        std::cerr << "line " << line_number << " " << error.what() << '\n';
        return 1;
    }
}
