/**
 * @file quaternion-angle.cc
 * @brief Compare rotation conversions, interpolation and their cotangents against Warp.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/quaternion.h>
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
 * @brief Exercise precision and rank rejection in a valid host recording.
 * @throws std::runtime_error If a malformed rotation is accepted.
 */
void CheckTypes() {
    (void)Kernel(
        [] {
            const auto scalar = Constant(1), half = Float16(1), wide = Float64(1);
            const auto q       = Quat(scalar, scalar, scalar, scalar);
            const auto h       = Quat(half, half, half, half);
            const auto invalid = [](std::string_view name, std::span<const Value> arguments) {
                try {
                    (void)Warp::Apply(name, arguments);
                } catch (const std::logic_error&) {
                    return;
                }
                throw std::runtime_error("Invalid rotation accepted by " + std::string(name));
            };
            /*
             * Keep operand construction outside the rejection check. A bad
             * fixture or a failed recording must not count as a type error.
             */
            invalid("quat_rpy", std::array{scalar, half, scalar});
            invalid("quat_rpy", std::array{scalar, scalar, wide});
            invalid("quat_from_axis_angle", std::array{Vec({scalar, scalar}), scalar});
            invalid("quat_from_axis_angle", std::array{Vec({half, half, half}), scalar});
            invalid("quat_to_axis_angle", std::array{Vec({scalar, scalar, scalar, scalar})});
            invalid("quat_slerp", std::array{h, q, half});
            invalid("quat_slerp", std::array{q, q, wide});
            invalid("quat_slerp", std::array{q, q});
            Buffer("value").Store(Tid(), q[0]);
        },
        MathMode::WARP_CPU);
}

/**
 * @brief Invoke the shaped operation or the local output-parameter form.
 * @param name Registered operation.
 * @param ordinal Warp overload index.
 * @param x Typed input scalars in order.
 * @return Four forward components in reference order.
 * @throws std::logic_error For invalid operands or an unsupported operation.
 */
Value Evaluate(std::string_view name, unsigned ordinal, std::span<const Value> x) {
    const auto rotation = [&](unsigned i) { return Quat(x[i], x[i + 1], x[i + 2], x[i + 3]); };
    if (name == "quat_from_axis_angle") {
        return Warp::Apply(name, std::array{Vec(x.first(3)), x[3]});
    }
    if (name == "quat_rpy") {
        return Warp::Apply(name, x);
    }
    if (name == "quat_slerp") {
        return Warp::Apply(name, std::array{rotation(0), rotation(4), x[8]});
    }
    if (ordinal == 4) {
        Vector3 axis;
        Value   angle;
        QuatToAxisAngle(
            {
                {x[0], x[1], x[2]},
                x[3]
        },
            axis,
            angle);
        return Vec({axis.x_, axis.y_, axis.z_, angle});
    }
    return Vec(Warp::ApplyComponents(name, std::array{rotation(0)}));
}

/**
 * @brief Record all independent gradients and forward words in a single dispatch.
 * @param name Rotation operation.
 * @param ordinal Warp overload index.
 * @param bits Precision of operands and results.
 * @param width Number of differentiated inputs.
 * @param lanes Independent rows of input data.
 * @param mode Math implementation to select for transcendental operations.
 * @return Executable rotation program.
 * @throws std::logic_error For an invalid recording.
 */
Kernel Program(
    std::string_view name,
    unsigned         ordinal,
    unsigned         bits,
    unsigned         width,
    unsigned         lanes,
    MathMode         mode) {
    return Kernel(
        [&] {
            const auto words  = bits == 64 ? 2u : 1u;
            const auto stride = (width + 4) * words;
            const auto table = Table("inputs"), output = AtomicBuffer("output", lanes * stride);
            const auto base = Tid() * UInt(stride);
            std::vector<Value> data;
            for (unsigned i = 0; i < stride; i += words) {
                const auto low = ReadWord(table, base + UInt(i));
                data.push_back(
                    bits == 64   ? AsFloat64(low, ReadWord(table, base + UInt(i + 1)))
                    : bits == 16 ? AsFloat16(low)
                                 : AsFloat(low));
            }
            /*
             * Each lane supplies four independent output weights. Differentiate
             * the flattened coordinates once, keeping two words per double.
             */
            const auto inputs = std::span(data).first(width);
            const auto result = Evaluate(name, ordinal, inputs);
            const auto values = Vec({result[0], result[1], result[2], result[3]});
            const auto slopes = Gradients(values, inputs, Vec(std::span(data).last(4)));
            for (unsigned i = 0; i < width + 4; ++i) {
                const auto value = i < 4 ? values[i] : slopes[i - 4];
                const auto index = base + UInt(i * words);
                if (bits == 64) {
                    const auto pair = Bits64(value);
                    (void)AtomicExchange(output, index, pair[0]);
                    (void)AtomicExchange(output, index + UInt(1), pair[1]);
                } else {
                    (void)AtomicExchange(output, index, bits == 16 ? Bits16(value) : AsUInt(value));
                }
            }
        },
        mode);
}

/**
 * @brief Compare one million independent rotations without relying on a fixed expected hash.
 * @param path Warp inputs, cotangents, outputs and input gradients, in raw binary32 words.
 * @throws std::runtime_error For invalid data or any mismatch against the Warp CPU reference.
 */
void Sweep(const char* path) {
    constexpr unsigned         kLanes = 1000000, kWords = kLanes * 5;
    std::ifstream              file(path, std::ios::binary);
    std::vector<std::uint32_t> data(kWords), expected(kWords), actual(kWords);
    file.read(reinterpret_cast<char*>(data.data()), kWords * sizeof(std::uint32_t));
    file.read(reinterpret_cast<char*>(expected.data()), kWords * sizeof(std::uint32_t));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Expected a million rotation probes");
    }
    const Computer   cpu(Backend::CPU);
    const std::array tables{std::span<const std::uint32_t>(data)};
    const std::array buffers{std::span(actual)};
    unsigned         mismatches = 0;
    for (auto mode : {MathMode::WARP_CPU, MathMode::PORTABLE}) {
        /*
         * A unit x axis exposes the rounded sine and cosine directly.
         * The other two components retain the sign of zero, and the
         * last word contracts the analytic angle column with all seeds.
         */
        const auto kernel = Kernel(
            [] {
                const auto table = Table("input"), output = AtomicBuffer("rotation", kWords);
                const auto base = Tid() * UInt(5);
                const auto read = [&](unsigned i) {
                    return AsFloat(ReadWord(table, base + UInt(i)));
                };
                const auto x = read(0), zero = Constant(0);
                const auto q = QuatFromAxisAngle({Constant(1), zero, zero}, x);
                const auto y = Vec({q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_});
                const auto g =
                    Gradients(y, std::array{x}, Vec({read(1), read(2), read(3), read(4)}));
                for (unsigned i = 0; i < 5; ++i) {
                    (void)AtomicExchange(output, base + UInt(i), AsUInt(i < 4 ? y[i] : g[0]));
                }
            },
            mode);
        std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
        cpu.Run(kernel, Dispatch{kLanes, {}, {}, {}, tables, buffers, {}});
        const auto label   = mode == MathMode::WARP_CPU ? "WARP_CPU" : "PORTABLE";
        unsigned   forward = 0, backward = 0;
        for (std::size_t i = 0; i < actual.size(); ++i) {
            if (expected[i] != actual[i]) {
                auto& errors = i % 5 == 4 ? backward : forward;
                if (errors++ < 5) {
                    std::cerr << label << " lane " << i / 5 << " column " << i % 5 << " angle 0x"
                              << std::hex << data[i - i % 5] << " Warp 0x" << expected[i]
                              << " got 0x" << actual[i] << std::dec << '\n';
                }
            }
        }
        std::cout << label << " " << forward << "/4000000 forward, " << backward
                  << "/1000000 gradient words unequal" << std::endl;
        mismatches += forward + backward;
    }
    if (mismatches) {
        throw std::runtime_error("Quaternion sweep mismatch");
    }
}

/**
 * @brief Validate the reference layout and compare the selected execution paths.
 * @param path Pinned reference text.
 * @param mode CPU alone, all host devices, or portable cross-device comparison.
 * @throws std::runtime_error For a malformed reference, failed dispatch or unequal words.
 */
void Replay(const char* path, std::string_view mode) {
    const bool    portable = mode == "portable" || mode == "portable-cpu";
    std::ifstream file(path);
    unsigned      lanes{}, seed{};
    if (!(file >> lanes >> seed) ||
        !((lanes == 67 && seed == 2143760951u) || (lanes == 4097 && seed == 3085319759u))) {
        throw std::runtime_error("Invalid quaternion reference header");
    }
    std::vector<Computer> targets;
    targets.emplace_back(Backend::CPU);
    if (mode == "all" || mode == "portable") {
        for (const auto& device : Devices()) {
            const auto backend = device.backend_;
            const bool host    = backend == Backend::CPU_JIT || backend == Backend::CPP_JIT_LLVM;
            if (host || (portable && backend != Backend::CPU && !IsTensorBackend(backend))) {
                targets.emplace_back(device);
            }
        }
    }
    unsigned failures = 0, differences = 0, words = 0;
    if (portable) {
        std::cout << "Portable comparison excludes binary64 trigonometry\n";
    }
    for (std::string_view name :
         {"quat_from_axis_angle", "quat_rpy", "quat_to_axis_angle", "quat_slerp"}) {
        const auto width = name == "quat_rpy" ? 3u : name == "quat_slerp" ? 9u : 4u;
        for (unsigned ordinal = 0; ordinal < (name == "quat_to_axis_angle" ? 5u : 4u); ++ordinal) {
            const auto  bits   = std::array{16u, 32u, 64u, 32u, 32u}[ordinal];
            const auto  stride = (width + 4) * (bits == 64 ? 2u : 1u);
            std::string op;
            unsigned    slot{}, precision{}, count{};
            if (!(file >> op >> slot >> precision >> count) || op != name || slot != ordinal ||
                bits != precision || width != count) {
                throw std::runtime_error("Unexpected quaternion overload");
            }
            std::vector<std::uint32_t> rows(lanes * stride), expected(rows.size()),
                actual(rows.size());
            for (unsigned lane = 0; lane < lanes; ++lane) {
                for (auto& word : std::span(rows).subspan(lane * stride, stride)) {
                    file >> word;
                }
                for (auto& word : std::span(expected).subspan(lane * stride, stride)) {
                    file >> word;
                }
                if (!file) {
                    throw std::runtime_error("Truncated quaternion row");
                }
            }
            if (portable && bits == 64) {
                continue;
            }
            const std::array tables{std::span<const std::uint32_t>(rows)};
            const std::array outputs{std::span(actual)};
            const auto       kernel = Program(
                name,
                ordinal,
                bits,
                width,
                lanes,
                portable ? MathMode::PORTABLE : MathMode::WARP_CPU);
            for (const auto& computer : targets) {
                const auto& device = computer.Target();
                std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
                computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, outputs, {}});
                /*
                 * Portable trigonometry has its own rounding. Count its
                 * differences from Warp separately, then require all other
                 * devices to reproduce the portable CPU words exactly.
                 */
                if (portable && device.backend_ == Backend::CPU) {
                    for (std::size_t i = 0; i < actual.size(); ++i) {
                        differences += expected[i] != actual[i];
                    }
                    words += actual.size();
                    expected = actual;
                }
                unsigned forward = 0, backward = 0;
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    if (actual[i] != expected[i]) {
                        auto& errors = i % stride < (bits == 64 ? 8u : 4u) ? forward : backward;
                        if (!errors++) {
                            std::cerr
                                << "Quaternion mismatch " << name << "#" << ordinal << " "
                                << Name(device.backend_) << " lane " << i / stride << " column "
                                << i % stride << (portable ? " CPU 0x" : " Warp 0x") << std::hex
                                << expected[i] << " actual 0x" << actual[i] << std::dec << '\n';
                        }
                    }
                }
                failures += forward + backward;
                std::cout << (portable ? "PARALLIX_PORTABLE_ROTATION," : "PARALLIX_QUATERNION,")
                          << Name(device.backend_) << ',' << device.index_ << ',' << name << ','
                          << ordinal << ',' << lanes << ',' << seed << ',' << actual.size() << ','
                          << forward << ',' << backward;
                if (lanes == 67) {
                    for (auto word : actual) {
                        std::cout << ',' << word;
                    }
                }
                std::cout << std::endl;
            }
        }
    }
    if (!(file >> std::ws).eof() || failures) {
        throw std::runtime_error("Quaternion comparison failed");
    }
    if (portable) {
        std::cout << "Portable CPU vs Warp " << differences << '/' << words << " unequal\n";
        if (differences) {
            throw std::runtime_error("Portable CPU and Warp rotation results differ");
        }
        std::cout << "Portable rotation checks passed on " << targets.size() << " devices\n";
    } else {
        std::cout << "Quaternion angle checks passed\n";
    }
}
}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Select the CPU implementations and reference data.
 * @param argc Argument count.
 * @param argv Program, target mode and fixture path.
 * @return Zero after every comparison succeeds.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "sweep") {
            XOS::Parallix::Sweep(argv[2]);
            return 0;
        }
        if (argc != 3 ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all" &&
             std::string_view(argv[1]) != "portable" &&
             std::string_view(argv[1]) != "portable-cpu")) {
            throw std::invalid_argument(
                "Expected cpu|all|portable|portable-cpu|sweep and a quaternion reference");
        }
        XOS::Parallix::CheckTypes();
        XOS::Parallix::Replay(argv[2], argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
