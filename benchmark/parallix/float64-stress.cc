/**
 * @file float64-stress.cc
 * @brief Compare packed double-precision arithmetic with Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/map.h>
#include <parallix/core/nodes/array.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/nodes/scalar.h>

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
 * @brief Read a complete little-endian block.
 * @param source Input file.
 * @param destination Bounded destination of the requested element type.
 * @throws std::runtime_error For incomplete input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> destination) {
    if (!source.read(reinterpret_cast<char*>(destination.data()), destination.size_bytes())) {
        throw std::runtime_error("Truncated binary64 reference");
    }
}

/**
 * @brief Record arithmetic and conversions in one launch with no intermediate host state.
 * @param lanes Number of operand triples.
 * @return Program with one input table and one raw output binding.
 * @throws std::logic_error For an invalid expression.
 */
Kernel Probe(unsigned lanes) {
    return Kernel([&] {
        const auto table = Table("triples"), result = AtomicBuffer("observed", lanes * 26);
        const auto offset = Tid() * UInt(3);
        const auto x = LoadFloat64(table, offset), y = LoadFloat64(table, offset + UInt(1));
        const auto z        = LoadFloat64(table, offset + UInt(2));
        const auto [lo, hi] = Bits64(x);
        const std::array values{
            x + y,
            x - y,
            x * y,
            x / y,
            x % y,
            Sqrt(x),
            Float64(Float(x)),
            Float64(AsFloat(lo)),
            Float64(Integer(IntegerType::U64, lo, hi)),
            Float64(Integer(IntegerType::I64, lo, hi)),
            Rint(x),
            Round(x),
            Fma(x, y, Fma(z, Float64(1), Float64(0)))};
        const auto start = Tid() * UInt(13);
        for (unsigned i = 0; i < values.size(); ++i) {
            StoreFloat64(result, start + UInt(i), values[i]);
        }
    });
}

/**
 * @brief Limit each trace binding to 12 MiB even on a million-lane run.
 */
constexpr unsigned kBatch = 65536;

/**
 * @brief Capture both words after every instruction of a dependent program.
 */
constexpr unsigned kSteps = 24;

/**
 * @brief Replay random choices on the device with feedback into the next mantissa.
 * @param seed Unsigned seed for the per-program random stream.
 * @return Trace kernel requiring one offset and one writable word buffer.
 * @throws std::logic_error For an invalid expression.
 */
Kernel Chain(unsigned seed) {
    return Kernel([&] {
        const auto output  = AtomicBuffer("trace", kBatch * kSteps * 2);
        const auto index   = ToUInt(Param("start")) + Tid();
        const auto state   = RandInit(UInt(seed), index);
        const auto current = Local(Float64(0.625));
        ForRange(UInt(kSteps), [&](Value step) {
            const auto x = current.Get(), code = RandU(state) & UInt(15);
            const auto low  = RandU(state) ^ Bits64(x)[0];
            const auto high = (RandU(state) & UInt(0x801fffffu)) | UInt(0x3fe00000u);
            const auto y    = AsFloat64(low, high);
            const auto test = [&](unsigned op) { return (code ^ UInt(op)) < UInt(1); };
            If(test(0), [&] { current.Set(x + y); });
            If(test(1), [&] { current.Set(x - y); });
            If(test(2), [&] { current.Set(x * y); });
            If(test(3), [&] { current.Set(x / y); });
            If(test(4), [&] { current.Set(x % y); });
            If(test(5), [&] { current.Set(Sqrt(Abs(x))); });
            If(test(6), [&] { current.Set(Min(x, y)); });
            If(test(7), [&] { current.Set(Max(x, y)); });
            If(test(8), [&] { current.Set(Rint(x + y)); });
            If(test(9), [&] { current.Set(Round(x - y)); });
            If(test(10), [&] { current.Set(CopySign(x, y)); });
            If(test(11), [&] { current.Set(Frac(x)); });
            If(test(12), [&] { current.Set(Ceil(x)); });
            If(test(13), [&] { current.Set(Floor(x)); });
            If(test(14), [&] { current.Set(-x); });
            If(test(15), [&] { current.Set(x * y + y); });
            StoreFloat64(output, Tid() * UInt(kSteps) + step, current.Get());
        });
    });
}

/**
 * @brief Cross two batch boundaries inside a branch without aliasing existing user scratch.
 * @param computer Device to run the double map and derivative on.
 * @throws std::runtime_error For an inaccurate computation or overwritten private slot.
 */
void CheckBatches(const Computer& computer) {
    const std::vector<double> precise{0x1.0000000000001p0, -2.0};
    const auto                slopes  = computer.MapHost(precise, [](auto x) {
        const auto v = Vec({x, x * 2.0});
        return Grad(Dot(v, v), x);
    });
    const auto                outputs = computer.MapHost(precise, [](Value x) {
        const auto buffer = Empty({9}, ScalarType::U32);
        SetAt(buffer, {UInt(5)}, UInt(55));
        const auto state = Local(x);
        ForRange(UInt(3), [&](Value index) {
            const auto start = state.Get();
            If(index < UInt(2), [&] {
                auto y = start;
                for (unsigned j = 0; j < 268; ++j) {
                    y = Fma(y, Float64(0.99999), x);
                }
                state.Set(y);
            });
        });
        const auto saved = AsFloat64(At(buffer, {UInt(5)}), UInt(0x3ff00000));
        return std::array{state.Get(), saved, Grad(Fma(x, x, x), x)};
    });
    for (unsigned i = 0; i < precise.size(); ++i) {
        const auto x        = precise[i];
        auto       expected = x;
        for (unsigned j = 0; j < 536; ++j) {
            expected = std::fma(expected, 0.99999, x);
        }
        if (outputs[0][i] != expected || outputs[1][i] != 0x1.0000000000037p0 ||
            outputs[2][i] != (x + x) + 1.0 || slopes[i] != x * 10.0) {
            throw std::runtime_error("Incorrect double batch, private storage or gradient");
        }
    }
}

/**
 * @brief Compare the CPU to Warp, then compare the same words on each requested adapter.
 * @param path Little-endian binary fixture.
 * @param all Run every general-purpose backend.
 * @throws std::runtime_error For an invalid file or mismatching result.
 */
void Replay(const char* path, bool all) {
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic;
    std::array<std::uint32_t, 4> header;
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, columns, steps] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WP1201D3" || lanes < 8 ||
        lanes > 1000000 || columns != 13 || steps != kSteps) {
        throw std::runtime_error("Invalid binary64 reference");
    }
    std::vector<std::uint32_t> data(6 * lanes), expected(lanes * columns * 2),
        result(expected.size());
    Read(stream, std::span(data));
    Read(stream, std::span(expected));
    const auto                 start = stream.tellg();
    const auto                 chain = Chain(seed);
    std::vector<std::uint32_t> trace(2 * kBatch * kSteps), reference(trace.size());
    const std::array           records{std::span(trace)};
    stream.seekg(0, std::ios::end);
    if (stream.tellg() - start != std::streamoff(2 * lanes * kSteps * sizeof(std::uint32_t))) {
        throw std::runtime_error("Invalid binary64 trace extent");
    }
    const auto       kernel = Probe(lanes);
    const std::array tables{std::span<const std::uint32_t>(data)};
    const std::array outputs{std::span(result)};
    const auto       verify = [&](const Computer& computer) {
        const auto& target = computer.Target();
        CheckBatches(computer);
        for (std::size_t i = 0; i < result.size(); ++i) {
            result[i] = ~expected[i];
        }
        computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, outputs});
        unsigned errors = 0;
        for (std::size_t i = 0; i < result.size(); ++i) {
            if (result[i] != expected[i] && ++errors <= 12) {
                std::cerr << "Double seed " << seed << " lane " << i / (2 * columns) << " word "
                          << i % (2 * columns) << " expected 0x" << std::hex << expected[i]
                          << " actual 0x" << result[i] << std::dec << '\n';
            }
        }
        /*
         * Re-read identical raw references for each target. Poison the
         * destination with the complement so a skipped store cannot pass.
         */
        stream.seekg(start);
        for (unsigned offset = 0; offset < lanes; offset += kBatch) {
            const auto count = std::min(kBatch, lanes - offset);
            const auto words = count * kSteps * 2;
            Read(stream, std::span(reference).first(words));
            for (unsigned i = 0; i < words; ++i) {
                trace[i] = ~reference[i];
            }
            const std::array parameters{static_cast<float>(offset)};
            computer.Run(chain, Dispatch{count, {}, parameters, {}, {}, records});
            for (unsigned i = 0; i < words; ++i) {
                if (trace[i] != reference[i] && ++errors <= 12) {
                    std::cerr << "Double seed " << seed << " program " << offset + i / (2 * kSteps)
                              << " step " << (i / 2) % kSteps << " word " << i % 2 << " expected 0x"
                              << std::hex << reference[i] << " actual 0x" << trace[i] << std::dec
                              << '\n';
                }
            }
        }
        std::cout << "PARALLIX_DOUBLE_STRESS," << Name(target.backend_) << ',' << target.index_
                  << ',' << seed << ',' << lanes << ',' << result.size() + 2 * lanes * kSteps << ','
                  << errors << std::endl;
        if (errors) {
            throw std::runtime_error("Binary64 mismatch");
        }
    };
    verify(Computer(Backend::CPU));
    if (all) {
        for (const auto& target : Devices()) {
            if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_)) {
                verify(Computer(target));
            }
        }
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the binary64 fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a binary64 reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
