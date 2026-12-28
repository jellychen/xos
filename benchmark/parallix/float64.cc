/**
 * @file float64.cc
 * @brief Compare both words of each binary64 output and independent derivative with Warp.
 */

#include "float64.h"

#include "comparison.h"
#include "float16.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>

#include <array>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {
namespace {

/**
 * @brief Fixture order and number of binary64 results including partials.
 */
constexpr std::array<std::pair<std::string_view, unsigned>, 31> kCases{
    {
     {"add", 4},   {"sub", 4},      {"mul", 4},     {"div", 4},        {"floordiv", 1},
     {"mod", 4},   {"neg", 4},      {"pos", 4},     {"abs", 4},        {"ceil", 1},
     {"clamp", 4}, {"copysign", 4}, {"degrees", 4}, {"floor", 1},      {"frac", 1},
     {"lerp", 4},  {"max", 4},      {"min", 4},     {"nonzero", 1},    {"radians", 4},
     {"rint", 1},  {"round", 1},    {"sign", 1},    {"smoothstep", 4}, {"sqrt", 4},
     {"step", 1},  {"trunc", 1},    {"value", 4},   {"isfinite", 1},   {"isinf", 1},
     {"isnan", 1},
     }
};

/**
 * @brief Invoke the registered overload with the same operand order as Warp.
 * @param name Unqualified builtin name.
 * @param x First input.
 * @param y Second input.
 * @param t Third input.
 * @return Result, with predicates represented as double precision zero or one.
 * @throws std::logic_error For unsupported operand types.
 */
Value Evaluate(std::string_view name, Value x, Value y, Value t) {
    if (name == "clamp") {
        return Exercised::Apply(name, std::array{x, t, y});
    }
    if (name == "lerp") {
        return Exercised::Apply(name, std::array{x, y, t});
    }
    if (name == "smoothstep") {
        return Exercised::Apply(name, std::array{t, y, x});
    }
    if (name == "add" || name == "sub" || name == "mul" || name == "div" || name == "floordiv" ||
        name == "mod" || name == "copysign" || name == "max" || name == "min") {
        return Exercised::Apply(name, std::array{x, y});
    }
    const auto result = Exercised::Apply(name, std::array{x});
    return name.starts_with("is") ? Select(result, Float64(1), Float64(0)) : result;
}

}  // namespace

/**
 * @brief Isolate each operation so unrelated exceptional inputs cannot affect a gradient.
 * @return Kernels in reference order.
 * @throws std::logic_error For invalid scalar expressions.
 */
std::vector<Kernel> DoubleProbes() {
    std::vector<Kernel> graphs;
    for (const auto& [name, columns] : kCases) {
        graphs.push_back(Kernel([&] {
            const auto table = Table("inputs"), output = AtomicBuffer("result", 37 * columns * 2);
            const auto base = Tid() * UInt(4), out = Tid() * UInt(columns);
            const auto x = LoadFloat64(table, base), y = LoadFloat64(table, base + UInt(1));
            const auto t      = LoadFloat64(table, base + UInt(2));
            const auto result = Evaluate(name, x, y, t);
            if (columns > 1) {
                const auto seed     = LoadFloat64(table, base + UInt(3));
                const auto partials = Gradients(result, std::array{x, y, t}, seed);
                for (unsigned i = 0; i < 3; ++i) {
                    StoreFloat64(output, out + UInt(i + 1), partials.at(i));
                }
            }
            StoreFloat64(output, out, result);
        }));
    }
    return graphs;
}

/**
 * @brief Check both raw words of each result without host floating conversions.
 * @param computer Selected execution device.
 * @throws std::runtime_error For invalid fixtures or mismatches.
 */
void TestDouble(const Computer& computer) {
    /*
     * Check that host double spans, literal precision, local pairs and a
     * shared gradient work through the public single-dispatch interface.
     */
    const std::array          source{1.0, 2.0, -4.0};
    const std::vector<double> factors{2, -1, 0.5};
    const auto [scaled, shifted, slope] =
        computer.MapHost(std::span(source), factors, [](Value x, Value y) {
            const auto square  = x * x;
            const auto scratch = Local(y);
            scratch.Set(x * scratch.Get());
            return std::array{scratch.Get(), x * 0x1.0000000000001p0, Grad(square, x)};
        });
    for (unsigned i = 0; i < source.size(); ++i) {
        if (scaled[i] != source[i] * factors[i] || shifted[i] != source[i] * 0x1.0000000000001p0 ||
            slope[i] != 2 * source[i]) {
            throw std::runtime_error("Double Map lost precision or aliased its input");
        }
    }
    std::ifstream input("benchmark/parallix/float64-reference.txt");
    const auto    graphs = DoubleProbes();
    unsigned      index  = 0;
    for (const auto& [name, columns] : kCases) {
        ComparePacked(
            computer, input, graphs[index++], "scalar64." + std::string(name), 8, 2 * columns);
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after binary64 samples");
    }
}

}  // namespace XOS::Parallix
