/**
 * @file integer-adjoint.cc
 * @brief Compare integer array gradients and mixed floating branches to Warp CPU Tape.
 */

#include "integer-adjoint.h"

#include "comparison.h"
#include "float16.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/linear.h>

#include <array>
#include <fstream>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::Parallix {
namespace {

/**
 * @brief Ordered scalar type and fixture label pairs, repeated at four widths.
 */
constexpr std::array<std::pair<IntegerType, std::string_view>, 8> kTypes{
    {{IntegerType::I8, "int8"},
     {IntegerType::U8, "uint8"},
     {IntegerType::I16, "int16"},
     {IntegerType::U16, "uint16"},
     {IntegerType::I32, "int32"},
     {IntegerType::U32, "uint32"},
     {IntegerType::I64, "int64"},
     {IntegerType::U64, "uint64"}}
};

/**
 * @brief Word offsets in a 37-lane group, with controls only in the scalar cases.
 */
struct Layout {
    /**
     * @brief Number of words per integer scalar or component.
     */
    unsigned words_;

    /**
     * @brief Input words per lane including the nonuniform seeds.
     */
    unsigned stride_;

    /**
     * @brief Number of primal result words before the first gradient.
     */
    unsigned forward_;

    /**
     * @brief Total primal and derivative words per lane.
     */
    unsigned columns_;
};

/**
 * @brief Count typed integer results and independent derivatives of every operand.
 * @param type Integer precision and sign.
 * @param width Scalar or vector length in the range one through four.
 * @return Group layout including integer conversion and branch controls.
 */
Layout Shape(IntegerType type, unsigned width) noexcept {
    const auto words = type == IntegerType::I64 || type == IntegerType::U64 ? 2u : 1u;
    if (width == 1) {
        return {words, 4 * words + 3, 12 * words + 3, 36 * words + 7};
    }

    /*
     * A three-vector adds a cross product with two vector arguments.
     * Four reductions return scalars and four operations use scalar factors.
     */
    const auto forward   = ((13 + (width == 3)) * width + 4) * words;
    const auto gradients = ((24 + 2 * (width == 3)) * width + 4) * words;
    return {words, (3 * width + 1) * words, forward, forward + gradients};
}

/**
 * @brief Build a single device graph for all probes of this type and rank.
 * @param type Integer representation.
 * @param width Number of elements, one for a scalar.
 * @return Graph with one input word table and one disjoint result binding.
 * @throws std::logic_error For invalid signatures, derivatives or layout.
 */
Kernel Program(IntegerType type, unsigned width) {
    const auto layout = Shape(type, width);
    return Kernel([=] {
        /*
         * Load x, y, a distinct scalar factor and one seed component per axis.
         * The first seed also weights reductions. No integer passes through f32.
         */
        const auto table = Table("inputs"), result = AtomicBuffer("result", 37 * layout.columns_);
        const auto base = Tid() * UInt(layout.stride_), out = Tid() * UInt(layout.columns_);
        const auto read = [&](unsigned i) {
            const auto word = base + UInt(i * layout.words_);
            const auto lo   = ReadWord(table, word);
            return layout.words_ == 1 ? Integer(type, lo)
                                      : Integer(type, lo, ReadWord(table, word + UInt(1)));
        };
        const auto argument = [&](unsigned start) {
            if (width == 1) {
                return read(start);
            }
            std::vector<Value> parts;
            for (unsigned i = 0; i < width; ++i) {
                parts.push_back(read(start + i));
            }
            return Vec(parts);
        };
        const auto x = argument(0), y = argument(width);
        const auto scalar = read(2 * width), weight = argument(2 * width + 1);
        const auto unit = width == 1 ? weight : weight[0];

        /*
         * Keep both raw words and their exact positions even when every
         * lane contributes zero. The host poisons the entire destination.
         */
        unsigned   forward = 0, gradient = layout.forward_;
        const auto emit = [&](unsigned& slot, Value word) {
            (void)AtomicExchange(result, out + UInt(slot++), word);
        };
        const auto integer = [&](unsigned& slot, Value value) {
            emit(slot, LowWord(value));
            if (layout.words_ == 2) {
                emit(slot, HighWord(value));
            }
        };
        const auto append = [&](unsigned& slot, Value value, bool vector) {
            if (vector) {
                const auto components = Components(value);
                if (components.size() != width) {
                    throw std::logic_error("Incorrect integer gradient width");
                }
                for (auto component : components) {
                    integer(slot, component);
                }
            } else {
                integer(slot, value);
            }
        };
        const auto check =
            [&](std::string_view name, std::initializer_list<Value> args, bool reduced = false) {
                const auto output = Exercised::Apply(name, args);
                append(forward, output, width > 1 && !reduced);
                const auto slopes = Gradients(output, args, reduced ? unit : weight);
                unsigned   i      = 0;
                for (auto arg : args) {
                    const bool vector = width > 1 && arg.index_ != scalar.index_;
                    append(gradient, slopes.at(i++), vector);
                }
            };

        /*
         * A separate reverse sweep per call prevents cancellation between
         * independent outputs. The order matches the typed Warp CPU kernels.
         */
        check("add", {x, y});
        check("sub", {x, y});
        if (width == 1) {
            check("mul", {x, y});
            check("div", {x, y});
            check("mod", {x, y});
            check("pos", {x});
            check("neg", {x});
            check("abs", {x});
            check("min", {x, y});
            check("max", {x, y});
            check("clamp", {x, y, scalar});
            check("where", {x, y, scalar});

            /*
             * Detect an overbroad stop-gradient by combining the integer
             * condition and coefficient with two real differentiable inputs.
             */
            const auto control = [&](unsigned i) {
                return AsFloat(ReadWord(table, base + UInt(layout.stride_ - 3 + i)));
            };
            const auto a = control(0), b = control(1), seed = control(2);
            const auto branch    = Exercised::Apply("where", std::array{x, a, b});
            const auto mixed     = branch * a + Float(x) * b;
            const auto converted = ToUInt(a);
            const auto back      = Float(converted) + a * 2.0f;
            emit(forward, AsUInt(mixed));
            emit(forward, converted);
            emit(forward, AsUInt(back));
            const auto slopes = Gradients(mixed, std::array{x, a, b}, seed);
            integer(gradient, slopes.at(0));
            emit(gradient, AsUInt(slopes.at(1)));
            emit(gradient, AsUInt(slopes.at(2)));
            emit(gradient, AsUInt(Grad(converted, a)));
            emit(gradient, AsUInt(Grad(back, a, seed)));
        } else {
            check("neg", {x});
            check("pos", {x});
            check("abs", {x});
            check("min", {x, y});
            check("max", {x, y});
            check("cw_mul", {x, y});
            check("cw_div", {x, y});
            check("mul", {x, scalar});
            check("mul", {scalar, x});
            check("div", {x, scalar});
            check("div", {scalar, y});
            if (width == 3) {
                check("cross", {x, y});
            }
            check("dot", {x, y}, true);
            check("length_sq", {x}, true);
            check("min", {x}, true);
            check("max", {x}, true);
        }
        if (forward != layout.forward_ || gradient != layout.columns_) {
            throw std::logic_error("Incorrect integer adjoint column layout");
        }
    });
}

}  // namespace

/**
 * @brief Build the integer input-gradient probes in fixture order.
 * @return One graph per integer precision and component count.
 * @throws std::logic_error For a rejected operation or shape.
 */
std::vector<Kernel> IntegerAdjointProbes() {
    std::vector<Kernel> programs;
    for (const auto& entry : kTypes) {
        for (unsigned width = 1; width <= 4; ++width) {
            programs.push_back(Program(entry.first, width));
        }
    }
    return programs;
}

/**
 * @brief Compare scalar, vector and mixed array adjoints to Warp CPU.
 * @param computer Selected execution device.
 * @throws std::runtime_error For missing samples or differing results.
 */
void TestIntegerAdjoints(const Computer& computer) {
    std::ifstream input("benchmark/parallix/integer-adjoint-reference.txt");
    const auto    programs = IntegerAdjointProbes();
    unsigned      index    = 0;
    for (const auto& [type, name] : kTypes) {
        for (unsigned width = 1; width <= 4; ++width) {
            const auto layout = Shape(type, width);
            const auto label  = "intgrad." + std::string(name) + "." + std::to_string(width);
            ComparePacked(
                computer, input, programs[index++], label, layout.stride_, layout.columns_);
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing integer derivative samples");
    }
}

}  // namespace XOS::Parallix
