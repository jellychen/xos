/**
 * @file factor.cc
 * @brief Compare complete typed decompositions and input gradients to Warp CPU.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/decompose.h>
#include <parallix/core/nodes/float16-access.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/warp.h>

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
 * @brief Exercise the matrix argument checks without counting operand construction failures.
 * @throws std::runtime_error If an invalid rank, precision or dimension is accepted.
 */
void CheckTypes() {
    (void)Kernel([] {
        const auto x       = Constant(1);
        const auto value   = Vec({x, x, x, x});
        const auto two     = Mat({
            {x, x},
            {x, x}
        });
        const auto zero    = UInt(0);
        const auto integer = Mat({
            {zero, zero},
            {zero, zero}
        });
        const auto reject  = [](std::string_view name, Value matrix) {
            try {
                (void)Warp::ApplyComponents(name, std::array{matrix});
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Invalid decomposition accepted");
        };
        reject("svd2", value);
        reject("svd2", integer);
        reject("svd3", two);
        reject("eig3", two);
        reject(
            "qr3",
            Mat({
                {x, x, x},
                {x, x, x}
        }));
        Buffer("out").Store(Tid(), x);
    });
}

/**
 * @brief Invoke the shaped return or the explicit output-parameter overload.
 * @param name Operation name.
 * @param ordinal Warp registration index.
 * @param a Square matrix.
 * @param n Side length.
 * @return Flattened factor coordinates in Warp return order.
 * @throws std::logic_error On an invalid recording or malformed factors.
 */
std::vector<Value> Evaluate(std::string_view name, unsigned ordinal, Value a, unsigned n) {
    if (ordinal != 4) {
        return Warp::ApplyComponents(name, std::array{a});
    }
    Value first, second, last;
    if (name == "qr3") {
        Qr3(a, first, second);
    } else if (name == "eig3") {
        Eig3(a, first, second);
    } else if (name == "svd2") {
        Svd2(a, first, second, last);
    } else {
        Svd3(a, first, second, last);
    }
    std::vector<Value> output;
    const auto         append = [&](Value matrix) {
        for (unsigned i = 0; i < n; ++i) {
            for (unsigned j = 0; j < n; ++j) {
                output.push_back(matrix[i][j]);
            }
        }
    };
    append(first);
    if (name == "qr3") {
        append(second);
    } else {
        for (unsigned i = 0; i < n; ++i) {
            output.push_back(second[i]);
        }
        if (name != "eig3") {
            append(last);
        }
    }
    return output;
}

/**
 * @brief Record a single matrix factorization and one seeded reverse pass.
 * @param name Operation name.
 * @param ordinal Warp registration index.
 * @param n Side length.
 * @param count Output coordinate count.
 * @param bits Precision of inputs and outputs.
 * @param lanes Number of independent matrices.
 * @return A pure per-lane factorization writing all result and derivative bits.
 * @throws std::logic_error For invalid graph bindings.
 */
Kernel Program(
    std::string_view name,
    unsigned         ordinal,
    unsigned         n,
    unsigned         count,
    unsigned         bits,
    unsigned         lanes) {
    return Kernel([&] {
        const auto width = n * n, words = bits == 64 ? 2u : 1u, stride = words * (width + count);
        const auto table = Table("input"), output = AtomicBuffer("output", lanes * stride);
        const auto base  = Tid() * UInt(stride);
        const auto value = [&](unsigned i) {
            const auto index = base + UInt(i * words);
            const auto low   = ReadWord(table, index);
            return bits == 64   ? AsFloat64(low, ReadWord(table, index + UInt(1)))
                   : bits == 16 ? AsFloat16(low)
                                : AsFloat(low);
        };
        std::vector<Value> x, weights;
        for (unsigned i = 0; i < width; ++i) {
            x.push_back(value(i));
        }
        for (unsigned i = 0; i < count; ++i) {
            weights.push_back(value(width + i));
        }
        const auto y = Evaluate(name, ordinal, Mat(n, n, x), n);
        if (y.size() != count) {
            throw std::logic_error("Unexpected matrix result shape");
        }
        const auto slopes = Gradients(Vec(y), x, Vec(weights));
        for (unsigned i = 0; i < count + width; ++i) {
            const auto v     = i < count ? y[i] : slopes[i - count];
            const auto index = base + UInt(i * words);
            if (bits == 64) {
                const auto parts = Bits64(v);
                (void)AtomicExchange(output, index, parts[0]);
                (void)AtomicExchange(output, index + UInt(1), parts[1]);
            } else {
                (void)AtomicExchange(output, index, bits == 16 ? Bits16(v) : AsUInt(v));
            }
        }
    });
}

/**
 * @brief Exhaust both operand orders and zero signs for every narrow storage pattern.
 * @param targets General devices under test.
 * @throws std::runtime_error For a lost sign, invalid product or changed payload.
 */
void CheckStructuralZeros(std::span<const Computer> targets) {
    constexpr unsigned         kLanes = 65536, kWidth = 8;
    const auto                 kernel = Kernel([] {
        const auto output = AtomicBuffer("output", kLanes * kWidth);
        for (unsigned j = 0; j < kWidth; ++j) {
            const auto x      = j < 4 ? AsFloat16(Tid()) : AsBFloat16(Tid());
            const auto zero   = Detail::FloatLike(x, (j & 2) ? -0.0f : 0.0f);
            const auto result = (j & 1) ? x * zero : zero * x;
            (void)AtomicExchange(output, Tid() * UInt(kWidth) + UInt(j), Bits16(result));
        }
    });
    std::vector<std::uint32_t> actual(kLanes * kWidth);
    const std::array           buffers{std::span(actual)};
    for (const auto& computer : targets) {
        std::ranges::fill(actual, 0xffffffffu);
        computer.Run(kernel, Dispatch{kLanes, {}, {}, {}, {}, buffers, {}});
        for (unsigned i = 0; i < kLanes; ++i) {
            for (unsigned j = 0; j < kWidth; ++j) {
                /*
                 * Infinity produces a positive quiet NaN. Existing NaNs
                 * retain sign and payload and acquire the quiet bit.
                 */
                const auto body = i & 0x7fffu, inf = j < 4 ? 0x7c00u : 0x7f80u;
                const auto sign = (i & 0x8000u) ^ ((j & 2) ? 0x8000u : 0u);
                const auto nan  = (body == inf ? inf : i) | (j < 4 ? 0x200u : 0x40u);
                if (actual[i * kWidth + j] != (body < inf ? sign : nan)) {
                    throw std::runtime_error(
                        "Structural zero product mismatch at word " + std::to_string(i) +
                        " variant " + std::to_string(j));
                }
            }
        }
        const auto& device = computer.Target();
        std::cout << "Structural zeros " << Name(device.backend_) << '[' << device.index_ << "] "
                  << actual.size() << " words passed\n";
    }
}

/**
 * @brief Check the pinned program order and compare all encoded words on each device.
 * @param path Independently generated Warp results.
 * @param all Include all available general devices.
 * @throws std::runtime_error For invalid inputs, execution failures or different words.
 */
void Replay(const char* path, bool all) {
    std::ifstream file(path);
    unsigned      lanes{}, seed{};
    if (!(file >> lanes >> seed) ||
        !((lanes == 73 && seed == 2801951153u) || (lanes == 4097 && seed == 1910604301u))) {
        throw std::runtime_error("Wrong factor header");
    }
    std::vector<Computer> targets;
    targets.emplace_back(Backend::CPU);
    if (all) {
        for (const auto& device : Devices()) {
            if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                targets.emplace_back(device);
            }
        }
    }
    CheckStructuralZeros(targets);
    unsigned             mismatches = 0;
    constexpr std::array kNames{"svd2", "qr3", "eig3", "svd3"};
    constexpr std::array kWidths{10u, 18u, 12u, 21u};
    constexpr std::array kBits{16u, 32u, 64u, 32u, 32u};
    for (unsigned program = 0; program < 20; ++program) {
        std::string name;
        unsigned    ordinal{}, bits{}, n{}, count{};
        if (!(file >> name >> ordinal >> bits >> n >> count) || name != kNames[program / 5] ||
            ordinal != program % 5 || bits != kBits[ordinal] || n != (program < 5 ? 2u : 3u) ||
            count != kWidths[program / 5]) {
            throw std::runtime_error("Changed decomposition signature");
        }
        const auto                 words = bits == 64 ? 2u : 1u, stride = words * (n * n + count);
        std::vector<std::uint32_t> data(lanes * stride), expected(data.size()), actual(data.size());
        for (unsigned i = 0; i < lanes; ++i) {
            for (auto& x : std::span(data).subspan(i * stride, stride)) {
                file >> x;
            }
            for (auto& x : std::span(expected).subspan(i * stride, stride)) {
                file >> x;
            }
            if (!file) {
                throw std::runtime_error("Truncated decomposition reference");
            }
        }
        const auto       kernel = Program(name, ordinal, n, count, bits, lanes);
        const std::array tables{std::span<const std::uint32_t>(data)};
        const std::array buffers{std::span(actual)};
        for (const auto& computer : targets) {
            const auto& device = computer.Target();
            std::ranges::transform(expected, actual.begin(), [](auto w) { return ~w; });
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers, {}});
            unsigned forwards = 0, gradients = 0;
            for (std::size_t i = 0; i < actual.size(); ++i) {
                if (actual[i] != expected[i]) {
                    auto& errors = i % stride < count * words ? forwards : gradients;
                    if (errors++ < 3) {
                        std::cerr << "Factor mismatch " << Name(device.backend_) << " " << name
                                  << " " << ordinal << " lane " << i / stride << " column "
                                  << i % stride << " Warp 0x" << std::hex << expected[i]
                                  << " got 0x" << actual[i] << std::dec << '\n';
                    }
                }
            }
            mismatches += forwards + gradients;
            std::cout << "PARALLIX_FACTOR," << Name(device.backend_) << ',' << device.index_ << ','
                      << name << ',' << ordinal << ',' << lanes << ',' << seed << ','
                      << actual.size() << ',' << forwards << ',' << gradients;
            if (lanes == 73) {
                for (auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (!(file >> std::ws).eof() || mismatches) {
        throw std::runtime_error("Factor comparison failed");
    }
    std::cout << "Factor checks passed\n";
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the complete fixed or pressure suite on the selected device roster.
 * @param argc Executable and two arguments.
 * @param argv Device selection and reference path.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all")) {
            throw std::invalid_argument("Expected cpu|all and a Warp factor reference");
        }
        XOS::Parallix::CheckTypes();
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
