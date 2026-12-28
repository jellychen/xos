/**
 * @file vector-integer.cc
 * @brief Compare signed and unsigned vector expressions with original Warp CPU kernels.
 */

#include "vector-integer.h"

#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/linear.h>

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {
namespace {

/**
 * @brief Input groups in fixture order. Each type has widths two, three and four.
 */
constexpr std::array kTypes{
    IntegerType::I8,
    IntegerType::U8,
    IntegerType::I16,
    IntegerType::U16,
    IntegerType::I32,
    IntegerType::U32,
    IntegerType::I64,
    IntegerType::U64};

/**
 * @brief Scalar names used in the observation labels.
 */
constexpr std::array
    kNames{"int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64"};

/**
 * @brief One input row per lane including zero, ties and signed endpoints.
 */
constexpr unsigned kLanes = 37;

/**
 * @brief Count vector components and six reductions before splitting wide values.
 * @param width Components per input vector.
 * @return Number of scalar outputs per lane.
 */
constexpr unsigned OutputSize(unsigned width) noexcept {
    return (21 + (width == 3)) * width + 6;
}

/**
 * @brief Build vector operations on device words without passing through a floating type.
 * @param group Integer type index in the fixture.
 * @param width Vector length.
 * @return A graph with one packed table and one word output.
 * @throws std::logic_error For an invalid graph or unexpected result shape.
 */
Kernel Program(unsigned group, unsigned width) {
    const auto     type  = kTypes[group];
    const bool     wide  = group >= 6;
    const unsigned words = wide ? 2 : 1;
    const auto     size  = OutputSize(width) * words;
    return Kernel([=] {
        /*
         * Read bounded arithmetic inputs, full bit patterns, and shifts
         * separately to avoid undefined signed overflow and invalid shifts.
         */
        const auto table = Table("inputs"), output = AtomicBuffer("result", kLanes * size);
        const auto base   = Tid() * UInt(width * words * 5);
        const auto vector = [&](unsigned index) {
            std::vector<Value> components;
            for (unsigned i = 0; i < width; ++i) {
                const auto offset = base + UInt((index * width + i) * words);
                const auto low    = ReadWord(table, offset);
                components.push_back(
                    wide ? Integer(type, low, ReadWord(table, offset + UInt(1)))
                         : Integer(type, low));
            }
            return Vec(components);
        };
        const auto x = vector(0), y = vector(1), u = vector(2), v = vector(3), shift = vector(4);
        const auto scale = y[0], ones = Vec(width, Integer(type, 1));

        /*
         * Keep every component, including the high halves of signed results.
         * Warp returns unsigned positions. The fixture widens them to the
         * input storage type, which is exact for all tested lengths.
         */
        unsigned   column = 0;
        const auto out    = Tid() * UInt(size);
        const auto emit   = [&](Value scalar, bool position) {
            (void)AtomicExchange(output, out + UInt(column++), LowWord(scalar));
            if (wide) {
                (void)AtomicExchange(
                    output, out + UInt(column++), position ? UInt(0) : HighWord(scalar));
            }
        };
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            const auto result = Exercised::Apply(name, args);
            if (name == "dot" || name == "length_sq" ||
                (args.size() == 1 &&
                 (name == "min" || name == "max" || name == "argmin" || name == "argmax"))) {
                emit(result, name == "argmin" || name == "argmax");
            } else {
                const auto components = Components(result);
                if (components.size() != width) {
                    throw std::logic_error("Wrong integer vector shape");
                }
                for (auto component : components) {
                    emit(component, false);
                }
            }
        };
        call("add", {x, y});
        call("sub", {x, y});
        call("neg", {x});
        call("pos", {x});
        call("abs", {x});
        call("sign", {u});
        call("min", {u, v});
        call("max", {u, v});
        call("cw_mul", {x, y});
        call("cw_div", {x, y});
        call("mul", {x, scale});
        call("mul", {scale, x});
        call("div", {x, scale});
        call("div", {scale, y});
        call("mod", {x, y});
        call("bit_and", {u, v});
        call("bit_or", {u, v});
        call("bit_xor", {u, v});
        call("invert", {u});
        call("lshift", {ones, shift});
        call("rshift", {u, shift});
        if (width == 3) {
            call("cross", {x, y});
        }
        call("dot", {x, y});
        call("length_sq", {x});
        call("min", {u});
        call("max", {u});
        call("argmin", {u});
        call("argmax", {u});
        if (column != size) {
            throw std::logic_error("Wrong integer vector result count");
        }
    });
}

}  // namespace

/**
 * @brief Generate one kernel per scalar type and vector length.
 * @return Programs in the order of the pinned Warp fixture.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> IntegerVectorProbes() {
    std::vector<Kernel> graphs;
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        for (unsigned width = 2; width <= 4; ++width) {
            graphs.push_back(Program(group, width));
        }
    }
    return graphs;
}

/**
 * @brief Check all result columns against concrete Warp CPU vector overloads.
 * @param computer Device chosen by the caller.
 * @throws std::runtime_error For malformed input or any differing word.
 */
void TestIntegerVectors(const Computer& computer) {
    std::ifstream input("benchmark/parallix/vector-integer-reference.txt");
    const auto    graphs = IntegerVectorProbes();
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        const auto words = group >= 6 ? 2u : 1u;
        for (unsigned width = 2; width <= 4; ++width) {
            const auto stride = words * width * 5, size = words * OutputSize(width);
            const auto label = std::string("vec") + std::to_string(width) + "." + kNames[group];
            std::vector<std::uint32_t> table(kLanes * stride), expected(kLanes * size);
            std::vector<std::uint32_t> result(expected.size(), UINT32_MAX);
            for (unsigned lane = 0; lane < kLanes; ++lane) {
                for (auto& word : std::span(table).subspan(lane * stride, stride)) {
                    input >> word;
                }
                for (auto& word : std::span(expected).subspan(lane * size, size)) {
                    input >> word;
                }
                if (!input) {
                    throw std::runtime_error("Invalid integer vector fixture");
                }
            }

            /*
             * Compare in column-major order, matching the manifest. Only
             * independently computed outputs enter the observed stream.
             */
            const std::array tables{std::span<const std::uint32_t>(table)};
            const std::array outputs{std::span<std::uint32_t>(result)};
            computer.Run(
                graphs[group * 3 + width - 2], Dispatch{kLanes, {}, {}, {}, tables, outputs, {}});
            for (unsigned column = 0; column < size; ++column) {
                for (unsigned lane = 0; lane < kLanes; ++lane) {
                    const auto i = lane * size + column;
                    ObserveWord(label, result[i]);
                    if (expected[i] != result[i]) {
                        std::cerr << label << " column " << column << " lane " << lane << " Warp 0x"
                                  << std::hex << expected[i] << " device 0x" << result[i]
                                  << std::dec << '\n';
                        throw std::runtime_error("Integer vector mismatch");
                    }
                }
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after integer vector samples");
    }
}

}  // namespace XOS::Parallix
