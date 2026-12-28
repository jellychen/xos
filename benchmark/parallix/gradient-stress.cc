/**
 * @file gradient-stress.cc
 * @brief Replay independent branch programs and their seeded input gradients against Warp CPU.
 */

#include <parallix/parallix.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/scalar.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Read a complete fixed-size block of the little-endian fixture.
 * @param source Stream positioned at the requested column.
 * @param destination Writable storage whose length is checked before return.
 * @throws std::runtime_error For incomplete input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> destination) {
    if (!source.read(reinterpret_cast<char*>(destination.data()), destination.size_bytes())) {
        throw std::runtime_error("Truncated gradient reference");
    }
}

/**
 * @brief Execute the eight three-bit instructions encoded in a binary32 integer.
 * @param x Initial accumulator.
 * @param y Reused additive operand and min or max threshold.
 * @param z Reused nonzero multiplicative operand.
 * @param seed Upstream weight applied to the final binary32 result.
 * @param code Exactly representable unsigned 24-bit program.
 * @param bfloat Select the bfloat16 format.
 * @return Widened output and all three accumulated input cotangents.
 * @throws std::logic_error For an invalid graph or unsupported derivative.
 */
std::array<Value, 4> Evaluate(Value x, Value y, Value z, Value seed, Value code, bool bfloat) {
    /*
     * Branches have bounded operands. The graph can evaluate both arms
     * eagerly, while the Warp reference executes only the selected one.
     */
    const auto narrow = [&](Value value) { return bfloat ? BFloat16(value) : Float16(value); };
    const auto b = narrow(y), c = narrow(z), bits = ToUInt(code);
    auto       a = narrow(x);
    for (unsigned step = 0; step < 8; ++step) {
        /*
         * Sequence sibling expressions explicitly. C++ does not specify
         * argument evaluation order, but this test compares the entire IR.
         */
        const auto shifted = bits >> UInt(3 * step);
        const auto op      = shifted & UInt(7);
        const auto sum = a + b, difference = a - b;
        const auto add     = Select(op < UInt(1), sum, difference);
        const auto product = a * c, quotient = a / c;
        const auto scale = Select(op < UInt(3), product, quotient);
        const auto low = Min(a, b), high = Max(a, b);
        const auto limit     = Select(op < UInt(5), low, high);
        const auto magnitude = Abs(a), negative = -a;
        const auto sign  = Select(op < UInt(7), magnitude, negative);
        const auto left  = Select(op < UInt(2), add, scale);
        const auto right = Select(op < UInt(6), limit, sign);
        a                = Select(op < UInt(4), left, right);
    }
    const auto result = Float(a);
    const auto slopes = Gradients(result, std::array{x, y, z}, seed);
    return {result, slopes[0], slopes[1], slopes[2]};
}

/**
 * @brief Independently assemble the same branch program from instruction IDs.
 * @param bfloat Use bfloat16 instead of binary16.
 * @param options Apply the selected optimizer policy to both frontends.
 * @return Executable IR after comparison with node recording.
 * @throws std::runtime_error For any disagreement in instructions or binding order.
 */
Kernel Program(bool bfloat, KernelOptions options) {
    IR::Builder           graph;
    std::array<IR::Id, 5> arrays{}, values{};
    for (unsigned i = 0; i < 5; ++i) {
        arrays[i] = graph.Add({i < 4 ? Op::BUFFER : Op::INPUT, {}, "column" + std::to_string(i)});
    }
    const auto lane = graph.Add({Op::TID});
    for (unsigned i = 0; i < 5; ++i) {
        values[i] = graph.Add({
            Op::LOAD, {arrays[i], lane}
        });
    }
    const auto narrow = [&](IR::Id x) { return graph.Call(bfloat ? "bfloat16" : "float16", {x}); };
    const auto word   = [&](unsigned x) { return graph.Add({Op::UINT, {}, {}, x}); };
    const auto b = narrow(values[1]), c = narrow(values[2]);
    const auto bits = graph.Add({Op::TO_UINT, {values[4]}});
    auto       a    = narrow(values[0]);
    for (unsigned step = 0; step < 8; ++step) {
        const auto shifted = graph.Add({
            Op::SHR, {bits, word(step * 3)}
        });
        const auto op      = graph.Add({
            Op::BIT_AND, {shifted, word(7)}
        });
        const auto choose  = [&](unsigned split, IR::Id yes, IR::Id no) {
            const auto condition = graph.Add({
                Op::LT, {op, word(split)}
            });
            return graph.Add({
                Op::SELECT, {condition, yes, no}
            });
        };
        const auto binary = [&](Op first, Op second, IR::Id rhs, unsigned split) {
            const auto yes = graph.Add({
                first, {a, rhs}
            });
            const auto no  = graph.Add({
                second, {a, rhs}
            });
            return choose(split, yes, no);
        };
        const auto add       = binary(Op::ADD, Op::SUB, b, 1);
        const auto scale     = binary(Op::MUL, Op::DIV, c, 3);
        const auto limit     = binary(Op::MIN, Op::MAX, b, 5);
        const auto magnitude = graph.Add({Op::ABS, {a}});
        const auto negative  = graph.Add({Op::NEG, {a}});
        const auto sign      = choose(7, magnitude, negative);
        const auto left      = choose(2, add, scale);
        const auto right     = choose(6, limit, sign);
        a                    = choose(4, left, right);
    }
    const auto result    = graph.Add({Op::CAST, {a}});
    const auto gradients = graph.Gradients(result, std::span(values).first<3>(), values[3]);
    graph.Add({
        Op::STORE, {arrays[0], lane, result}
    });
    for (unsigned i = 0; i < 3; ++i) {
        graph.Add({
            Op::STORE, {arrays[i + 1], lane, gradients[i]}
        });
    }

    const auto direct = graph.Compile(options);
    const auto typed  = Kernel(
        [&] {
            std::array<Value, 5> buffers{}, inputs{};
            for (unsigned i = 0; i < 5; ++i) {
                const auto name = "column" + std::to_string(i);
                buffers[i]      = i < 4 ? Buffer(name) : Input(name);
            }
            const auto index = Tid();
            for (unsigned i = 0; i < 5; ++i) {
                inputs[i] = buffers[i][index];
            }
            const auto outputs =
                Evaluate(inputs[0], inputs[1], inputs[2], inputs[3], inputs[4], bfloat);
            for (unsigned i = 0; i < 4; ++i) {
                buffers[i].Store(index, outputs[i]);
            }
        },
        options);
    if (!std::ranges::equal(typed.Buffers(), direct.Buffers()) ||
        !std::ranges::equal(typed.Nodes(), direct.Nodes())) {
        const auto mismatch = std::ranges::mismatch(typed.Nodes(), direct.Nodes());
        throw std::runtime_error(
            "Gradient frontend mismatch at instruction " +
            std::to_string(mismatch.in1 - typed.Nodes().begin()));
    }
    return direct;
}

/**
 * @brief Run a previously validated explicit graph using the same in-place column layout.
 * @param computer Selected execution device.
 * @param kernel Graph compiled from explicit instructions.
 * @param inputs Unmodified Warp fixture columns.
 * @return Primal and three gradient columns.
 */
std::array<std::vector<float>, 4> Execute(
    const Computer&                          computer,
    const Kernel&                            kernel,
    const std::array<std::vector<float>, 5>& inputs) {
    auto                            data = inputs;
    std::array<std::span<float>, 5> bindings{};
    for (unsigned i = 0; i < 5; ++i) {
        bindings[i] = data[i];
    }
    computer.Run(kernel, bindings);
    return {std::move(data[0]), std::move(data[1]), std::move(data[2]), std::move(data[3])};
}

/**
 * @brief Compare one complete program batch without tolerance or implicit fallback.
 * @param computer Selected general compute adapter.
 * @param inputs Five binary32 columns in fixture order.
 * @param expected Warp output and gradients, verified first on the CPU backend.
 * @param bfloat Select the bfloat16 format.
 * @param seed Reproduction seed used by the generator.
 * @param optimize Enable optional IR passes.
 * @param direct Optional explicit graph, otherwise use the C++ map frontend.
 * @throws std::runtime_error For a failed execution or any mismatched word.
 */
void Check(
    const Computer&                                  computer,
    const std::array<std::vector<float>, 5>&         inputs,
    const std::array<std::vector<std::uint32_t>, 4>& expected,
    bool                                             bfloat,
    std::uint32_t                                    seed,
    bool                                             optimize,
    const Kernel*                                    direct = nullptr) {
    const auto& device = computer.Target();
    const auto result = direct ? Execute(computer, *direct, inputs)
                               : computer.MapHost(
                                     KernelOptions{.optimize_ = optimize},
                                     inputs[0],
                                     inputs[1],
                                     inputs[2],
                                     inputs[3],
                                     inputs[4],
                                     [bfloat](Value x, Value y, Value z, Value weight, Value code) {
                                         return Evaluate(x, y, z, weight, code, bfloat);
                                     });

    /*
     * Report the seed, original program and exact differing words so
     * every failure can be reproduced independently of the other lanes.
     */
    const auto  format = bfloat ? "bfloat16" : "float16";
    std::size_t errors = 0;
    for (std::size_t column = 0; column < expected.size(); ++column) {
        if (result[column].size() != expected[column].size()) {
            throw std::runtime_error("Gradient result length mismatch");
        }
        for (std::size_t i = 0; i < result[column].size(); ++i) {
            const auto value = std::bit_cast<std::uint32_t>(result[column][i]);
            if (value != expected[column][i] && ++errors <= 8) {
                std::cerr << format << " seed " << seed << " lane " << i << " program "
                          << static_cast<unsigned>(inputs[4][i]) << " column " << column
                          << " Warp 0x" << std::hex << expected[column][i] << " actual 0x" << value
                          << std::dec << '\n';
            }
        }
    }
    std::cout << (direct ? "PARALLIX_GRADIENT_IR_" : "PARALLIX_GRADIENT_")
              << (optimize ? "STRESS," : "UNOPTIMIZED,") << Name(device.backend_) << ','
              << device.index_ << ',' << format << ',' << seed << ',' << inputs[0].size() << ','
              << expected.size() * inputs[0].size() << ',' << errors << '\n';
    if (errors) {
        throw std::runtime_error("Gradient stress mismatch");
    }
}

/**
 * @brief Test inverse-trigonometric cotangents at and beyond their valid boundaries.
 * @param computer Selected adapter for the forward and backward graph.
 * @throws std::runtime_error For a malformed trace, dispatch failure or unequal derivative.
 */
void CheckAngles(const Computer& computer) {
    /*
     * Three input columns preserve both signs of zero and the adjacent
     * binary32 values on either side of the inverse-trigonometric limits.
     */
    constexpr unsigned                              kRows = 37;
    std::ifstream                                   input("benchmark/parallix/angle-reference.txt");
    std::array<float, kRows>                        x{}, y{}, weights{};
    std::array<std::array<std::uint32_t, 4>, kRows> expected{};
    for (unsigned row = 0; row < kRows; ++row) {
        std::uint32_t a, b, g;
        if (!(input >> a >> b >> g)) {
            throw std::runtime_error("Missing angle inputs");
        }
        x[row]       = std::bit_cast<float>(a);
        y[row]       = std::bit_cast<float>(b);
        weights[row] = std::bit_cast<float>(g);
        for (auto& word : expected[row]) {
            if (!(input >> word)) {
                throw std::runtime_error("Missing angle gradient");
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Extra angle reference data");
    }

    /*
     * Each output has an independent reverse pass so a singular point
     * of one function cannot contaminate a different cotangent.
     */
    const auto values = computer.MapHost(x, y, weights, [](Value a, Value b, Value g) {
        const auto pair = Gradients(Atan2(a, b), std::array{a, b}, g);
        return std::array{Grad(Asin(a), a, g), Grad(Acos(a), a, g), pair[0], pair[1]};
    });
    for (unsigned row = 0; row < kRows; ++row) {
        for (unsigned col = 0; col < values.size(); ++col) {
            const auto result = std::bit_cast<std::uint32_t>(values[col][row]);
            if (result != expected[row][col]) {
                std::cerr << "Angle gradient row " << row << " column " << col << " Warp 0x"
                          << std::hex << expected[row][col] << " actual 0x" << result << std::dec
                          << '\n';
                throw std::runtime_error("Angle gradient mismatch");
            }
        }
    }
    const auto& device = computer.Target();
    std::cout << "PARALLIX_ANGLE_GRADIENT," << Name(device.backend_) << ',' << device.index_ << ','
              << values.size() * kRows << ",0\n";
}

/**
 * @brief Load each precision separately and verify the interpreter before optional devices.
 * @param path Binary trace generated by gradient-stress.py.
 * @param all Include every available general-purpose device.
 * @throws std::runtime_error For an invalid reference file or any failing program.
 */
void Replay(const char* path, bool all) {
    /*
     * Require the versioned header and a bounded lane count before allocation.
     */
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 2> metadata{};
    Read(stream, std::span(magic));
    Read(stream, std::span(metadata));
    const auto [count, seed] = metadata;
    if (std::string_view(magic.data(), magic.size()) != "WP1201G1" || !count || count > 1000000) {
        throw std::runtime_error("Invalid gradient header");
    }
    std::array<std::vector<float>, 5> inputs;
    for (auto& column : inputs) {
        column.resize(count);
        Read(stream, std::span(column));
    }

    /*
     * Reject duplicate programs even if their operands differ. Every
     * integer below 2^24 has an exact binary32 representation.
     */
    std::vector<bool> seen(1u << 24);
    for (float code : inputs.back()) {
        if (!(code >= 0 && code < 16777216) || code != static_cast<unsigned>(code)) {
            throw std::runtime_error("Invalid 24-bit program");
        }
        const auto index = static_cast<unsigned>(code);
        if (seen[index]) {
            throw std::runtime_error("Repeated gradient program");
        }
        seen[index] = true;
    }

    /*
     * Verify the complete file and both CPU traces before enumerating
     * devices. A malformed reference must never reach an accelerator.
     */
    std::array<std::array<std::vector<std::uint32_t>, 4>, 2> expected;
    for (auto& precision : expected) {
        for (auto& column : precision) {
            column.resize(count);
            Read(stream, std::span(column));
        }
    }
    if (stream.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Extra gradient reference data");
    }
    /*
     * Compile once per precision and policy, never per lane or adapter.
     */
    const std::array programs{
        Program(false, {}),
        Program(true, {}),
        Program(false, {.optimize_ = false}),
        Program(true, {.optimize_ = false})};
    const auto verify = [&](const Computer& computer) {
        CheckAngles(computer);
        for (const bool optimize : {true, false}) {
            Check(computer, inputs, expected[0], false, seed, optimize);
            Check(computer, inputs, expected[1], true, seed, optimize);
        }
        for (unsigned i = 0; i < programs.size(); ++i) {
            Check(computer, inputs, expected[i % 2], i % 2, seed, i < 2, &programs[i]);
        }
    };
    verify(Computer(Backend::CPU));
    if (!all) {
        return;
    }

    /*
     * Tensor-only execution APIs cannot run the branch graph.
     */
    for (const auto& device : Devices()) {
        const auto backend = device.backend_;
        if (backend != Backend::CPU && backend != Backend::OPENVINO &&
            backend != Backend::CORE_ML && backend != Backend::BNNS &&
            backend != Backend::MPS_GRAPH) {
            verify(Computer(device));
        }
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the gradient fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero only after successful comparison of both precisions.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a gradient reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
