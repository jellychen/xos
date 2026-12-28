/**
 * @file near.cc
 * @brief Compare complete typed diagnostic transcripts with native Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/diagnostic.h>
#include <parallix/core/nodes/element.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Decode a little-endian unsigned field without relying on native alignment.
 * @param input Fixture stream at a word boundary.
 * @return Host-order value.
 * @throws std::runtime_error For an incomplete input.
 */
std::uint32_t Read(std::istream& input) {
    std::array<unsigned char, 4> bytes{};
    if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
        throw std::runtime_error("Incomplete near input");
    }
    return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (std::uint32_t(bytes[3]) << 24);
}

/**
 * @brief Map a Warp registration number to its specialization in the test.
 * @param id Registration from zero through 34.
 * @return Component type, row count and optional column count.
 */
auto Layout(unsigned id) {
    /*
     * Warp registers concrete dimensions in ascending order. The last
     * entry per family is generic, exercised here with a distinct shape.
     */
    constexpr std::array kTypes{ScalarType::F16, ScalarType::F32, ScalarType::F64};
    constexpr std::array kSizes{2u, 3u, 4u, 6u};
    if (id < 5) {
        const auto type = id == 0 ? ScalarType::BF16 : id == 4 ? ScalarType::F32 : kTypes[id - 1];
        return std::tuple{type, 1u, 0u};
    }
    if (id < 17) {
        return std::tuple{kTypes[(id - 5) / 4], kSizes[(id - 5) % 4], 0u};
    }
    if (id == 17) {
        return std::tuple{ScalarType::F32, 5u, 0u};
    }
    if (id < 22) {
        return std::tuple{id == 21 ? ScalarType::F32 : kTypes[id - 18], 4u, 0u};
    }
    if (id == 34) {
        return std::tuple{ScalarType::F32, 2u, 3u};
    }
    const auto n = kSizes[(id - 22) % 4];
    return std::tuple{kTypes[(id - 22) / 4], n, n};
}

/**
 * @brief Compare every input row in one lane so output order is well defined.
 * @param id Warp overload ordinal.
 * @param lanes Number of rows in the input block.
 * @param direct Use the public typed API instead of the named graph adapter.
 * @return Compiled graph description with a single input table.
 * @throws std::logic_error For invalid graph operands or a nonempty void result.
 */
Kernel Program(unsigned id, unsigned lanes, bool direct) {
    return Kernel([=] {
        const auto [type, rows, columns] = Layout(id);
        const auto data                  = Table("samples");
        const auto count = rows * std::max(1u, columns), width = type == ScalarType::F64 ? 2u : 1u;
        Printf("ordinal %d\n", {UInt(id)});
        ForRange(UInt(lanes), [&](Value row) {
            /*
             * Read the original narrow encodings and preserve both halves
             * of each double without a host numeric conversion.
             */
            const auto base   = row * UInt((2 * count + 1) * width);
            const auto scalar = [&](unsigned pos) {
                const auto address = base + UInt(pos * width);
                const auto low     = ReadWord(data, address);
                switch (type) {
                case ScalarType::F16:  return AsFloat16(low);
                case ScalarType::BF16: return AsBFloat16(low);
                case ScalarType::F64:  return AsFloat64(low, ReadWord(data, address + UInt(1)));
                default:               return AsFloat(low);
                }
            };
            const auto operand = [&](unsigned start) {
                if (count == 1) {
                    return scalar(start);
                }
                std::vector<Value> items;
                for (unsigned j = 0; j < count; ++j) {
                    items.push_back(scalar(start + j));
                }
                if (id >= 18 && id <= 21) {
                    return Quat(items[0], items[1], items[2], items[3]);
                }
                return columns ? Mat(rows, columns, items) : Vec(items);
            };

            /*
             * Sentinels distinguish silence on a passing row from a
             * missing row and prevent errors cancelling across rows.
             */
            const auto a = operand(0), b = operand(count), limit = scalar(2 * count);
            Printf("case %d\n", {row});
            if (direct) {
                ExpectNear(a, b, limit);
            } else if (!Warp::ApplyComponents("expect_near", std::array{a, b, limit}).empty()) {
                throw std::logic_error("Unexpected expect_near result");
            }
        });
    });
}

/**
 * @brief Capture the synchronous log, restoring the original stream on exceptions.
 * @param computer Device executor under test.
 * @param graph Single-lane diagnostic program.
 * @param dispatch Bound input layout.
 * @return Complete transcript, retaining every newline and trailing space.
 * @throws std::exception Propagates execution errors.
 */
std::string Capture(const Computer& computer, const Kernel& graph, const Dispatch& dispatch) {
    std::ostringstream text;
    auto*              original = std::cout.rdbuf(text.rdbuf());
    try {
        computer.Run(graph, dispatch);
    } catch (...) {
        std::cout.rdbuf(original);
        throw;
    }
    std::cout.rdbuf(original);
    return text.str();
}

/**
 * @brief Validate type, shape and precision contracts and mixed-width message packing.
 * @param computers Selected adapters.
 * @throws std::runtime_error For an invalid call accepted or a damaged diagnostic.
 */
void Contracts(std::span<const Computer> computers) {
    /*
     * A caught recording error must not leave an open branch. Validate a
     * later correct message in the same recording on every adapter.
     */
    const auto graph = Kernel([] {
        const auto x = Constant(1), h = Float16(1), d = Float64(1);
        const auto v      = Vec(4, x);
        const auto reject = [](auto record) {
            try {
                record();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted incompatible near arguments");
        };
        reject([&] { ExpectNear(h, BFloat16(1)); });
        reject([&] { ExpectNear(x, d); });
        reject([&] {
            ExpectNear(
                v,
                Mat({
                    {x, x},
                    {x, x}
            }));
        });
        reject([&] { ExpectNear(v, Vec(3, x)); });
        reject([&] { ExpectNear(v, Quat(x, x, x, x)); });
        reject([&] { ExpectNear(v, Vec(4, h)); });
        reject([&] { ExpectNear(v, v, h); });
        reject([&] { ExpectNear(d, d, x); });
        reject([&] { ExpectNear(v, x); });
        reject([&] { Printf("%u", {d}); });
        ExpectNear(h, h);
        ExpectNear(d, d);
        ExpectNear(v, v);
        Printf("%u %.17g %g %d\n", {UInt(7), Float64(1.0000000000000002), h, UInt(3)});
        Print(Quat(x, x, x, x));
    });
    for (const auto& computer : computers) {
        if (Capture(computer, graph, Dispatch{1, {}}) != "7 1.0000000000000002 1 3\n1 1 1 1\n") {
            throw std::runtime_error("Invalid mixed-width diagnostic");
        }
    }
}

/**
 * @brief Compare the full byte stream of every registration on every selected device.
 * @param path Little-endian reference fixture.
 * @param computers Ordered device roster with CPU first.
 * @param direct True for the direct typed interface.
 * @throws std::runtime_error For malformed or mismatched data.
 */
void Replay(const char* path, std::span<const Computer> computers, bool direct) {
    std::ifstream file(path, std::ios::binary);
    const auto    magic = Read(file), lanes = Read(file), seed = Read(file);
    if (magic != 0x4e523031u || lanes < 19 || lanes > 65) {
        throw std::runtime_error("Invalid near header");
    }

    /*
     * Bound both the table and expected log before allocating. Preserve
     * raw transcript bytes in hexadecimal for an independent recheck.
     */
    constexpr std::string_view kDigits = "0123456789abcdef";
    for (unsigned id = 0; id < 35; ++id) {
        const auto [type, rows, columns] = Layout(id);
        const auto                 width = type == ScalarType::F64 ? 2u : 1u;
        std::vector<std::uint32_t> data(lanes * width * (2 * rows * std::max(1u, columns) + 1));
        for (auto& word : data) {
            word = Read(file);
        }
        const auto size = Read(file);
        if (!size || size > 1u << 20) {
            throw std::runtime_error("Invalid near output size");
        }
        std::string expected(size, '\0');
        if (!file.read(expected.data(), size)) {
            throw std::runtime_error("Incomplete near transcript");
        }
        const auto       program = Program(id, lanes, direct);
        const std::array tables{std::span<const std::uint32_t>(data)};
        for (const auto& computer : computers) {
            const auto& dev  = computer.Target();
            const auto  text = Capture(computer, program, Dispatch{1, {}, {}, {}, tables});
            if (text != expected) {
                const auto pos = std::ranges::mismatch(text, expected).in1 - text.begin();
                std::cerr << "Near mismatch " << Name(dev.backend_) << " ordinal " << id << " byte "
                          << pos << " observed [" << text.substr(pos, 80) << "] expected ["
                          << expected.substr(pos, 80) << "]\n";
                throw std::runtime_error("Near comparison failed");
            }
            std::cout << "PARALLIX_NEAR," << Name(dev.backend_) << ',' << dev.index_ << ',' << id
                      << ',' << lanes << ',' << seed << ',' << size << ',';
            for (unsigned char byte : text) {
                std::cout << kDigits[byte >> 4] << kDigits[byte & 15];
            }
            std::cout << '\n';
        }
    }
    if (file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing near fixture bytes");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the typed diagnostic suite using CPU or the complete general device list.
 * @param argc Argument count including the executable.
 * @param argv Device selection, fixture path and optional direct-call flag.
 * @return Zero when all diagnostic bytes match, one on failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if ((mode != "cpu" && mode != "all") || (argc != 3 && argc != 4) ||
            (argc == 4 && std::string_view(argv[3]) != "direct")) {
            throw std::invalid_argument("Expected cpu or all, fixture and optionally direct");
        }
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        Contracts(computers);
        Replay(argv[2], computers, argc == 4);
        std::cout << "Near checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
