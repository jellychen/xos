/**
 * @file combo.cc
 * @brief Replay random Warp expression chains and compare every instruction result.
 */

#include "combo.h"

#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/nodes/scalar.h>
#include <parallix/core/nodes/spatial.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace XOS::Parallix {

namespace {

/**
 * @brief A program uses one of 32 opcodes per step.
 */
constexpr unsigned kSteps = 16;

/**
 * @brief The feedback graph uses four times as many steps in a quarter-size batch.
 */
constexpr unsigned kFeedbackSteps = 64;

/**
 * @brief Stream one batch of Warp inputs and traces per device dispatch.
 */
constexpr unsigned kBatch = 32768;

/**
 * @brief Each row begins with the accumulator, then opcode and three operands per step.
 */
constexpr unsigned kStride = 1 + kSteps * 4;

/**
 * @brief Emit mutually exclusive instruction bodies inside a device loop.
 * @param op Unsigned opcode in the inclusive range zero to forty-seven.
 * @param x Current accumulator snapshot.
 * @param a First random operand.
 * @param b Second random operand.
 * @param c Third random operand.
 * @param extended Include operations using the longer feedback schedule.
 * @return Unclipped result of this instruction.
 * @throws std::logic_error For invalid expressions or scope.
 */
Value Evaluate(Value op, Value x, Value a, Value b, Value c, bool extended = false) {
    const auto y  = Local(Constant(0));
    const auto on = [&](unsigned code, auto evaluate) {
        If((op ^ UInt(code)) < UInt(1), [&] { y.Set(evaluate()); });
    };
    on(0, [&] { return x + a; });
    on(1, [&] { return a - x; });
    on(2, [&] { return x * b; });
    on(3, [&] { return x / (Abs(c) + 0.0625f); });
    on(4, [&] { return Sqrt(Abs(x - a)); });
    on(5, [&] { return Min(x, a) + Max(x, b); });
    on(6, [&] { return Exercised::Apply("lerp", std::array{x, b, c}); });
    on(7, [&] { return Floor(x * b) - Ceil(x + a); });
    on(8, [&] { return Abs(x) - Abs(a + b); });
    on(9, [&] { return Dot(Vec({x, a, b}), Vec({c, x, a})); });
    on(10, [&] { return Cross(Vec({a, x, c}), Vec({b, a, x}))[0]; });
    on(11, [&] { return Rotate(Quat(a, b, c, x), Vec({x, c, a}))[1]; });
    on(12, [&] { return (Quat(x, a, c, b) * Quat(c, b, a, x))[3]; });
    on(13, [&] { return Length(Vec({x, b, c})); });
    on(14,
       [&] { return TransformPoint(Pose(Vec({b, a, c}), Quat(a, c, x, b)), Vec({a, b, x}))[2]; });
    on(15, [&] { return Select(x < a, c - x * b, x * a + c); });
    on(16, [&] { return Dot(Quat(x, b, c, a), Quat(a, b, x, c)); });
    on(17, [&] { return Normalize(Vec({x, a, b}))[0]; });
    on(18, [&] { return Normalize(Quat(b, x, c, a))[1]; });
    on(19, [&] {
        return Warp::Apply("quat_rotate_inv", std::array{Quat(a, b, x, c), Vec({c, x, b})})[0];
    });
    on(20, [&] {
        return Determinant(Mat({
            {x, a},
            {b, c}
        }));
    });
    on(21, [&] {
        return (
            Mat({
                {x, a},
                {b, c}
        }) *
            Vec({b, c}))[0];
    });
    on(22, [&] { return CopySign(x + b, a); });
    on(23, [&] { return SmoothStep(Constant(-2), Constant(2), x + a); });
    on(24, [&] { return Round(x + c); });
    on(25, [&] { return Rint(x - a); });
    on(26, [&] { return Frac(x * c); });
    on(27, [&] { return Trunc(x - a) * b; });
    on(28, [&] { return Step(x + a) + Sign(x - b); });
    on(29, [&] { return NormL1(Vec({x, a, b})); });
    on(30, [&] { return LengthSquared(Vec({x, c, b})); });
    on(31, [&] { return Inverse(Pose(Vec({x, b, a}), Quat(b, a, c, x)))[1]; });
    if (extended) {
        on(32, [&] { return NormHuber(Vec({a, x, b}), Constant(1)); });
        on(33, [&] { return NormPseudoHuber(Vec({a, x, c}), Constant(2)); });
        on(34, [&] { return SmoothNormalize(Vec({a, x, b}), Constant(2))[1]; });
        on(35, [&] { return Min(Vec({x, a, c})) - Max(Vec({x, b, c})); });
        on(36, [&] { return Float(ArgMin(Vec({x, a, b}))) - Float(ArgMax(Vec({a, x, c}))); });
        on(37, [&] { return Trace(Outer(Vec({a, b, x}), Vec({x, c, a}))); });
        on(38, [&] {
            return Transpose(Mat({
                       {a, b},
                       {x, c}
            }))[0][1] +
                   c;
        });
        on(39, [&] { return CwMul(Vec({a, x, c}), Vec({x, b, a}))[1]; });
        on(40, [&] { return Warp::Apply("quat_to_matrix", std::array{Quat(a, x, c, b)})[2][1]; });
        on(41, [&] {
            return (
                Pose(Vec({c, x, b}), Quat(a, b, x, c)) * Pose(Vec({x, a, b}), Quat(c, x, b, a)))[1];
        });
        on(42, [&] {
            return VelocityAtPoint(
                       {
                           {x, b, a},
                           {b, x, c}
            },
                       {a, c, x})
                .y_;
        });
        on(43, [&] {
            return SpatialCross(
                       {
                           {a, x, b},
                           {x, b, c}
            },
                       {{x, c, a}, {a, x, b}})
                .bottom_.z_;
        });
        on(44, [&] {
            return SpatialCrossDual(
                       {
                           {c, b, x},
                           {x, a, b}
            },
                       {{x, c, b}, {a, x, b}})
                .top_.x_;
        });
        on(45, [&] {
            return SpatialDot(
                {
                    {a, x, b},
                    {c, x, a}
            },
                {{x, b, x}, {b, c, a}});
        });
        on(46, [&] {
            return Warp::Apply(
                "transform_vector",
                std::array{Pose(Vec({c, b, x}), Quat(b, x, c, a)), Vec({x, a, c})})[0];
        });
        on(47, [&] { return Trace(Diag(Vec({x, b, a}))); });
    }
    return y.Get();
}

/**
 * @brief Check the stream and reject duplicate opcode sequences across batches.
 * @param inputs Batch of row-major f32 operands.
 * @param seen All program words in the current run.
 * @throws std::runtime_error For invalid operands or repeated sequences.
 */
void CheckPrograms(std::span<const float> inputs, std::unordered_set<std::string>& seen) {
    if (!std::ranges::all_of(inputs, [](float x) { return std::isfinite(x); })) {
        throw std::runtime_error("Nonfinite program operand");
    }
    for (std::size_t row = 0; row < inputs.size(); row += kStride) {
        std::string word(kSteps, '\0');
        for (unsigned j = 0; j < kSteps; ++j) {
            const auto op = inputs[row + 1 + 4 * j];
            if (op < 0 || op >= 32 || op != std::trunc(op)) {
                throw std::runtime_error("Invalid program opcode");
            }
            word[j] = static_cast<char>(op);
        }
        if (!seen.insert(word).second) {
            throw std::runtime_error("Repeated operator sequence");
        }
    }
}

/**
 * @brief Reconstruct a failing instruction without storing a second device trace.
 * @param seed Seed from the binary header.
 * @param lane Global program number.
 * @param step Zero-based instruction number.
 * @return Opcode selected by the Warp PCG stream.
 */
unsigned ReplayOpcode(std::uint32_t seed, std::uint32_t lane, unsigned step) {
    const auto next = [](std::uint32_t state) {
        const auto a = state * 747796405u + 2891336453u;
        const auto b = (a ^ (a >> ((a >> 28) + 4))) * 277803737u;
        return b ^ (b >> 22);
    };
    auto state = next(seed + next(lane));
    for (unsigned i = 0; i < 4 + 4 * step; ++i) {
        state = next(state);
    }
    return state % 48;
}
}  // namespace

/**
 * @brief Build a device-resident program mixing previous outputs with the complete smoke trace.
 * @param seed Seed for the independent Warp-compatible stream per lane.
 * @return Device graph exposing all 64 intermediate words.
 * @throws std::logic_error For an invalid recording.
 */
Kernel FeedbackProbe(std::uint32_t seed) {
    return Kernel([=] {
        const auto bank = Table("bank"), out = AtomicBuffer("out", kSteps * kBatch);
        const auto lane   = ToUInt(Param("start")) + Tid();
        const auto state  = RandInit(UInt(seed), lane);
        const auto sample = [&](Value index) {
            const auto word = ReadWord(bank, index % UInt(kObservationCount));
            const auto bits = word ^ (word >> UInt(10)) ^ (word >> UInt(20));
            return Float(bits & UInt(65535)) * 0.00006103515625f - 2.0f;
        };
        /*
         * Snapshot all four registers before writing any new value.
         * Delay lines and a per-step random branch create fan-in across time.
         */
        const auto current  = Local(sample(lane));
        const auto previous = Local(sample(RandU(state)));
        const auto older    = Local(sample(RandU(state)));
        const auto delayed  = Local(sample(RandU(state)));
        ForRange(UInt(kFeedbackSteps), [&](Value j) {
            const auto x = current.Get(), p = previous.Get(), q = older.Get(), r = delayed.Get();
            const auto op = RandU(state) % UInt(48);
            const auto a  = sample(RandU(state));
            const auto b  = p + sample(RandU(state));
            const auto c  = Select((RandU(state) & UInt(1)) < UInt(1), q - r, q + r);
            const auto y  = Evaluate(op, x, a, b, c, true);
            (void)AtomicExchange(out, Tid() * UInt(kFeedbackSteps) + j, AsUInt(y));
            delayed.Set(q);
            older.Set(p);
            previous.Set(x);
            current.Set(Min(Max(y, -16.0f), 16.0f));
        });
    });
}

/**
 * @brief Build one data-driven kernel for all of the random programs.
 * @return Device graph with an intermediate raw result at every step.
 * @throws std::logic_error For a rejected recording.
 */
Kernel ComboProbe() {
    return Kernel([] {
        const auto input = Input("input"), output = AtomicBuffer("out", kSteps * kBatch);
        const auto start = Tid() * UInt(kStride);
        const auto state = Local(input[start]);
        ForRange(UInt(kSteps), [&](Value j) {
            const auto base = start + j * UInt(4);
            const auto code = ToUInt(input[base + UInt(1)]);
            const auto a = input[base + UInt(2)], b = input[base + UInt(3)],
                       c      = input[base + UInt(4)];
            const auto result = Evaluate(code, state.Get(), a, b, c);
            (void)AtomicExchange(output, Tid() * UInt(kSteps) + j, AsUInt(result));
            state.Set(Min(Max(result, -16.0f), 16.0f));
        });
    });
}

/**
 * @brief Compare each program with Warp on CPU and then against the verified CPU trace.
 * @param computer Selected device.
 * @param input Payload following the stress header.
 * @param seed Seed reported on replay.
 * @param lanes Number of distinct programs.
 * @param steps Number of trace words per program.
 * @param reference CPU results retained by the caller for later adapters.
 * @return Count of unequal intermediate words.
 * @throws std::runtime_error For malformed input, missing reference or duplicate programs.
 */
std::size_t TestComboStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference) {
    const auto& device   = computer.Target();
    const bool  cpu      = device.backend_ == Backend::CPU;
    const bool  feedback = steps == kFeedbackSteps;
    if ((!feedback && steps != kSteps) || !lanes || lanes > 1000000 ||
        (!cpu && reference.size() != lanes * steps)) {
        throw std::runtime_error("Invalid program header or missing CPU trace");
    }
    if (cpu) {
        reference.clear();
        reference.reserve(lanes * steps);
    }
    std::vector<std::uint32_t> bank;
    if (feedback) {
        std::uint32_t count{};
        if (!input.read(reinterpret_cast<char*>(&count), sizeof(count)) ||
            count != kObservationCount) {
            throw std::runtime_error("Invalid feedback source count");
        }
        bank.resize(count);
        if (!input.read(
                reinterpret_cast<char*>(bank.data()), bank.size() * sizeof(std::uint32_t))) {
            throw std::runtime_error("Truncated feedback sources");
        }
    }
    const auto                      kernel      = feedback ? FeedbackProbe(seed) : ComboProbe();
    const auto                      batch       = kBatch * kSteps / steps;
    std::size_t                     differences = 0;
    std::unordered_set<std::string> seen;
    if (cpu && !feedback) {
        seen.reserve(lanes);
    }
    std::vector<std::uint32_t> words(kBatch * kSteps);
    for (unsigned first = 0; first < lanes; first += batch) {
        const auto                 count = std::min(batch, lanes - first);
        std::vector<float>         data(feedback ? 0 : kStride * count);
        std::vector<std::uint32_t> expected(steps * count);
        if ((!feedback &&
             !input.read(reinterpret_cast<char*>(data.data()), data.size() * sizeof(float))) ||
            !input.read(
                reinterpret_cast<char*>(expected.data()),
                expected.size() * sizeof(std::uint32_t))) {
            throw std::runtime_error("Truncated random program batch");
        }
        if (cpu && !feedback) {
            CheckPrograms(data, seen);
        } else if (
            !cpu &&
            !std::equal(expected.begin(), expected.end(), reference.begin() + first * steps)) {
            throw std::runtime_error("Program reference changed after CPU verification");
        }
        std::ranges::fill(words, UINT32_MAX);
        const std::array outputs{std::span<std::uint32_t>(words)};
        if (feedback) {
            const std::array tables{std::span<const std::uint32_t>(bank)};
            const std::array params{static_cast<float>(first)};
            computer.Run(kernel, Dispatch{count, {}, params, {}, tables, outputs, {}});
        } else {
            const std::array views{View(data)};
            computer.Run(kernel, Dispatch{count, {}, {}, {}, {}, outputs, views});
        }
        for (unsigned i = 0; i < expected.size(); ++i) {
            const auto target = cpu ? expected[i] : reference[first * steps + i];
            if (words[i] != target && ++differences <= 8) {
                const auto row = i / steps, step = i % steps;
                const auto op = feedback
                                    ? ReplayOpcode(seed, first + row, step)
                                    : static_cast<unsigned>(data[kStride * row + 1 + 4 * step]);
                std::cerr << Name(device.backend_) << " seed " << seed << " program " << first + row
                          << " step " << step << " op " << op << (cpu ? " Warp 0x" : " CPU 0x")
                          << std::hex << target << " actual 0x" << words[i] << std::dec << '\n';
            }
        }
        if (cpu) {
            reference.insert(reference.end(), words.begin(), words.begin() + expected.size());
        }
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after program trace");
    }
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << lanes * steps << ',' << differences
              << (feedback ? ",feedback\n" : ",combo\n");
    return differences;
}

}  // namespace XOS::Parallix
