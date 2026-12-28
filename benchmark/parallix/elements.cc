/**
 * @file elements.cc
 * @brief Compare element gathers and scattered gradients against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/nodes/vector.h>

#include <algorithm>
#include <array>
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
 * @brief Select one element per thread and propagate the incoming output weight.
 * @param name Warp program identifier.
 * @param lanes Number of input positions, padded to complete workgroups.
 * @param width Combined input component and seed count.
 * @return Graph writing the result and every individual input derivative.
 * @throws std::logic_error For a changed element shape or invalid recording.
 */
Kernel Probe(std::string_view name, unsigned lanes, unsigned width) {
    return Kernel([&] {
        /*
         * Keep each component independent so a row or column permutation
         * changes both the forward result and the selected derivative.
         */
        const auto table  = Table("input");
        const auto output = AtomicBuffer("output", lanes * width);
        const auto index  = Tid() * UInt(width);
        const auto read   = [&](unsigned i) { return AsFloat(ReadWord(table, index + UInt(i))); };
        const auto count  = width - (name == "row" ? 3 : 1);
        std::vector<Value> fields;
        for (unsigned i = 0; i < count; ++i) {
            fields.push_back(read(i));
        }
        const auto      input = count == 1   ? fields.front()
                                : count == 3 ? Vec(fields)
                                             : Mat(2, 3, fields);
        const auto      raw   = TileFromLanes({64}, input);
        const TileShape shape = name == "component" ? TileShape{4, 4, 4}
                                : name == "scalar"  ? TileShape{2, 2, 2, 2, 4}
                                                    : TileShape{2, 4, 4, 2};
        const auto      tile  = TileReshape(raw, shape);
        if (TileShapeOf(tile) != shape) {
            throw std::logic_error("Incorrect tile shape");
        }

        /*
         * Rotate between 1, 4, 16 and 64 distinct source locations.
         * Each repetition contributes a separate weight to the same component.
         */
        const auto         g      = Tid() / UInt(64);
        const auto         period = UInt(1) << (UInt(2) * (g % UInt(4)));
        const auto         phase  = g + TileLane() % period;
        const auto         lane   = (UInt(17) * phase + UInt(13)) % UInt(64);
        const auto         row    = (phase / UInt(3) + g / UInt(64)) % UInt(2);
        const auto         column = (phase + g / UInt(64)) % UInt(3);
        std::vector<Value> args{tile};
        auto               stride = 64;
        for (auto extent : shape) {
            stride /= extent;
            args.push_back(lane / UInt(stride) % UInt(extent));
        }
        if (count == 6) {
            args.push_back(row);
        }
        if (count != 1 && name != "row") {
            args.push_back(column);
        }
        const auto result   = Warp::Apply("tile_extract", args);
        const auto seed     = name == "row" ? Vec({read(6), read(7), read(8)}) : read(count);
        const auto gradient = Grad(result, input, seed);
        const auto store    = [&](unsigned i, Value value) {
            (void)AtomicExchange(output, index + UInt(i), AsUInt(value));
        };
        for (unsigned i = 0; i < width - count; ++i) {
            const auto component = name == "row" ? result[i] : result;
            store(i, component);
        }
        for (unsigned i = 0; i < count; ++i) {
            const auto value = count == 1   ? gradient
                               : count == 3 ? gradient[i]
                                            : gradient[i / 3][i % 3];
            store(width - count + i, value);
        }
    });
}

/**
 * @brief Reject invalid ranks, axis types and component layouts.
 * @throws std::runtime_error If a malformed expression builds successfully.
 */
void Contracts() {
    const auto reject = [](auto call) {
        try {
            (void)Kernel([&] {
                Buffer("result").Store(Tid(), Constant(0));
                const auto vector = TileFromLanes({2, 3}, Vec(3, Constant(1)));
                call(vector);
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid component access accepted");
    };
    reject([](Value tile) { (void)TileExtract(tile, {UInt(1)}); });
    reject([](Value tile) { (void)TileExtract(tile, {UInt(0), UInt(1), UInt(2), UInt(0)}); });
    reject([](Value tile) { (void)TileExtract(tile, {UInt(0), UInt(1), Constant(0)}); });
    reject([](Value tile) { TileAssign(tile, TileFromLanes({2, 3}, Vec(2, Constant(0)))); });
    reject([](Value tile) { (void)TileReshape(tile, {1, 1, 1, 1, 2, 3}); });
    reject([](Value tile) { (void)TileMatMul(tile, TileTranspose(tile)); });
}

/**
 * @brief Verify aliasing, invalid reads and reverse routing through a resident expression.
 * @param computer Device used for the upload, expression and final readback.
 * @throws std::runtime_error For extra transfers or incorrect values or gradients.
 */
void CheckViews(const Computer& computer) {
    /*
     * Store distinct lane values. Reverse a short vector tile in place,
     * preserving a snapshot from before the first aliasing assignment.
     */
    std::array<float, 64> data{};
    for (unsigned i = 0; i < data.size(); ++i) {
        data[i] = static_cast<float>(i + 1);
    }
    const auto input                        = computer.Upload(data);
    const auto before                       = computer.ArrayTransfers();
    const auto [values, gradients, invalid] = computer.Map(input, [](Value x) {
        const auto base = TileFromLanes({1, 1, 1, 2, 3}, Vec({x, x * 2.f}));
        const auto tile = TileSqueeze(base, {0, 1, 2});
        const auto old  = TileExtract(tile, {UInt(0), UInt(1)})[0];
        TileAssign(tile, TileView(tile, {1, 2}, {2, 3}, {-1, -1}));
        const auto alias  = TileTranspose(tile);
        const auto value  = TileExtract(alias, {UInt(1), UInt(0), UInt(1)});
        const auto result = old + value;
        const auto miss   = TileExtract(tile, {UInt(0), UInt(1), UInt(UINT32_MAX)}) +
                            TileExtract(tile, {UInt(UINT32_MAX), UInt(0), UInt(0)});
        return Vector3{result + TileRead(alias)[0], Grad(result, x), miss + Grad(miss, x)};
    });
    const auto after                        = computer.ArrayTransfers();
    if (before.downloaded_bytes_ != after.downloaded_bytes_ ||
        before.uploaded_bytes_ != after.uploaded_bytes_) {
        throw std::runtime_error("Unexpected transfer during element selection");
    }

    /*
     * All 64 lanes select old lane 1 and twice old lane 4.
     * The transposed alias contributes only to the observed forward column.
     */
    const auto           forward = values.Get(), adjoint = gradients.Get(), zeros = invalid.Get();
    constexpr std::array kOrder{6, 3, 5, 2, 4, 1};
    for (unsigned i = 0; i < data.size(); ++i) {
        const auto expected = 12 + (i < kOrder.size() ? kOrder[i] : 0);
        const auto slope    = i == 1 ? 64 : i == 4 ? 128 : 0;
        if (forward.at(i) != expected || adjoint.at(i) != slope || zeros.at(i) != 0) {
            throw std::runtime_error("Invalid tile view result at lane " + std::to_string(i));
        }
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
            throw std::runtime_error("Invalid elements reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from elements-reference.py.
 * @param devices Ordered execution targets.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices) {
    unsigned lanes = 0, seed = 0;
    if (!(stream >> lanes >> seed) || lanes % 64 || lanes < 512 || lanes > 1000000) {
        throw std::runtime_error("Invalid elements batch");
    }
    /*
     * Width includes one seed per output component. Each input element
     * receives a gradient with its original vector or matrix shape.
     */
    constexpr std::array kNames{"vector", "row", "component", "matrix", "scalar"};
    constexpr std::array kWidths{4u, 9u, 7u, 7u, 2u};
    unsigned             total = 0;
    for (std::size_t test = 0; test < kNames.size(); ++test) {
        std::string name;
        if (!(stream >> name) || name != kNames[test]) {
            throw std::runtime_error("Unexpected element program");
        }
        const auto width    = kWidths[test];
        const auto input    = Words(stream, lanes * width);
        const auto expected = Words(stream, lanes * width);
        const auto kernel   = Probe(name, lanes, width);
        for (const auto& computer : devices) {
            /*
             * Poison even zero result slots. A missing write must always fail.
             */
            const auto& device = computer.Target();
            auto        output = expected;
            for (auto& word : output) {
                word = ~word;
            }
            const std::array tables{std::span(input)};
            const std::array buffers{std::span(output)};
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers});
            unsigned errors = 0;
            for (std::size_t i = 0; i < output.size(); ++i) {
                if (output[i] != expected[i] && ++errors <= 10) {
                    std::cerr << name << " " << Name(device.backend_) << " row " << i / width
                              << " field " << i % width << " expected " << expected[i] << " actual "
                              << output[i] << '\n';
                }
            }
            total += errors;
            std::cout << "PARALLIX_ELEMENTS," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << lanes << ',' << seed << ',' << output.size() << ','
                      << errors;
            if (lanes == 512 && seed == 3967129) {
                for (auto word : output) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Elements comparison failed");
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
        std::ifstream input(argc == 3 ? argv[2] : "benchmark/parallix/elements-reference.txt");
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
            CheckViews(computer);
        }
        Replay(input, devices);
        std::cout << "Elements checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
