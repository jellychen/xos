/**
 * @file fabric-stress.cc
 * @brief Verify data-dependent atomic chains on segmented and ragged arrays against Warp.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/random.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Limit working memory while reusing a single compiled graph per layout.
 */
constexpr std::uint32_t kBatch = 8192;

/**
 * @brief Number of RNG-driven instructions per independent program.
 */
constexpr std::uint32_t kSteps = 24;

/**
 * @brief Layout order in the pinned reference.
 */
constexpr std::array kModes{"flat", "indexed", "rows", "indexed-rows"};

/**
 * @brief Read one bounded fixture block.
 * @tparam T Element type of the destination.
 * @tparam Extent Static or dynamic span size.
 * @param stream Binary reference positioned at the requested block.
 * @param values Destination borrowed for this call.
 * @throws std::runtime_error For truncated input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& stream, std::span<T, Extent> values) {
    if (!values.empty() &&
        !stream.read(reinterpret_cast<char*>(values.data()), values.size_bytes())) {
        throw std::runtime_error("Truncated Fabric stress fixture");
    }
}

/**
 * @brief Select two adjacent logical words or one of the words of a ragged row.
 * @param mode Storage layout with optional outer-axis indirection.
 * @param seed Warp random state seed.
 * @return One atomic program per lane with two observations per step.
 * @throws std::logic_error For an invalid graph expansion.
 */
Kernel Probe(unsigned mode, std::uint32_t seed) {
    return Kernel([=] {
        const auto data   = AtomicBuffer("data", kBatch * 4);
        const auto result = AtomicBuffer("result", kBatch * kSteps * 2);
        const auto layout = Table("layout");
        const bool rows   = mode >= 2;
        auto       view   = rows ? FabricRows(data, layout) : FabricArray(data, layout);
        if (mode % 2) {
            view = IndexedFabricArray(view, Table("order"));
        }
        const auto lane = Tid(), target = rows ? view[lane] : view;
        const auto width = rows ? Max(Size(target), UInt(1)) : UInt(2);
        const auto state = RandInit(UInt(seed), ToUInt(Param("start")) + lane);
        const auto last  = Local(RandU(state));
        ForRange(UInt(kSteps), [&](Value step) {
            constexpr std::array kOps{
                AtomicOp::ADD,
                AtomicOp::SUB,
                AtomicOp::MIN,
                AtomicOp::MAX,
                AtomicOp::AND,
                AtomicOp::OR,
                AtomicOp::XOR,
                AtomicOp::EXCHANGE,
                AtomicOp::CAS};
            const auto code     = RandU(state) % UInt(kOps.size());
            const auto previous = last.Get();
            const auto bits     = RandU(state) ^ previous;
            const auto operand  = RandU(state) ^ previous;
            const auto slot     = rows ? bits % width : lane * width + (bits & UInt(1));
            for (unsigned op = 0; op < kOps.size(); ++op) {
                If((code ^ UInt(op)) < UInt(1), [&] {
                    std::optional<Value> expected;
                    if (kOps[op] == AtomicOp::CAS) {
                        expected = Select((bits & UInt(8)) < UInt(1), target[slot], operand);
                    }
                    last.Set(AtomicUpdate(kOps[op], target, std::array{slot}, operand, expected));
                });
            }
            const auto offset = (lane * UInt(kSteps) + step) * UInt(2);
            (void)AtomicExchange(result, offset, last.Get());
            (void)AtomicExchange(result, offset + UInt(1), target[slot]);
        });
    });
}

/**
 * @brief Require disjoint destinations for deterministic per-lane reference traces.
 * @param layout Exclusive logical ends and physical offsets.
 * @param order Optional permutation of all rows or logical slots.
 * @param count Active lanes, excluding final batch padding.
 * @param rows Use nonempty rows with at most four elements each.
 * @throws std::runtime_error For a gap in logical coverage, alias or invalid extent.
 */
void CheckLayout(
    std::span<const std::uint32_t> layout,
    std::span<const std::uint32_t> order,
    unsigned                       count,
    bool                           rows) {
    std::vector<bool> used(count * 4);
    std::uint32_t     begin = 0;
    for (std::size_t i = 0; i < layout.size(); i += 2) {
        const auto end = layout[i], base = layout[i + 1], length = end - begin;
        if (end < begin || base > used.size() || length > used.size() - base ||
            (rows && (length == 0 || length > 4))) {
            throw std::runtime_error("Invalid Fabric stress segment");
        }
        for (unsigned j = 0; j < length; ++j) {
            if (used[base + j]) {
                throw std::runtime_error("Aliased Fabric stress storage");
            }
            used[base + j] = true;
        }
        begin = end;
    }
    if (!rows && begin != 2 * count) {
        throw std::runtime_error("Incorrect Fabric stress extent");
    }
    used.assign(order.size(), false);
    for (const auto index : order) {
        if (index >= order.size() || used[index]) {
            throw std::runtime_error("Invalid Fabric stress permutation");
        }
        used[index] = true;
    }
}

/**
 * @brief Check every logical return, post-update read and physical slot.
 * @param computer Selected general adapter.
 * @param stream Binary reference positioned at the first layout.
 * @param lanes Total number of independent programs.
 * @param seed Initial seed shared with Warp CPU.
 * @throws std::runtime_error For invalid metadata, truncated input or differing bits.
 */
void Verify(const Computer& computer, std::istream& stream, unsigned lanes, std::uint32_t seed) {
    const auto&                device  = computer.Target();
    const unsigned             perMode = lanes / kModes.size();
    std::vector<std::uint32_t> data(kBatch * 4), result(kBatch * kSteps * 2);
    for (unsigned mode = 0; mode < kModes.size(); ++mode) {
        const auto  graph = Probe(mode, seed);
        std::size_t words = 0;
        for (unsigned start = 0; start < perMode; start += kBatch) {
            const unsigned               count = std::min(kBatch, perMode - start);
            std::array<std::uint32_t, 1> size{};
            Read(stream, std::span(size));
            if (mode >= 2 ? size[0] != count : size[0] == 0 || size[0] > 513) {
                throw std::runtime_error("Invalid Fabric stress layout size");
            }
            std::vector<std::uint32_t> layout(size[0] * 2),
                order(mode % 2 ? (mode >= 2 ? count : 2 * count) : 0);
            Read(stream, std::span(layout));
            Read(stream, std::span(order));
            CheckLayout(layout, order, count, mode >= 2);
            std::fill(data.begin(), data.end(), UINT32_MAX);
            Read(stream, std::span(data).first(count * 4));
            std::vector<std::uint32_t> trace(count * kSteps * 2), storage(count * 4);
            Read(stream, std::span(trace));
            Read(stream, std::span(storage));
            std::transform(
                trace.begin(), trace.end(), result.begin(), [](auto word) { return ~word; });
            const std::array<std::span<const std::uint32_t>, 2> tables{layout, order};
            const std::array<std::span<std::uint32_t>, 2>       buffers{data, result};
            const std::array parameters{static_cast<float>(mode * perMode + start)};
            computer.Run(
                graph,
                Dispatch{
                    count, {}, parameters, {}, std::span(tables).first(1 + mode % 2), buffers, {}});

            /*
             * A correct sequence can still have modified a gap. Verify all unused
             * words and the unlaunched part of the final batch independently.
             */
            const auto check = [&](std::span<const std::uint32_t> actual,
                                   std::span<const std::uint32_t> expected,
                                   std::string_view               field) {
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    if (actual[i] != expected[i]) {
                        std::cerr << Name(device.backend_) << '[' << device.index_ << "] "
                                  << kModes[mode] << " start " << start << ' ' << field << " word "
                                  << i << " Warp 0x" << std::hex << expected[i] << " device 0x"
                                  << actual[i] << std::dec << '\n';
                        throw std::runtime_error("Fabric stress mismatch");
                    }
                }
                words += expected.size();
            };
            check(result, trace, "trace");
            check(data, storage, "storage");
            if (!std::all_of(data.begin() + storage.size(), data.end(), [](auto word) {
                    return word == UINT32_MAX;
                })) {
                throw std::runtime_error("Fabric write outside the physical allocation");
            }
        }
        if (mode + 1 == kModes.size() && stream.peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Trailing Fabric stress bytes");
        }
        std::cout << "PARALLIX_FABRIC_STRESS," << Name(device.backend_) << ',' << device.index_
                  << ',' << kModes[mode] << ',' << seed << ',' << perMode << ',' << words << ",0"
                  << std::endl;
    }
}

/**
 * @brief Verify Warp against CPU before running any other adapter.
 * @param path Reference fixture with a versioned little-endian header.
 * @param all Include all available general adapters.
 * @throws std::runtime_error For invalid input or an inconsistent run.
 */
void Replay(const char* path, bool all) {
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 3> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, steps] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WP1201F1" || lanes < 8 ||
        lanes > 1000000 || lanes % kModes.size() || steps != kSteps) {
        throw std::runtime_error("Invalid Fabric stress header");
    }
    const auto start = stream.tellg();
    Verify(Computer(Backend::CPU), stream, lanes, seed);
    if (all) {
        for (const auto& device : Devices()) {
            if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                stream.clear();
                stream.seekg(start);
                Verify(Computer(device), stream, lanes, seed);
            }
        }
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the Fabric fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a Fabric reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
