/**
 * @file float16.cc
 * @brief Compare binary16, bfloat16 and binary32 results against the matching Warp CPU expressions.
 */

#include "float16.h"

#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/nodes/scalar.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {
namespace {

/**
 * @brief Fixture labels in file order.
 */
constexpr std::array kNames{"scalar16.float16", "scalar16.bfloat16"};

/**
 * @brief Fixed sample rows per precision.
 */
constexpr unsigned kLanes = 37;

/**
 * @brief Three binary32 inputs, a classification payload and a binary32 upstream weight.
 */
constexpr unsigned kInputs = 5;

/**
 * @brief Operations with a Warp derivative, in the original forward column order.
 */
constexpr std::array<unsigned, 38> kDifferentiable{
    0,  1,  2,  3,  5,  6,  7,  8,  9,  10, 11, 12, 13, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 27, 28, 29, 30, 31, 32, 34, 35, 39, 40, 41, 42, 44, 45, 47};

/**
 * @brief Store narrow forward words followed by a triple of binary32 input gradients per operation.
 */
constexpr unsigned kForward = 51;
constexpr unsigned kColumns = kForward + 3 * kDifferentiable.size();

/**
 * @brief Build one kernel with a distinct result for every scalar overload.
 * @param bfloat Select bfloat16 instead of binary16.
 * @return Packed inputs and one output word per lane and operation.
 * @throws std::logic_error For invalid operations or a fixture layout mismatch.
 */
Kernel Program(bool bfloat) {
    return Kernel([=] {
        /*
         * Use the exact binary32 source words from Warp. Each operand
         * conversion is part of the computation on the selected device.
         */
        const auto table = Table("inputs"), output = AtomicBuffer("result", kLanes * kColumns);
        const auto base = Tid() * UInt(kInputs), out = Tid() * UInt(kColumns);
        const auto read    = [&](unsigned index) { return ReadWord(table, base + UInt(index)); };
        const auto convert = [&](Value x) { return bfloat ? BFloat16(x) : Float16(x); };
        const std::array inputs{AsFloat(read(0)), AsFloat(read(1)), AsFloat(read(2))};
        const auto       x = convert(inputs[0]), y = convert(inputs[1]), t = convert(inputs[2]);
        const auto       e    = bfloat ? AsBFloat16(read(3)) : AsFloat16(read(3));
        const auto       seed = AsFloat(read(4));

        /*
         * Match Warp's cast of a classified boolean to the tested type.
         */
        unsigned                    column = 0;
        std::array<Value, kForward> values{};
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            auto result = Exercised::Apply(name, args);
            if (name == "isnan" || name == "isinf" || name == "isfinite") {
                result = convert(Select(result, Constant(1), Constant(0)));
            }
            values.at(column) = result;
            (void)AtomicExchange(output, out + UInt(column++), Bits16(result));
        };
        call("add", {x, y});
        call("sub", {x, y});
        call("mul", {x, y});
        call("div", {x, y});
        call("floordiv", {x, y});
        call("mod", {x, y});
        call("neg", {x});
        call("pos", {x});
        call("abs", {x});
        call("acos", {x});
        call("asin", {x});
        call("atan", {x});
        call("atan2", {x, y});
        call("cbrt", {x});
        call("ceil", {x});
        call("clamp", {x, t, y});
        call("copysign", {y, x});
        call("cos", {x});
        call("cosh", {x});
        call("degrees", {x});
        call("erf", {x});
        call("erfc", {x});
        call("erfcinv", {t});
        call("erfinv", {t});
        call("exp", {x});
        call("floor", {x});
        call("frac", {x});
        call("lerp", {x, y, t});
        call("log", {y});
        call("log10", {y});
        call("log2", {y});
        call("max", {x, y});
        call("min", {x, y});
        call("nonzero", {x});
        call("pow", {y, x});
        call("radians", {x});
        call("rint", {x});
        call("round", {x});
        call("sign", {x});
        call("sin", {x});
        call("sinh", {x});
        call("smoothstep", {t, y, x});
        call("sqrt", {y});
        call("step", {x});
        call("tan", {x});
        call("tanh", {x});
        call("trunc", {x});
        call("value", {x});
        call("isfinite", {e});
        call("isinf", {e});
        call("isnan", {e});

        /*
         * Differentiate a fresh widened output at a time. Each pass checks
         * both conversion directions and zero gradients of unused inputs.
         */
        for (auto index : kDifferentiable) {
            const auto slopes = Gradients(Float(values[index]), inputs, seed);
            for (auto slope : slopes) {
                (void)AtomicExchange(output, out + UInt(column++), AsUInt(slope));
            }
        }
        if (column != kColumns) {
            throw std::logic_error("Wrong 16-bit scalar result count");
        }
    });
}

/**
 * @brief Three finite values and three full-range remainder pairs.
 */
constexpr unsigned kWideInputs = 9;

/**
 * @brief Binary32 operations plus three exceptional remainder checks.
 */
constexpr unsigned kWideColumns = 31;

/**
 * @brief Compare binary32 math and ordered pairs of exceptional remainder arguments.
 * @return Kernel reading three numerical inputs and three pairs of raw words per lane.
 * @throws std::logic_error For invalid graph operations or an unexpected column count.
 */
Kernel Binary32() {
    return Kernel([] {
        /*
         * Raw operands include signaling NaNs. Do not convert them on
         * the host before invoking the device remainder operation.
         */
        const auto table = Table("inputs"), output = AtomicBuffer("result", kLanes * kWideColumns);
        const auto base = Tid() * UInt(kWideInputs), out = Tid() * UInt(kWideColumns);
        const auto read = [&](unsigned index) {
            return AsFloat(ReadWord(table, base + UInt(index)));
        };
        const auto x = read(0), y = read(1), t = read(2), e = read(3);
        unsigned   column = 0;
        const auto call   = [&](std::string_view name, std::initializer_list<Value> args) {
            auto result = Exercised::Apply(name, args);
            if (name == "isnan" || name == "isinf" || name == "isfinite") {
                result = Select(result, Constant(1), Constant(0));
            }
            (void)AtomicExchange(output, out + UInt(column++), AsUInt(result));
        };
        call("add", {x, y});
        call("sub", {x, y});
        call("mul", {x, y});
        call("div", {x, y});
        call("floordiv", {x, y});
        call("mod", {x, y});
        call("neg", {x});
        call("pos", {x});
        call("abs", {x});
        call("cbrt", {x});
        call("ceil", {x});
        call("clamp", {x, t, y});
        call("copysign", {y, x});
        call("floor", {x});
        call("frac", {x});
        call("lerp", {x, y, t});
        call("nonzero", {x});
        call("rint", {x});
        call("round", {x});
        call("sign", {x});
        call("smoothstep", {t, y, x});
        call("sqrt", {y});
        call("step", {x});
        call("trunc", {x});
        call("value", {x});
        call("isfinite", {e});
        call("isinf", {e});
        call("isnan", {e});
        for (unsigned i = 3; i < kWideInputs; i += 2) {
            call("mod", {read(i), read(i + 1)});
        }
        if (column != kWideColumns) {
            throw std::logic_error("Wrong binary32 scalar column count");
        }
    });
}

/**
 * @brief Number of random instructions following the conversion checks.
 */
constexpr unsigned kSteps = 32;

/**
 * @brief Seven independent bit checks precede each random chain.
 */
constexpr unsigned kStride = kSteps + 7;

/**
 * @brief Match the bounded producer chunks, including a short final chunk.
 */
constexpr unsigned kBatch = 8192;

/**
 * @brief Generate one conversion and arithmetic graph for each floating format.
 * @param bfloat Use bfloat16 for storage and intermediate rounding.
 * @param seed Random program seed.
 * @return A kernel taking an absolute lane offset and binary32 input words.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel Chain(bool bfloat, std::uint32_t seed) {
    return Kernel([=] {
        /*
         * Visit every 16-bit encoding in order, including NaN payloads.
         * Binary32 candidates come from a separate table of boundaries
         * and random words supplied by the independent Warp producer.
         */
        const auto table = Table("source"), result = AtomicBuffer("result", kBatch * kStride);
        const auto lane = Tid(), index = ToUInt(Param("start")) + lane;
        const auto out   = lane * UInt(kStride);
        const auto state = RandInit(UInt(seed), index), divisor = RandU(state);
        const auto bits = [&](Value word) { return bfloat ? AsBFloat16(word) : AsFloat16(word); };
        const auto convert = [&](Value x) { return bfloat ? BFloat16(x) : Float16(x); };
        const auto raw = bits(index), candidate = AsFloat(ReadWord(table, lane));
        const auto small = bits(divisor % UInt(bfloat ? 0x7f80 : 0x7c00));
        const auto write = [&](unsigned column, Value word) {
            (void)AtomicExchange(result, out + UInt(column), word);
        };
        write(0, Bits16(raw));
        write(1, AsUInt(Float(raw)));
        write(2, Bits16(Abs(raw)));
        write(3, Bits16(-raw));
        write(4, Bits16(convert(candidate)));
        write(5, Bits16(raw % small));
        write(6, AsUInt(candidate % AsFloat(divisor)));

        /*
         * The previous result changes the next operand. Preserve the
         * state as a typed local so every update rounds before reuse.
         */
        const auto initial = Float(RandU(state) & UInt(65535)) * 0x1p-15f - 1.0f;
        const auto half = convert(Constant(0.5f)), one = convert(Constant(1));
        const auto current = Local(convert(initial));
        ForRange(UInt(kSteps), [&](Value step) {
            const auto x = current.Get(), code = RandU(state) % UInt(10);
            const auto word = RandU(state) ^ Bits16(x);
            const auto t = convert(Float(word & UInt(65535)) * 0x1p-16f), y = t + half;
            const auto test = [&](unsigned op) { return (code ^ UInt(op)) < UInt(1); };
            If(test(0), [&] { current.Set(x + y); });
            If(test(1), [&] { current.Set(x - y); });
            If(test(2), [&] { current.Set(x * y); });
            If(test(3), [&] { current.Set(x / y); });
            If(test(4), [&] { current.Set(Min(x, y)); });
            If(test(5), [&] { current.Set(Max(x, -y)); });
            If(test(6), [&] { current.Set(CopySign(x, t - half)); });
            If(test(7), [&] { current.Set(Abs(x)); });
            If(test(8), [&] { current.Set(x * (one - t) + y * t); });
            If(test(9), [&] { current.Set(Floor(x / y)); });
            (void)AtomicExchange(result, out + UInt(7) + step, Bits16(current.Get()));
        });
    });
}

/**
 * @brief Warp vector widths present in the fixture.
 */
constexpr std::array kWidths{2u, 3u, 4u, 6u};

/**
 * @brief Count component, scalar and square matrix observations.
 * @param width Component count.
 * @param half Select the full binary16 suite.
 * @return Exact output words per lane.
 */
unsigned VectorColumns(unsigned width, bool half) noexcept {
    const auto cross = width == 3;
    return half ? (17 + cross) * width + 10 + (2 + cross) * width * width : 7 * width + 3;
}

/**
 * @brief Build vector overloads using the same raw input bits as Warp.
 * @param width Vector length.
 * @param half Use binary16 instead of binary32.
 * @return A single kernel producing all columns in fixture order.
 * @throws std::logic_error For a graph or fixture shape error.
 */
Kernel VectorProgram(unsigned width, bool half) {
    const auto size = VectorColumns(width, half);
    return Kernel([=] {
        /*
         * Use a distinct exceptional vector for classification so the
         * numerical inputs can span both small and large finite values.
         */
        const auto table = Table("inputs"), output = AtomicBuffer("result", kLanes * size);
        const auto base = Tid() * UInt(3 * width), out = Tid() * UInt(size);
        const auto vector = [&](unsigned index) {
            std::vector<Value> components;
            for (unsigned i = 0; i < width; ++i) {
                const auto word = ReadWord(table, base + UInt(index * width + i));
                components.push_back(half ? AsFloat16(word) : AsFloat(word));
            }
            return Vec(components);
        };
        const auto x = vector(0), y = vector(1), e = vector(2), s = y[0];

        /*
         * The fixture stores classifications and positions as the vector's
         * element type. All possible positions are representable exactly.
         */
        unsigned   column = 0;
        const auto emit   = [&](Value value) {
            const auto word = half ? Bits16(value) : AsUInt(value);
            (void)AtomicExchange(output, out + UInt(column++), word);
        };
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            const auto values = Components(Exercised::Apply(name, args));
            const bool matrix = name == "diag" || name == "outer" || name == "skew";
            if (values.size() != (matrix ? width * width : width)) {
                throw std::logic_error("Wrong floating vector result shape");
            }
            for (auto value : values) {
                emit(value);
            }
        };
        call("neg", {x});
        call("pos", {x});
        call("mul", {x, s});
        call("mul", {s, x});
        call("div", {x, s});
        call("div", {s, y});
        call("mod", {x, y});
        if (half) {
            call("add", {x, y});
            call("sub", {x, y});
            call("abs", {x});
            call("sign", {x});
            call("min", {x, y});
            call("max", {x, y});
            call("cw_mul", {x, y});
            call("cw_div", {x, y});
            call("lerp", {x, y, s});
            call("normalize", {x});
            if (width == 3) {
                call("cross", {x, y});
            }
        }
        for (auto name : {"isfinite", "isinf", "isnan"}) {
            const auto flag =
                Select(Exercised::Apply(name, std::array{e}), Constant(1), Constant(0));
            emit(half ? Float16(flag) : flag);
        }
        if (half) {
            emit(Exercised::Apply("dot", std::array{x, y}));
            for (auto name : {"length", "length_sq", "min", "max"}) {
                emit(Exercised::Apply(name, std::array{x}));
            }
            emit(Float16(Float(Exercised::Apply("argmin", std::array{x}))));
            emit(Float16(Float(Exercised::Apply("argmax", std::array{x}))));
            call("diag", {x});
            call("outer", {x, y});
            if (width == 3) {
                call("skew", {x});
            }
        }
        if (column != size) {
            throw std::logic_error("Wrong floating vector column count");
        }
    });
}

}  // namespace

/**
 * @brief Verify each packed observation from one scalar or shaped group.
 * @param computer Selected adapter.
 * @param input Stream positioned at the first input of this group.
 * @param graph Program matching the layout.
 * @param label Stable identifier for the bit manifest.
 * @param inputs Input words per row.
 * @param columns Expected output words per row.
 * @throws std::runtime_error For incomplete or mismatched data.
 */
void ComparePacked(
    const Computer&  computer,
    std::istream&    input,
    const Kernel&    graph,
    std::string_view label,
    unsigned         inputs,
    unsigned         columns) {
    std::vector<std::uint32_t> table(kLanes * inputs), expected(kLanes * columns);
    std::vector<std::uint32_t> result(expected.size(), UINT32_MAX);
    for (unsigned lane = 0; lane < kLanes; ++lane) {
        for (auto& word : std::span(table).subspan(lane * inputs, inputs)) {
            input >> word;
        }
        for (auto& word : std::span(expected).subspan(lane * columns, columns)) {
            input >> word;
        }
        if (!input) {
            throw std::runtime_error("Invalid packed fixture");
        }
    }

    /*
     * Keep the manifest in column-major order even though device
     * stores put all observations of a single lane together.
     */
    const std::array tables{std::span<const std::uint32_t>(table)};
    const std::array outputs{std::span<std::uint32_t>(result)};
    computer.Run(graph, Dispatch{kLanes, {}, {}, {}, tables, outputs, {}});
    unsigned differences = 0;
    for (unsigned column = 0; column < columns; ++column) {
        for (unsigned lane = 0; lane < kLanes; ++lane) {
            const auto i = lane * columns + column;
            ObserveWord(label, result[i]);
            if (expected[i] != result[i] && ++differences <= 12) {
                std::cerr << label << " column " << column << " lane " << lane << " Warp 0x"
                          << std::hex << expected[i] << " device 0x" << result[i] << std::dec
                          << '\n';
            }
        }
    }
    if (differences) {
        throw std::runtime_error("Packed scalar or vector mismatch");
    }
}

/**
 * @brief Build typed scalar probes in reference file order.
 * @return One graph per floating format.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> FloatScalarProbes() {
    return {Program(false), Program(true), Binary32()};
}

/**
 * @brief Check every packed result against the pinned Warp kernels.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestFloatScalars(const Computer& computer) {
    std::ifstream input("benchmark/parallix/float16-reference.txt");
    const auto    graphs = FloatScalarProbes();
    for (unsigned group = 0; group < kNames.size(); ++group) {
        ComparePacked(computer, input, graphs[group], kNames[group], kInputs, kColumns);
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after 16-bit scalar samples");
    }
    std::ifstream wide("benchmark/parallix/float32-reference.txt");
    ComparePacked(computer, wide, graphs.back(), "scalar.float32", kWideInputs, kWideColumns);
    if ((wide >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after binary32 scalar samples");
    }
}

/**
 * @brief Check conversions, remainders and random chains first on CPU, then on every adapter.
 * @param computer Selected adapter.
 * @param input Binary Warp trace after its header.
 * @param seed Program seed.
 * @param lanes Program count per format.
 * @param steps Number of arithmetic operations per chain.
 * @param reference CPU observations shared with subsequent device runs.
 * @return Number of unequal words.
 * @throws std::runtime_error For an invalid trace, changed reference or dispatch failure.
 */
std::size_t TestFloat16Stress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference) {
    const auto& device = computer.Target();
    const bool  cpu    = device.backend_ == Backend::CPU;
    const auto  total  = lanes * kStride * 2;
    if (!lanes || lanes > 1000000 || steps != kSteps || (!cpu && reference.size() != total)) {
        throw std::runtime_error("Invalid 16-bit program header or missing CPU trace");
    }
    if (cpu) {
        reference.clear();
        reference.reserve(total);
    }

    /*
     * Reuse one table and output buffer per adapter. The source and result
     * blocks have independent lengths for the final, partially filled batch.
     */
    std::vector<std::uint32_t> table(kBatch), words(kStride * kBatch), expected(words.size());
    const std::array           outputs{std::span<std::uint32_t>(words)};
    std::size_t                differences = 0;
    for (unsigned group = 0; group < kNames.size(); ++group) {
        const auto kernel = Chain(group != 0, seed);
        for (unsigned start = 0; start < lanes; start += kBatch) {
            const auto count = std::min(lanes - start, kBatch), size = count * kStride;
            const auto offset = (group * lanes + start) * kStride;
            if (!input.read(reinterpret_cast<char*>(table.data()), count * sizeof(std::uint32_t)) ||
                !input.read(
                    reinterpret_cast<char*>(expected.data()), size * sizeof(std::uint32_t))) {
                throw std::runtime_error("Truncated 16-bit trace");
            }
            if (!cpu &&
                !std::equal(
                    expected.begin(), expected.begin() + size, reference.begin() + offset)) {
                throw std::runtime_error("16-bit reference changed after CPU verification");
            }

            /*
             * Offset the two formats by a multiple of 65536 to keep the
             * same exhaustive payload order with independent random streams.
             */
            std::ranges::fill(words, UINT32_MAX);
            const std::array params{static_cast<float>(group * 1048576 + start)};
            const std::array inputs{std::span<const std::uint32_t>(table).first(count)};
            computer.Run(kernel, Dispatch{count, {}, params, {}, inputs, outputs, {}});
            for (unsigned i = 0; i < size; ++i) {
                const auto target = cpu ? expected[i] : reference[offset + i];
                if (words[i] != target && ++differences <= 8) {
                    std::cerr << Name(device.backend_) << " seed " << seed << ' ' << kNames[group]
                              << " program " << start + i / kStride << " column " << i % kStride
                              << (cpu ? " Warp 0x" : " CPU 0x") << std::hex << target
                              << " actual 0x" << words[i] << std::dec << '\n';
                }
            }
            if (cpu) {
                reference.insert(reference.end(), words.begin(), words.begin() + size);
            }
        }
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after 16-bit trace");
    }
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << total << ',' << differences << ",float16\n";
    return differences;
}

/**
 * @brief Build the binary16 and binary32 vector kernels in fixture order.
 * @return One kernel per precision and length.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> FloatVectorProbes() {
    std::vector<Kernel> graphs;
    for (const auto half : {true, false}) {
        for (auto width : kWidths) {
            graphs.push_back(VectorProgram(width, half));
        }
    }
    return graphs;
}

/**
 * @brief Check every component of the vector, scalar and matrix outputs.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestFloatVectors(const Computer& computer) {
    std::ifstream input("benchmark/parallix/vector-float-reference.txt");
    const auto    graphs = FloatVectorProbes();
    unsigned      group  = 0;
    for (const auto half : {true, false}) {
        for (auto width : kWidths) {
            const auto label =
                std::string("floatvec.") + (half ? "float16." : "float32.") + std::to_string(width);
            ComparePacked(
                computer, input, graphs[group++], label, width * 3, VectorColumns(width, half));
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after floating vector samples");
    }
}

}  // namespace XOS::Parallix
