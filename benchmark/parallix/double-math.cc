/**
 * @file double-math.cc
 * @brief Check Warp CPU binary64 library calls and both seeded input derivatives.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/math.h>
#include <parallix/core/nodes/scalar.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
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
 * @brief Order of calls in the independent reference program.
 */
constexpr std::array<std::string_view, 20> kNames{
    "acos",   "asin", "atan", "atan2", "cbrt", "cos", "cosh", "erf",  "erfc", "erfcinv",
    "erfinv", "exp",  "log",  "log10", "log2", "pow", "sin",  "sinh", "tan",  "tanh"};

/**
 * @brief Each call writes three doubles as adjacent pairs of unsigned words.
 */
constexpr unsigned kColumns = 3 * kNames.size();

/**
 * @brief Read complete binary records without floating point conversions.
 * @param source Input stream.
 * @param records Destination for the expected records.
 * @throws std::runtime_error On a short read.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> records) {
    if (!source.read(reinterpret_cast<char*>(records.data()), records.size_bytes())) {
        throw std::runtime_error("Incomplete double math reference");
    }
}

/**
 * @brief Build the same graph for the interpreter and both native compilers.
 * @param capacity Maximum number of rows per dispatch.
 * @return One kernel writing forward values and two weighted partials per function.
 * @throws std::logic_error For invalid graph operators.
 */
Kernel Program(unsigned capacity) {
    return Kernel(
        [=] {
            /*
             * Read both coordinates and a common cotangent. Each output uses
             * a fresh reverse pass, including the inactive second coordinate.
             */
            const auto       input  = Table("input");
            const auto       output = AtomicBuffer("results", capacity * 2 * kColumns);
            const auto       row    = Tid() * UInt(3);
            const auto       x      = LoadFloat64(input, row);
            const auto       y      = LoadFloat64(input, row + UInt(1));
            const auto       seed   = LoadFloat64(input, row + UInt(2));
            const std::array leaves{x, y};
            unsigned         column = 0;
            for (const auto name : kNames) {
                const auto binary      = name == "atan2" || name == "pow";
                const auto result      = Warp::Apply(name, std::span(leaves).first(binary ? 2 : 1));
                const auto derivatives = Gradients(result, leaves, seed);
                for (const auto value : {result, derivatives[0], derivatives[1]}) {
                    StoreFloat64(output, Tid() * UInt(kColumns) + UInt(column++), value);
                }
            }
        },
        MathMode::WARP_CPU);
}

/**
 * @brief Compare a single physical host path to all reference rows.
 * @param computer Selected CPU implementation.
 * @param kernel Pre-recorded comparison program.
 * @param stream Reference at the beginning of the result rows.
 * @param input Packed x, y and seed values.
 * @param seed Identifier of the fixture.
 * @param capacity Maximum rows per dispatch.
 * @return Number of unequal double encodings.
 * @throws std::runtime_error On incomplete data or execution failure.
 */
unsigned Compare(
    const Computer&                computer,
    const Kernel&                  kernel,
    std::istream&                  stream,
    std::span<const std::uint32_t> input,
    unsigned                       seed,
    unsigned                       capacity) {
    /*
     * Initialize both halves to the complement of the expected output.
     * A missing store must fail even if the reference word is zero.
     */
    const auto&                    target = computer.Target();
    const auto                     lanes  = static_cast<unsigned>(input.size() / 6);
    constexpr unsigned             width  = kColumns * 2;
    std::vector<std::uint32_t>     output(capacity * width), expected(capacity * width);
    const std::array               results{std::span(output)};
    std::array<unsigned, kColumns> errors{};
    unsigned                       failures = 0;
    for (unsigned start = 0; start < lanes; start += capacity) {
        const auto count     = std::min(lanes - start, capacity);
        const auto reference = std::span(expected).first(count * width);
        Read(stream, reference);
        std::transform(
            reference.begin(), reference.end(), output.begin(), [](auto word) { return ~word; });
        const std::array tables{input.subspan(6 * start, 6 * count)};
        computer.Run(kernel, Dispatch{count, {}, {}, {}, tables, results, {}});
        /*
         * Log raw words for fixed-size audit fixtures and report one
         * representative mismatch for every affected result column.
         */
        for (unsigned i = 0; i < count; ++i) {
            const auto base = i * width;
            if (lanes == 8193) {
                std::cout << "PARALLIX_DOUBLE_WORDS," << Name(target.backend_) << ','
                          << target.index_ << ',' << start + i;
                for (unsigned j = 0; j < width; ++j) {
                    std::cout << ',' << output[base + j];
                }
                std::cout << '\n';
            }
            for (unsigned j = 0; j < kColumns; ++j) {
                const auto k = base + 2 * j;
                if (output[k] != expected[k] || output[k + 1] != expected[k + 1]) {
                    ++failures;
                    if (++errors[j] == 1) {
                        std::cerr << "Double mismatch " << Name(target.backend_) << ' '
                                  << kNames[j / 3] << ' ' << j % 3 << " lane " << start + i
                                  << " Warp " << std::hex << expected[k + 1] << ':' << expected[k]
                                  << " actual " << output[k + 1] << ':' << output[k] << std::dec
                                  << '\n';
                    }
                }
            }
        }
    }
    for (unsigned i = 0; i < kNames.size(); ++i) {
        std::cout << "PARALLIX_DOUBLE_COUNTS," << Name(target.backend_) << ',' << target.index_
                  << ',' << seed << ',' << lanes << ',' << kNames[i] << ',' << errors[3 * i] << ','
                  << errors[3 * i + 1] << ',' << errors[3 * i + 2] << '\n';
    }
    /*
     * Finish the evidence for this adapter before a compiler for the
     * next one can write diagnostics to a shared output stream.
     */
    std::cout.flush();
    return failures;
}

/**
 * @brief Verify the high-level vector interface and require explicit device support.
 * @param computer Selected CPU implementation or an accelerator expected to reject the graph.
 * @param host Whether native CPU math is available.
 * @throws std::runtime_error For a policy violation or incorrect composite expression.
 */
void CheckMap(const Computer& computer, bool host) {
    /*
     * The final product cancels exactly only before rounding. A pair of
     * ordinary operations would lose the low bits retained by the FMA.
     */
    const std::vector<double> values{0.25, 0.5, 1.0, 1.0 + 0x1p-27, 2.0};
    constexpr double          factor = 1.0 - 0x1p-27;
    try {
        const auto [value, slope, fused, power, angle, residual, root] =
            computer.MapHost(MathMode::WARP_CPU, values, [](Value x) {
                const auto y = Sin(Exp(x));
                return std::array{
                    y,
                    Grad(y, x),
                    Fma(x, Float64(factor), Float64(-1)),
                    Pow(x, factor),
                    Atan2(factor, x),
                    x % Float64(0.75),
                    Sqrt(x)};
            });
        if (!host) {
            throw std::runtime_error("Accelerator accepted host-only double math");
        }
        for (unsigned i = 0; i < values.size(); ++i) {
            const auto x = values[i], e = std::exp(x);
            if (value.at(i) != std::sin(e) || slope.at(i) != std::cos(e) * e ||
                fused.at(i) != std::fma(x, factor, -1.0) || power.at(i) != std::pow(x, factor) ||
                angle.at(i) != std::atan2(factor, x) || residual.at(i) != std::fmod(x, 0.75) ||
                root.at(i) != std::sqrt(x)) {
                throw std::runtime_error("Incorrect composed double map");
            }
        }
    } catch (const std::invalid_argument& error) {
        if (host || std::string_view(error.what()).find("does not support Warp CPU math") ==
                        std::string_view::npos) {
            throw;
        }
    }
    /*
     * Portable mode must not inherit a previous Map invocation's policy.
     */
    try {
        (void)computer.MapHost(std::span(values), [](Value x) { return Sin(x); });
        throw std::runtime_error("Portable map accepted native double math");
    } catch (const std::invalid_argument& error) {
        if (std::string_view(error.what()).find("require MathMode::WARP_CPU") ==
            std::string_view::npos) {
            throw;
        }
    }
    const auto& target = computer.Target();
    std::cout << "PARALLIX_MAP64," << Name(target.backend_) << ',' << target.index_ << ','
              << (host ? "executed" : "rejected") << '\n';
}

/**
 * @brief Run one fixture through all available native CPU implementations.
 * @param file Fixture generated by the Warp CPU kernel.
 * @throws std::runtime_error For an invalid fixture or any mismatch.
 */
void Replay(const char* file) {
    /*
     * The little-endian input table is followed by a row-major reference.
     */
    std::ifstream                stream(file, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 4> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, functions, width] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), 8) != "WPMATH64" || lanes < 5000 || lanes > 1000000 ||
        functions != kNames.size() || width != 3) {
        throw std::runtime_error("Invalid double math reference");
    }
    std::vector<std::uint32_t> input(lanes * 6);
    Read(stream, std::span(input));
    const auto     begin    = stream.tellg();
    const auto     capacity = std::min(lanes, 8192u);
    const auto     kernel   = Program(capacity);
    const Computer cpu(Backend::CPU);
    CheckMap(cpu, true);
    unsigned failures = Compare(cpu, kernel, stream, input, seed, capacity);
    if (stream.peek() != std::char_traits<char>::eof() || stream.bad()) {
        throw std::runtime_error("Unexpected double math reference size");
    }
    /*
     * Rewind only the result section. No device is compared to the output
     * of another implementation of the same graph.
     */
    for (const auto& device : Devices()) {
        if (device.backend_ == Backend::CPU || IsTensorBackend(device.backend_)) {
            continue;
        }
        const Computer computer(device);
        const bool     host =
            device.backend_ == Backend::CPU_JIT || device.backend_ == Backend::CPP_JIT_LLVM;
        CheckMap(computer, host);
        if (host) {
            stream.clear();
            stream.seekg(begin);
            failures += Compare(computer, kernel, stream, input, seed, capacity);
        }
    }
    if (failures) {
        throw std::runtime_error("Double math mismatch");
    }
    std::cout << "Double math checks passed" << std::endl;
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the binary64 differential test.
 * @param argc Number of arguments including the program name.
 * @param argv Program name and fixture path.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            throw std::invalid_argument("Expected a double math reference file");
        }
        XOS::Parallix::Replay(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
