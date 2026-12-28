/**
 * @file tile-atomic.cc
 * @brief Compare cooperative addition and scattered adjoints against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/tile-write.h>
#include <parallix/core/nodes/tuple.h>
#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Describe the exact Warp call used for one independent group of destinations.
 */
struct Program {
    /**
     * @brief Log identifier and fixture key.
     */
    std::string_view name_;

    /**
     * @brief Source tile extents in row-major order.
     */
    TileShape shape_;

    /**
     * @brief Destination origin within one group.
     */
    TileShape offsets_;

    /**
     * @brief Indexed dimension or minus one for a direct update.
     */
    int axis_;
};

/**
 * @brief Record the update and its independent destination-gradient gather in one launch.
 * @param program Source layout and address transform.
 * @param lanes Number of backing slots across all groups.
 * @return A kernel updating each array once and writing old values and input gradients.
 * @throws std::logic_error For invalid operations or changed output shapes.
 */
Kernel Probe(const Program& program, unsigned lanes) {
    return Kernel([&] {
        /*
         * Four-dimensional tests offset the first axis dynamically.
         * The others exercise bounded aliases with a nonzero word base.
         */
        const auto table  = Table("input");
        const auto seeds  = Table("seeds");
        const auto array  = AtomicBuffer("target", lanes);
        const auto output = AtomicBuffer("result", lanes * 2);
        const auto base   = Tid() - TileLane();
        auto       extent = program.shape_;
        if (extent.size() == 1) {
            extent[0] = 64;
        }
        std::vector<Value> origin;
        for (auto offset : program.offsets_) {
            origin.push_back(UInt(offset));
        }
        const bool whole = extent.size() == 4;
        if (whole) {
            extent[0] = static_cast<int>(lanes / 32);
            origin[0] = base / UInt(32);
        }
        const auto start   = whole ? UInt(0) : base;
        const auto target  = Array(array, extent, ScalarType::F32, start);
        const auto weights = Array(seeds, extent, ScalarType::F32, start);
        const auto x       = AsFloat(ReadWord(table, Tid() * UInt(4)));
        const auto src     = TileFromLanes(program.shape_, x * 2.f);
        const auto coord =
            program.name_ == "scalar" || program.name_ == "short" ? origin[0] : Tuple(origin);
        Value old, seed;
        if (program.axis_ < 0) {
            old = Warp::Apply(
                "tile_atomic_add",
                std::array{target, src, coord, UInt(program.name_ != "unchecked")});
            seed = TileAtomicAddGrad(weights, src, origin);
        } else {
            const auto axis = static_cast<unsigned>(program.axis_);
            const auto map =
                TileFromLanes({program.shape_[axis]}, ReadWord(table, Tid() * UInt(4) + UInt(1)));
            old = Warp::Apply(
                "tile_atomic_add_indexed", std::array{target, map, src, coord, UInt(axis)});
            seed = TileAtomicAddIndexedGrad(weights, map, src, origin, axis);
        }
        if (TileShapeOf(old) != program.shape_) {
            throw std::logic_error("Invalid previous-value shape");
        }

        /*
         * Feed the old value a nonzero weight just like the Warp tape.
         * Only the destination term may reach the original input.
         */
        const auto previous = TileRead(old);
        const auto slope    = Grad(src, x, seed) + Grad(previous, x, Constant(41));
        (void)AtomicExchange(output, Tid() * UInt(2), AsUInt(previous));
        (void)AtomicExchange(output, Tid() * UInt(2) + UInt(1), AsUInt(slope));
    });
}

/**
 * @brief Reject inconsistent shapes, index types and dynamic named options.
 * @throws std::runtime_error If an invalid call is accepted.
 */
void Contracts() {
    const auto reject = [](auto call) {
        try {
            (void)Kernel([&] {
                const auto target = AtomicBuffer("dest", {8, 8}, ScalarType::F32);
                const auto tile   = TileFromLanes({8, 8}, Constant(1));
                Buffer("result").Store(Tid(), Constant(0));
                call(target, tile);
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid tile atomic operation accepted");
    };
    reject([](Value dest, Value a) { (void)TileAtomicAdd(dest, a, UInt(1)); });
    reject([](Value dest, Value a) { (void)TileAtomicAdd(dest, a, {UInt(0), Constant(1)}); });
    reject([](Value dest, Value a) {
        (void)TileAtomicAddIndexed(dest, TileFromLanes({7}, UInt(0)), a);
    });
    reject([](Value dest, Value a) {
        (void)TileAtomicAddIndexed(dest, TileFromLanes({8}, Constant(0)), a);
    });
    reject([](Value dest, Value a) {
        (void)TileAtomicAddIndexed(dest, UInt(0), a, {UInt(0), UInt(0)}, 2);
    });
    reject([](Value dest, Value a) {
        (void)Warp::Apply("tile_atomic_add", std::array{dest, a, Tuple({UInt(0), UInt(0)}), Tid()});
    });
    reject([](Value dest, Value a) {
        (void)Warp::Apply(
            "tile_atomic_add_indexed",
            std::array{dest, UInt(0), a, Tuple({UInt(0), UInt(0)}), Tid()});
    });
    reject([](Value, Value a) { (void)TileAtomicAddGrad(Array(Table("seed"), {64}), a); });
}

/**
 * @brief Ensure overflow, negative coordinates and group padding cannot modify a neighbor.
 * @param computer Device under test.
 * @throws std::runtime_error For an unexpected touched slot.
 */
void CheckBounds(const Computer& computer) {
    const auto                    kernel = Kernel([] {
        const auto dest = AtomicBuffer("dest", {3, 4}, ScalarType::U32);
        const auto src  = TileFromLanes({2, 3}, UInt(1));
        (void)TileAtomicAdd(dest, src, {UInt(1), UInt(2)});
        (void)TileAtomicAddIndexed(
            dest, TileFromLanes({3}, UInt(0x80000000u)), src, {UInt(0), UInt(0x80000000u)}, 1);
        (void)TileAtomicAdd(dest, src, {UInt(UINT32_MAX), UInt(0)});
        const auto wrapped =
            Array(AtomicBuffer("guard", 12), {3, 4}, ScalarType::U32, UInt(UINT32_MAX));
        (void)TileAtomicAdd(wrapped, src);
    });
    std::array<std::uint32_t, 12> result{}, guard{};
    const std::array buffers{std::span<std::uint32_t>(result), std::span<std::uint32_t>(guard)};
    computer.Run(kernel, Dispatch{64, {}, {}, {}, {}, buffers});
    if (result != std::array<std::uint32_t, 12>{1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1} ||
        guard != std::array<std::uint32_t, 12>{}) {
        throw std::runtime_error("Invalid tile atomic clipping");
    }
}

/**
 * @brief Read one bounded column of unsigned reference words.
 * @param stream Text file generated by Warp CPU.
 * @param size Expected word count.
 * @return Owned data for the duration of a synchronous dispatch.
 * @throws std::runtime_error For a short or malformed column.
 */
std::vector<std::uint32_t> Words(std::istream& stream, std::size_t size) {
    std::vector<std::uint32_t> values(size);
    for (auto& word : values) {
        std::uint64_t value = 0;
        if (!(stream >> value) || value > UINT32_MAX) {
            throw std::runtime_error("Invalid tile atomic reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from tile-atomic-reference.py.
 * @param devices Ordered execution targets.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices) {
    unsigned lanes = 0, seed = 0;
    if (!(stream >> lanes >> seed) || lanes % 64 || lanes < 512 || lanes > 1000000) {
        throw std::runtime_error("Invalid tile atomic batch");
    }
    const std::array<Program, 13> programs{
        {{"scalar", {64}, {2}, -1},
         {"short", {35}, {7}, -1},
         {"tuple", {64}, {1}, -1},
         {"plane", {8, 8}, {1, 2}, -1},
         {"unchecked", {8, 8}, {0, 0}, -1},
         {"cube", {4, 4, 4}, {1, 0, 1}, -1},
         {"hyper", {2, 4, 4, 2}, {0, 1, 0, 1}, -1},
         {"mapped", {64}, {1}, 0},
         {"rows", {8, 8}, {0, 1}, 0},
         {"columns", {8, 8}, {1, 1}, 1},
         {"middle", {4, 4, 4}, {0, 1, 0}, 1},
         {"last", {2, 4, 4, 2}, {0, 0, 1, 0}, 3},
         {"repeat", {64}, {0}, 0}}
    };
    unsigned total = 0;
    for (const auto& program : programs) {
        std::string name;
        if (!(stream >> name) || name != program.name_) {
            throw std::runtime_error("Unexpected tile atomic program");
        }
        constexpr unsigned         kWidth   = 3;
        const auto                 input    = Words(stream, lanes * 4);
        const auto                 expected = Words(stream, lanes * kWidth);
        const auto                 kernel   = Probe(program, lanes);
        std::vector<std::uint32_t> seedWords(lanes);
        for (unsigned i = 0; i < lanes; ++i) {
            seedWords[i] = input[i * 4 + 3];
        }
        for (const auto& computer : devices) {
            const auto&                device = computer.Target();
            std::vector<std::uint32_t> array(lanes), columns(lanes * 2), output(lanes * kWidth);
            for (unsigned i = 0; i < lanes; ++i) {
                array[i]           = input[i * 4 + 2];
                columns[i * 2]     = ~expected[i * 3 + 1];
                columns[i * 2 + 1] = ~expected[i * 3 + 2];
            }
            const std::array tables{std::span(input), std::span<const std::uint32_t>(seedWords)};
            const std::array buffers{std::span(array), std::span(columns)};
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers});

            /*
             * Equal colliding contributions have a deterministic set of old
             * values per slot. Preserve lane identity for every other field.
             */
            if (name == "repeat") {
                for (unsigned i = 0; i < lanes; i += 4) {
                    std::array<float, 4> prior{};
                    for (unsigned j = 0; j < 4; ++j) {
                        prior[j] = std::bit_cast<float>(columns[(i + j) * 2]);
                    }
                    std::ranges::sort(prior);
                    for (unsigned j = 0; j < 4; ++j) {
                        columns[(i + j) * 2] = std::bit_cast<std::uint32_t>(prior[j]);
                    }
                }
            }
            for (unsigned i = 0; i < lanes; ++i) {
                output[i * 3]     = array[i];
                output[i * 3 + 1] = columns[i * 2];
                output[i * 3 + 2] = columns[i * 2 + 1];
            }
            unsigned errors = 0;
            for (std::size_t i = 0; i < output.size(); ++i) {
                if (output[i] != expected[i] && ++errors <= 10) {
                    std::cerr << name << " " << Name(device.backend_) << " row " << i / kWidth
                              << " field " << i % kWidth << " expected " << expected[i]
                              << " actual " << output[i] << '\n';
                }
            }
            total += errors;
            std::cout << "PARALLIX_TILE_ATOMIC," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << lanes << ',' << seed << ',' << output.size() << ','
                      << errors;
            if (lanes == 512 && seed == 3543421) {
                for (auto word : output) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Tile-atomic comparison failed");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the selected set of hardware and software adapters.
 * @param argc Argument count including the program name.
 * @param argv Optional cpu or all mode and reference path.
 * @return Zero for a complete run.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional reference path");
        }
        std::ifstream input(argc == 3 ? argv[2] : "benchmark/parallix/tile-atomic-reference.txt");
        std::vector<Computer> devices;
        devices.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& target : Devices()) {
                if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_)) {
                    devices.emplace_back(target);
                }
            }
        }
        Contracts();
        for (const auto& computer : devices) {
            CheckBounds(computer);
        }
        Replay(input, devices);
        std::cout << "Tile-atomic checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
