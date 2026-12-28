/**
 * @file rotation.cc
 * @brief Compare typed Euler, swing-twist and affine programs to Warp CPU and Tape.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>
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
 * @brief Track each typed call independently of its reference file.
 */
struct Signature {
    /**
     * @brief Warp name without the module prefix.
     */
    std::string_view name_;
    /**
     * @brief Coordinate precision, floating input count, integer axis count and result width.
     */
    unsigned bits_, inputs_, axes_, outputs_;
};

/**
 * @brief All supported rotations, including the three user overloads for matrix decomposition.
 */
constexpr Signature kCalls[] = {
    {        "quat_from_euler", 32,  3, 3,  4},
    {          "quat_to_euler", 32,  4, 3,  3},
    {            "quat_to_rpy", 32,  4, 0,  3},
    {             "quat_twist", 32,  7, 0,  4},
    {       "quat_twist_angle", 32,  7, 0,  1},
    {"quat_twist_angle_signed", 32,  7, 0,  1},
    {    "transform_decompose", 16, 16, 0, 10},
    {    "transform_decompose", 32, 16, 0, 10},
    {    "transform_decompose", 64, 16, 0, 10}
};

/**
 * @brief Exercise precision and rank rejection in a valid host recording.
 * @throws std::runtime_error If a malformed rotation is accepted.
 */
void CheckTypes() {
    (void)Kernel(
        [] {
            const auto scalar = Constant(1), half = Float16(1);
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
            const auto v    = Vec({scalar, scalar, scalar});
            const auto axis = UInt(0);
            invalid("quat_from_euler", std::array{v, scalar, UInt(1), axis});
            invalid("quat_from_euler", std::array{Vec({scalar, scalar}), axis, UInt(1), axis});
            invalid("quat_to_euler", std::array{q, axis, Integer(IntegerType::I16, axis), axis});
            invalid("quat_to_euler", std::array{h, axis, UInt(1), axis});
            invalid("quat_to_rpy", std::array{Vec({scalar, scalar, scalar, scalar})});
            invalid("quat_twist", std::array{v, h});
            invalid("quat_twist_angle", std::array{v, v});
            invalid("quat_twist_angle_signed", std::array{Vec({scalar, scalar}), q});
            invalid(
                "transform_decompose",
                std::array{
                    Mat({{scalar, scalar}, {scalar, scalar}}
                    )
            });
            Buffer("value").Store(Tid(), q[0]);
        },
        MathMode::WARP_CPU);
}

/**
 * @brief Resolve the shaped call with its original algebraic argument kinds.
 * @param call Warp name and type layout.
 * @param x Ordered typed operands, followed by any integer axis indices.
 * @return Flattened floating coordinates in Warp result order.
 * @throws std::logic_error For invalid arguments or result dimensions.
 */
std::vector<Value> Evaluate(const Signature& call, std::span<const Value> x) {
    const auto name = call.name_;
    if (name == "transform_decompose") {
        return Warp::ApplyComponents(name, std::array{Mat(4, 4, x)});
    }
    const auto q = [&](unsigned i) { return Quat(x[i], x[i + 1], x[i + 2], x[i + 3]); };
    if (call.axes_) {
        const auto a = call.inputs_ == 3 ? Vec(x.first(3)) : q(0);
        return Warp::ApplyComponents(
            name, std::array{a, x[call.inputs_], x[call.inputs_ + 1], x[call.inputs_ + 2]});
    }
    if (name == "quat_to_rpy") {
        return Warp::ApplyComponents(name, std::array{q(0)});
    }
    return Warp::ApplyComponents(name, std::array{Vec(x.first(3)), q(3)});
}

/**
 * @brief Record one kernel for a shaped forward call and its full vector-Jacobian product.
 * @param call Expected input and output types.
 * @param lanes Independent reference rows.
 * @param mode Portable or native CPU trigonometric operations.
 * @return A program consuming only operands and independent output weights.
 * @throws std::logic_error For an unsupported operation or operand precision.
 */
Kernel Program(const Signature& call, unsigned lanes, MathMode mode) {
    return Kernel(
        [&] {
            const auto [name, bits, width, axes, outputs] = call;
            const auto words                              = bits == 64 ? 2u : 1u;
            const auto stride                             = words * (width + outputs) + axes;
            const auto table = Table("input"), output = AtomicBuffer("output", lanes * stride);
            const auto base  = Tid() * UInt(stride);
            const auto read  = [&](unsigned i) { return ReadWord(table, base + UInt(i)); };
            const auto value = [&](unsigned i) {
                const auto low = read(i * words);
                return bits == 64   ? AsFloat64(low, read(i * words + 1))
                       : bits == 16 ? AsFloat16(low)
                                    : AsFloat(low);
            };
            /*
             * Store axes as signed integers so differentiation must return
             * integer zeros even for repeated or data-dependent indices.
             */
            std::vector<Value> x, g;
            for (unsigned i = 0; i < width; ++i) {
                x.push_back(value(i));
            }
            for (unsigned i = 0; i < outputs; ++i) {
                g.push_back(value(width + i));
            }
            for (unsigned i = 0; i < axes; ++i) {
                x.push_back(Integer(IntegerType::I32, read(stride - axes + i)));
            }
            const auto y = Evaluate(call, x);
            if (y.size() != outputs) {
                throw std::logic_error("Wrong output width for " + std::string(name));
            }
            const auto slopes = Gradients(Vec(y), x, Vec(g));
            for (unsigned i = 0; i < width + outputs; ++i) {
                const auto v     = i < outputs ? y[i] : slopes[i - outputs];
                const auto index = base + UInt(i * words);
                if (bits == 64) {
                    const auto parts = Bits64(v);
                    (void)AtomicExchange(output, index, parts[0]);
                    (void)AtomicExchange(output, index + UInt(1), parts[1]);
                } else {
                    (void)AtomicExchange(output, index, bits == 16 ? Bits16(v) : AsUInt(v));
                }
            }
            for (unsigned i = 0; i < axes; ++i) {
                (void)AtomicExchange(
                    output, base + UInt(stride - axes + i), LowWord(slopes[width + i]));
            }
        },
        mode);
}

/**
 * @brief Compare every word, preserving signed zeros and nonfinite derivative encodings.
 * @param path Pinned Warp fixture.
 * @param mode CPU only or all available general devices.
 * @param math Select the portable or host math contract.
 * @throws std::runtime_error For a malformed reference, dispatch failure or unequal output.
 */
void Replay(const char* path, std::string_view mode, MathMode math) {
    std::ifstream file(path);
    unsigned      lanes{}, seed{};
    if (!(file >> lanes >> seed) ||
        !((lanes == 96 && seed == 1103515245u) || (lanes == 6144 && seed == 3073836711u))) {
        throw std::runtime_error("Invalid rotation header");
    }
    std::vector<Computer> targets;
    targets.emplace_back(Backend::CPU);
    if (mode == "all") {
        for (const auto& device : Devices()) {
            const auto b    = device.backend_;
            const bool host = b == Backend::CPU_JIT || b == Backend::CPP_JIT_LLVM;
            if (host || (math == MathMode::PORTABLE && b != Backend::CPU && !IsTensorBackend(b))) {
                targets.emplace_back(device);
            }
        }
    }
    unsigned mismatches = 0;
    for (const auto& call : kCalls) {
        std::string name;
        unsigned    bits{}, width{}, axes{}, count{};
        if (!(file >> name >> bits >> width >> axes >> count) || name != call.name_ ||
            bits != call.bits_ || width != call.inputs_ || axes != call.axes_ ||
            count != call.outputs_) {
            throw std::runtime_error("Wrong rotation signature");
        }
        const auto                 words  = bits == 64 ? 2u : 1u;
        const auto                 stride = (width + count) * words + axes;
        std::vector<std::uint32_t> data(lanes * stride), expected(data.size()), actual(data.size());
        for (unsigned i = 0; i < lanes; ++i) {
            for (auto& word : std::span(data).subspan(i * stride, stride)) {
                file >> word;
            }
            for (auto& word : std::span(expected).subspan(i * stride, stride)) {
                file >> word;
            }
            if (!file) {
                throw std::runtime_error("Truncated rotation record");
            }
        }
        const auto       kernel = Program(call, lanes, math);
        const std::array tables{std::span<const std::uint32_t>(data)};
        const std::array buffers{std::span(actual)};
        /*
         * Use the same CPU computation as a second reference for the three
         * angle conversions whose scalar math differs from Darwin libm.
         * Always report the direct Warp comparison before switching oracles.
         */
        const bool compareCPU =
            math == MathMode::PORTABLE &&
            (name == "quat_from_euler" || name == "quat_to_euler" || name == "quat_to_rpy");
        for (const auto& computer : targets) {
            const auto& device = computer.Target();
            std::ranges::transform(expected, actual.begin(), [](auto w) { return ~w; });
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers, {}});
            if (compareCPU && device.backend_ == Backend::CPU) {
                unsigned values = 0, slopes = 0;
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    if (actual[i] != expected[i]) {
                        ++(i % stride < count * words ? values : slopes);
                    }
                }
                std::cout << "Portable vs Warp," << name << ',' << values << ',' << slopes << ','
                          << actual.size() << '\n';
                expected = actual;
            }
            unsigned forwards = 0, gradients = 0;
            for (std::size_t i = 0; i < actual.size(); ++i) {
                if (actual[i] != expected[i]) {
                    auto& errors = i % stride < count * words ? forwards : gradients;
                    if (errors++ < 3) {
                        std::cerr << "Rotation mismatch " << Name(device.backend_) << " " << name
                                  << " " << bits << " lane " << i / stride << " column "
                                  << i % stride << (compareCPU ? " CPU 0x" : " Warp 0x") << std::hex
                                  << expected[i] << " got 0x" << actual[i] << std::dec << '\n';
                    }
                }
            }
            mismatches += forwards + gradients;
            std::cout << (math == MathMode::PORTABLE ? "PARALLIX_ROTATION,"
                                                     : "PARALLIX_HOST_ROTATION,")
                      << Name(device.backend_) << ',' << device.index_ << ',' << name << ',' << bits
                      << ',' << lanes << ',' << seed << ',' << actual.size() << ',' << forwards
                      << ',' << gradients;
            if (lanes == 96 || compareCPU) {
                for (auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (!(file >> std::ws).eof() || mismatches) {
        throw std::runtime_error("Rotation comparison failed");
    }
    std::cout
        << (math == MathMode::PORTABLE ? "Rotation device checks passed\n"
                                       : "Host rotation checks passed\n");
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Select the device roster and math implementation.
 * @param argc Executable and two or three arguments.
 * @param argv Target mode, fixture and optional native CPU math selector.
 * @return Zero after all comparisons pass.
 */
int main(int argc, char** argv) {
    try {
        using namespace XOS::Parallix;
        if ((argc != 3 && argc != 4) ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all") ||
            (argc == 4 && std::string_view(argv[3]) != "host")) {
            throw std::invalid_argument("Expected cpu|all, reference and optional host");
        }
        CheckTypes();
        Replay(argv[2], argv[1], argc == 4 ? MathMode::WARP_CPU : MathMode::PORTABLE);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
