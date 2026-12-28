/**
 * @file scalar-adjoint.cc
 * @brief Compare scalar values and three independently seeded f32 derivatives with Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/scalar.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/task-graph.h>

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
 * @brief Read a complete little-endian block.
 * @param source Input file.
 * @param destination Bounded destination of the requested element type.
 * @throws std::runtime_error For incomplete input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> destination) {
    if (!source.read(reinterpret_cast<char*>(destination.data()), destination.size_bytes())) {
        throw std::runtime_error("Truncated scalar reference");
    }
}

/**
 * @brief Each input row has three leaves and one seed. Each result has a value and three partials.
 */
constexpr unsigned kWidth = 4;

/**
 * @brief Order of the independent branches in the original Warp kernel.
 */
constexpr std::array<std::string_view, 38> kNames{
    "add",  "sub",        "mul",  "div",   "mod",     "neg",    "pos",      "abs",
    "acos", "asin",       "atan", "atan2", "cbrt",    "clamp",  "copysign", "cos",
    "cosh", "degrees",    "erf",  "erfc",  "erfcinv", "erfinv", "exp",      "lerp",
    "log",  "log10",      "log2", "max",   "min",     "pow",    "radians",  "sin",
    "sinh", "smoothstep", "sqrt", "tan",   "tanh",    "value"};

/**
 * @brief Build one graph with an independent reverse sweep for every scalar function.
 * @param capacity Maximum number of input rows per launch.
 * @param math Scalar library policy of the test program.
 * @return A graph writing each value and its three weighted input derivatives.
 * @throws std::logic_error For an unsupported operation or unexpected output layout.
 */
Kernel Program(unsigned capacity, MathMode math) {
    return Kernel(
        [=] {
            /*
             * Use raw storage to preserve both zero signs and exceptional results.
             * The three leaves are shared, but each reverse pass has a fresh seed.
             */
            const auto table  = Table("inputs");
            const auto output = AtomicBuffer("result", capacity * kWidth * kNames.size());
            const auto read   = [&](unsigned i) {
                return AsFloat(ReadWord(table, Tid() * UInt(kWidth) + UInt(i)));
            };
            const auto       x = read(0), y = read(1), t = read(2), seed = read(3);
            const std::array inputs{x, y, t};
            unsigned         column = 0;
            const auto       call = [&](std::string_view name, std::initializer_list<Value> args) {
                if (kNames.at(column) != name) {
                    throw std::logic_error("Incorrect scalar column order");
                }
                const auto value  = Warp::Apply(name, args);
                const auto slopes = Gradients(value, inputs, seed);
                const auto out    = Tid() * UInt(kWidth * kNames.size()) + UInt(kWidth * column++);
                (void)AtomicExchange(output, out, AsUInt(value));
                for (unsigned j = 0; j < inputs.size(); ++j) {
                    (void)AtomicExchange(output, out + UInt(j + 1), AsUInt(slopes[j]));
                }
            };
            call("add", {x, y});
            call("sub", {x, y});
            call("mul", {x, y});
            call("div", {x, y});
            call("mod", {x, y});
            call("neg", {x});
            call("pos", {x});
            call("abs", {x});
            call("acos", {x});
            call("asin", {x});
            call("atan", {x});
            call("atan2", {x, y});
            call("cbrt", {x});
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
            call("lerp", {x, y, t});
            call("log", {y});
            call("log10", {y});
            call("log2", {y});
            call("max", {x, y});
            call("min", {x, y});
            call("pow", {y, x});
            call("radians", {x});
            call("sin", {x});
            call("sinh", {x});
            call("smoothstep", {t, y, x});
            call("sqrt", {y});
            call("tan", {x});
            call("tanh", {x});
            call("value", {x});

            if (column != kNames.size()) {
                throw std::logic_error("Incomplete scalar graph");
            }
        },
        math);
}

/**
 * @brief Check paired kernels, reversed views and unsupported targets before side effects.
 * @throws std::runtime_error For a wrong result or an unexpected device submission.
 */
void CheckPolicy() {
    /*
     * A host-only second stage must prevent the first stage from
     * running on an accelerator. The sentinel detects any partial write.
     */
    const auto clear  = Kernel([] { Buffer("target").Store(Tid(), Constant(3)); });
    const auto native = Kernel(
        [] {
            const auto i      = Tid();
            const auto result = Buffer("target");
            result.Store(i, result[i] + Log10(Input("source")[i]));
        },
        MathMode::WARP_CPU);
    const TaskGraph graph{clear, native};
    if (clear.Math() != MathMode::PORTABLE || native.Math() != MathMode::WARP_CPU) {
        throw std::runtime_error("Incorrect scalar policy");
    }
    std::array<float, 4> source{1, 10, 100, 1000};
    for (const auto& device : Devices()) {
        if (IsTensorBackend(device.backend_)) {
            continue;
        }
        const bool host = device.backend_ == Backend::CPU || device.backend_ == Backend::CPU_JIT ||
                          device.backend_ == Backend::CPP_JIT_LLVM;
        const Computer       computer(device);
        std::array<float, 4> output{};
        bool                 rejected = false;
        try {
            computer.Run(graph, {View(output), View(source).Flip(0)});
        } catch (const std::invalid_argument& error) {
            if (std::string_view(error.what()).find("does not support Warp CPU math") ==
                std::string_view::npos) {
                throw;
            }
            rejected = true;
        }
        const auto expected = host ? std::array<float, 4>{6, 5, 4, 3} : std::array<float, 4>{};
        if (rejected == host || output != expected) {
            throw std::runtime_error("Warp CPU math policy or view failure");
        }
        std::cout << "PARALLIX_MATH_POLICY," << Name(device.backend_) << ',' << device.index_ << ','
                  << (host ? "executed" : "rejected") << std::endl;
    }
}

/**
 * @brief Read one bounded fixture and compare every word on the selected devices.
 * @param path Reference generated by Warp CPU.
 * @param mode Select cpu, host or all for the targeted comparison.
 * @throws std::runtime_error For malformed input or any differing value.
 */
void Replay(const char* path, std::string_view mode) {
    const bool host = mode == "host";
    /*
     * Check the declared size before allocating or recording a graph.
     */
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 4> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, ops, width] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WPF32AD1" || ops != kNames.size() ||
        width != kWidth || lanes < 12 || lanes > 1000000) {
        throw std::runtime_error("Invalid scalar reference");
    }
    /*
     * Read the shared inputs once. Stream one Warp result block at a time
     * and retain only the matching CPU block for exact device comparisons.
     */
    const auto                 row      = ops * width;
    const auto                 capacity = std::min(lanes, 8192u);
    std::vector<std::uint32_t> table(lanes * width), expected(capacity * row);
    std::vector<std::uint32_t> cpu(capacity * row), output(capacity * row);
    Read(stream, std::span(table));
    const auto            graph = Program(capacity, host ? MathMode::WARP_CPU : MathMode::PORTABLE);
    const std::array      results{std::span(output)};
    std::vector<Computer> computers;
    computers.emplace_back(Backend::CPU);
    if (mode != "cpu") {
        for (const auto& target : Devices()) {
            const bool jit =
                target.backend_ == Backend::CPU_JIT || target.backend_ == Backend::CPP_JIT_LLVM;
            if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_) &&
                (!host || jit)) {
                computers.emplace_back(target);
            }
        }
    }

    /*
     * Compare each device to *both* references. Equal difference counts
     * alone do not imply equal results at the same lanes or coordinates.
     */
    using Counts = std::array<unsigned, kWidth * kNames.size()>;
    std::vector<Counts> errors(computers.size()), cross(computers.size());
    unsigned long long  failures = 0, differences = 0;
    for (unsigned offset = 0; offset < lanes; offset += capacity) {
        const auto count     = std::min(lanes - offset, capacity);
        const auto reference = std::span(expected).first(count * row);
        Read(stream, reference);
        const std::array tables{
            std::span<const std::uint32_t>(table).subspan(width * offset, width * count)};
        for (std::size_t device = 0; device < computers.size(); ++device) {
            const auto& computer = computers[device];
            const auto& target   = computer.Target();
            for (std::size_t i = 0; i < reference.size(); ++i) {
                output[i] = ~reference[i];
            }
            computer.Run(graph, Dispatch{count, {}, {}, {}, tables, results, {}});
            if (device == 0) {
                std::copy_n(output.begin(), reference.size(), cpu.begin());
            }
            /*
             * Fixed fixtures fit in one block. Preserve the original lane
             * order and let the offline audit count every raw difference.
             */
            if (lanes == 4097 && (seed == 735219 || seed == 3374051817u || seed == 3070241603u)) {
                for (unsigned i = 0; i < count; ++i) {
                    std::cout << "PARALLIX_SCALAR_WORDS," << offset + i;
                    for (unsigned j = 0; j < row; ++j) {
                        std::cout << ',' << output[i * row + j];
                    }
                    std::cout << '\n';
                }
            }
            for (std::size_t i = 0; i < reference.size(); ++i) {
                const auto column = i % row;
                if (output[i] != cpu[i]) {
                    ++differences;
                    if (++cross[device][column] == 1) {
                        std::cerr << "Device difference " << Name(target.backend_) << ' '
                                  << kNames[column / kWidth] << ' ' << column % kWidth << " lane "
                                  << offset + i / row << " CPU 0x" << std::hex << cpu[i]
                                  << " device 0x" << output[i] << std::dec << '\n';
                    }
                }
                if (output[i] != reference[i]) {
                    ++failures;
                    if (++errors[device][column] == 1) {
                        std::cerr << "Scalar difference " << Name(target.backend_) << ' '
                                  << kNames[column / kWidth] << ' ' << column % kWidth << " lane "
                                  << offset + i / row << " Warp 0x" << std::hex << reference[i]
                                  << " device 0x" << output[i] << std::dec << '\n';
                    }
                }
            }
            if (offset + count != lanes) {
                continue;
            }
            /*
             * Emit both sets of counters only after the last block. Keep
             * the host log schema for the independent registration audit.
             */
            const auto report = [&](const char* label, const Counts& columns) {
                for (unsigned i = 0; i < ops; ++i) {
                    std::cout << label << ',' << (host ? "host" : "portable") << ','
                              << Name(target.backend_) << ',' << target.index_ << ',' << seed << ','
                              << lanes << ',' << kNames[i];
                    for (unsigned j = 0; j < kWidth; ++j) {
                        std::cout << ',' << columns[i * kWidth + j];
                    }
                    std::cout << std::endl;
                }
            };
            report("PARALLIX_SCALAR_ADJOINT", errors[device]);
            if (!host) {
                report("PARALLIX_SCALAR_CPU", cross[device]);
            }
        }
    }
    if (stream.peek() != std::char_traits<char>::eof() || stream.bad()) {
        throw std::runtime_error("Invalid scalar reference length");
    }
    if (!host) {
        std::cout << "PARALLIX_SCALAR_TOTAL," << seed << ',' << lanes << ',' << computers.size()
                  << ',' << failures << ',' << differences << std::endl;
    }
    if (failures || differences) {
        throw std::runtime_error("Scalar mismatch");
    }
    std::cout << "Scalar adjoint checks passed" << std::endl;
}

/**
 * @brief Differentiate the analytic rules once more before math lowering.
 * @param computer Device that executes the same portable graph as the midpoint sweep.
 * @throws std::runtime_error For incorrect signs, missing NaNs or invalid second derivatives.
 */
void CheckPolarDerivatives(const Computer& computer) {
    /*
     * Both functions reduce to atan(y). Its second derivative is
     * -2*y/(1+y*y)^2, exactly representable at plus and minus one.
     * A zero cotangent divided by a NaN must still propagate the NaN.
     */
    const std::array inputs{1.0f, -1.0f, std::bit_cast<float>(0x7fc12345u)};
    const auto       slopes = computer.MapHost(inputs, [](Value y) {
        const auto unary = Atan(y);
        const auto polar = Atan2(y, 1.0f);
        return std::array{
            Grad(Grad(unary, y), y), Grad(Grad(polar, y), y), Grad(unary, y, Constant(0))};
    });
    for (unsigned i = 0; i < 2; ++i) {
        const auto expected = -0.5f * inputs[i];
        if (slopes[0][i] != expected || slopes[1][i] != expected ||
            std::bit_cast<std::uint32_t>(slopes[2][i]) != 0) {
            throw std::runtime_error("Incorrect inverse tangent derivative");
        }
    }
    if (std::bit_cast<std::uint32_t>(slopes[2][2]) != 0x7fc12345u) {
        throw std::runtime_error("Lost inverse tangent NaN under a zero seed");
    }
}

/**
 * @brief Exercise every binary32 midpoint below the smallest normal with a single public Map.
 * @param path Binary Warp CPU results emitted by polar-midpoints.py.
 * @throws std::runtime_error For invalid data, backend failures or unequal results.
 */
void CheckMidpoints(const char* path) {
    /*
     * Keep the same launch size for every device and use an even
     * denominator. The input encodings up to 0x00ffffff all share
     * one spacing, so the ratio lands exactly between two neighbors.
     */
    constexpr unsigned         kCount = 1u << 23, kBlock = 1u << 18;
    std::ifstream              stream(path, std::ios::binary);
    std::vector<std::uint32_t> reference(kCount);
    Read(stream, std::span(reference));
    if (std::endian::native != std::endian::little ||
        stream.peek() != std::char_traits<char>::eof() || stream.bad()) {
        throw std::runtime_error("Invalid polar midpoint reference");
    }
    /*
     * A tensor-only provider cannot execute this scalar graph. Require
     * actual CPU execution even when only hardware devices are requested.
     */
    std::vector<float> inputs(kBlock);
    bool               cpu      = false;
    unsigned           failures = 0;
    for (const auto& device : Devices()) {
        if (IsTensorBackend(device.backend_)) {
            continue;
        }
        const Computer computer(device);
        CheckPolarDerivatives(computer);
        cpu |= device.backend_ == Backend::CPU;
        unsigned different = 0;
        for (unsigned start = 0; start < kCount; start += kBlock) {
            for (unsigned j = 0; j < kBlock; ++j) {
                inputs[j] = std::bit_cast<float>(2 * (start + j) + 1);
            }
            const auto result = computer.MapHost(inputs, [](Value y) { return Atan2(y, 2.0f); });
            if (result.size() != kBlock) {
                throw std::runtime_error("Incomplete midpoint dispatch");
            }
            for (unsigned j = 0; j < kBlock; ++j) {
                const auto word = std::bit_cast<std::uint32_t>(result[j]);
                if (word != reference[start + j] && ++different == 1) {
                    std::cerr << "First polar midpoint difference at " << start + j << " Warp "
                              << reference[start + j] << " device " << word << '\n';
                }
            }
        }
        std::cout << "PARALLIX_POLAR_MIDPOINTS," << Name(device.backend_) << ',' << device.index_
                  << ',' << kCount << ',' << different << std::endl;
        failures += different;
    }
    if (!cpu || failures) {
        throw std::runtime_error("Polar midpoint checks failed");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the scalar fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "policy") {
            XOS::Parallix::CheckPolicy();
            return 0;
        }
        if (argc == 3 && std::string_view(argv[2]) == "midpoints") {
            XOS::Parallix::CheckMidpoints(argv[1]);
            return 0;
        }
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu" &&
             std::string_view(argv[2]) != "host")) {
            throw std::invalid_argument("Expected a reference and cpu, host, all or midpoints");
        }
        XOS::Parallix::Replay(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
