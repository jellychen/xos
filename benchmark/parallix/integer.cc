/**
 * @file integer.cc
 * @brief Replay mixed integer expression chains and expose every intermediate word.
 */

#include "integer.h"

#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/random.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Order of type groups in the independent Warp stream.
 */
constexpr std::array kTypes{
    IntegerType::I8,
    IntegerType::U8,
    IntegerType::I16,
    IntegerType::U16,
    IntegerType::I32,
    IntegerType::U32,
    IntegerType::I64,
    IntegerType::U64};

/**
 * @brief Per-type observation labels for diagnostics and overload mapping.
 */
constexpr std::array kLabels{
    "integer.int8",
    "integer.uint8",
    "integer.int16",
    "integer.uint16",
    "integer.int32",
    "integer.uint32",
    "integer.int64",
    "integer.uint64"};

/**
 * @brief One output per instruction and two words per 64-bit output.
 */
constexpr unsigned kSteps = 32;

/**
 * @brief Four extra binary32 conversions sample inputs eight steps apart.
 */
constexpr unsigned kConversions = kSteps / 8;

/**
 * @brief Maximum number of concurrent programs per device submission.
 */
constexpr unsigned kBatch = 8192;

/**
 * @brief Small sample count per type, including seven edge cases.
 */
constexpr unsigned kFixed = 37;

/**
 * @brief Fixed sample seed shared with integer-reference.py.
 */
constexpr std::uint32_t kSeed = 3480491977u;

/**
 * @brief Build one program interpreter specialized for a particular integer type.
 * @param group Index of the integer type.
 * @param seed Reproducible stream seed.
 * @param fixed Run every operator on each fixed input or chain random operations.
 * @return A graph that keeps the input history and random state on the device.
 * @throws std::logic_error For a failed recording.
 */
Kernel Program(unsigned group, std::uint32_t seed, bool fixed) {
    const auto     type  = kTypes[group];
    const unsigned bits  = 8u << (group / 2);
    const bool     wide  = bits == 64;
    const unsigned width = wide ? 2 : 1;
    return Kernel([=] {
        /*
         * Specialize widths at recording time. The dynamic lane offset allows
         * every batch on a device to use the same compiled pipeline.
         */
        const auto out =
            AtomicBuffer("words", (fixed ? kFixed : kBatch) * (kSteps * width + kConversions));
        const auto lane    = ToUInt(Param("start")) + Tid();
        const auto state   = RandInit(UInt(seed), lane);
        const auto literal = [=](std::uint64_t v) { return Integer(type, v); };
        const auto pack    = [=](Value low, Value high) {
            return wide ? Integer(type, low, high) : Integer(type, low);
        };
        const auto equal = [](Value x, unsigned i) { return (x ^ UInt(i)) < UInt(1); };
        const auto zero = literal(0), one = literal(1);
        const auto top = UINT64_C(1) << (bits - 1);
        const auto low = RandU(state), high = RandU(state);
        auto       initial = pack(low, high);
        if (fixed) {
            /*
             * Include a binary32 rounding midpoint and the nearest integers
             * on each side to exercise sticky bits in 64-bit conversions.
             */
            constexpr auto                      kTie = (UINT64_C(1) << 62) + (UINT64_C(1) << 38);
            const std::array<std::uint64_t, 10> edges{
                0,
                1,
                UINT64_MAX,
                top,
                top - 1,
                UINT32_MAX,
                UINT64_C(1) << 32,
                kTie - 1,
                kTie,
                kTie + 1};
            for (unsigned i = 0; i < edges.size(); ++i) {
                initial = Select(equal(Tid(), i), literal(edges[i]), initial);
            }
        }

        /*
         * Consume the same three random words per step regardless of branch.
         * Fixed cases use the original operand to isolate one overload per column.
         */
        const auto current = Local(initial), previous = Local(~initial);
        ForRange(UInt(kSteps), [&](Value j) {
            const auto random = RandU(state) % UInt(kSteps);
            const auto op     = fixed ? j : random;
            const auto x = fixed ? initial : current.Get(), history = previous.Get();
            const auto a = RandU(state), b = RandU(state);
            const auto raw = pack(a, b);
            auto       y   = raw ^ history;
            y              = Select((a & UInt(4)) < UInt(1), y >> literal(bits - 5), y);
            auto shift     = Integer(type, b & UInt(bits - 1));
            if (fixed) {
                shift = Select(
                    Tid() < UInt(7), Integer(type, (Tid() * UInt(11)) & UInt(bits - 1)), shift);
                shift = Select(equal(Tid(), 2), literal(bits - 1), shift);
                y     = Select(equal(Tid(), 3), literal(3), y);
                y     = Select(equal(Tid(), 4), ~literal(2), y);
            }

            /*
             * Exclude signed overflow and invalid divisors independently of
             * the reference stream. Keep the original x for ordering and shifts.
             */
            const auto apply = [](std::string_view name, auto... args) {
                return Exercised::Apply(name, std::array{args...});
            };
            auto divisor = apply("where", y, y, one);
            auto lhs = x, rhs = y, productL = x, productR = y, magnitude = x, left = x;
            if (group % 2 == 0) {
                divisor   = apply("where", divisor ^ ~zero, divisor, one);
                lhs       = x >> one;
                rhs       = y >> one;
                productL  = x >> literal(bits / 2);
                productR  = y >> literal(bits / 2);
                magnitude = apply("where", x ^ literal(top), x, x ^ one);
                left      = x & (literal(top - 1) >> shift);
            }

            /*
             * Only the selected branch mutates the typed accumulator. Keep
             * population counts as i32 until the explicit result conversion.
             */
            const auto on = [&](unsigned code, auto evaluate) {
                If(equal(op, code), [&] { current.Set(evaluate()); });
            };
            const auto count = [&](Value v) {
                return Integer(type, LowWord(apply("bit_count", v)));
            };
            on(0, [&] { return apply("add", lhs, rhs); });
            on(1, [&] { return apply("sub", lhs, rhs); });
            on(2, [&] { return apply("mul", productL, productR); });
            on(3, [&] { return apply("div", x, divisor); });
            on(4, [&] { return apply("floordiv", x, divisor); });
            on(5, [&] { return apply("mod", x, divisor); });
            on(6, [&] { return apply("pos", x); });
            on(7, [&] { return apply("neg", magnitude); });
            on(8, [&] { return apply("bit_and", x, y); });
            on(9, [&] { return apply("bit_or", x, y); });
            on(10, [&] { return apply("bit_xor", x, y); });
            on(11, [&] { return apply("invert", x); });
            on(12, [&] { return apply("lshift", left, shift); });
            on(13, [&] { return apply("rshift", x, shift); });
            on(14, [&] { return apply("abs", magnitude); });
            on(15, [&] { return apply("min", x, y); });
            on(16, [&] { return apply("max", x, y); });
            on(17, [&] { return apply("clamp", x, y, raw); });
            on(18, [&] { return apply("sign", x); });
            on(19, [&] { return apply("step", x); });
            on(20, [&] { return apply("nonzero", x); });
            on(21, [&] { return count(x); });
            on(22, [&] { return apply("where", x, raw, history); });
            on(23, [&] { return Select(apply("unot", x), one, zero); });
            on(24, [&] { return Select(x <= raw, y, ~history); });
            on(25, [&] { return (x ^ y) & (~raw | history); });
            on(26, [&] { return Min(x ^ raw, Max(history, y)); });
            on(27, [&] { return (productL * productR) ^ (lhs + rhs); });
            on(28, [&] { return (x >> shift) ^ (left << shift); });
            on(29, [&] { return Select(x < y, history ^ x, raw & x); });
            on(30, [&] { return count(x ^ history) ^ raw; });
            on(31, [&] { return Min(Max(x, Min(y, history)), Max(y, history)) ^ raw; });

            /*
             * Store both words before advancing the delay register.
             */
            const auto result = current.Get();
            const auto base   = Tid() * UInt(kSteps * width + kConversions);
            const auto offset = base + j * UInt(width);
            (void)AtomicExchange(out, offset, LowWord(result));
            if (wide) {
                (void)AtomicExchange(out, offset + UInt(1), HighWord(result));
            }
            If((j & UInt(7)) < UInt(1), [&] {
                (void)AtomicExchange(
                    out, base + UInt(kSteps * width) + (j >> UInt(3)), AsUInt(Float(x)));
            });
            previous.Set(x);
        });
    });
}

/**
 * @brief Recover the exact operation number for the first mismatching instruction.
 * @param seed Stream seed.
 * @param lane Global program index.
 * @param step Zero-based position in the chain.
 * @return Selected opcode.
 */
unsigned Opcode(std::uint32_t seed, unsigned lane, unsigned step) noexcept {
    const auto next = [](std::uint32_t state) {
        const auto a = state * 747796405u + 2891336453u;
        const auto b = (a ^ (a >> ((a >> 28) + 4))) * 277803737u;
        return b ^ (b >> 22);
    };
    auto state = next(seed + next(lane));
    for (unsigned i = 0; i < 3 + 3 * step; ++i) {
        state = next(state);
    }
    return state % kSteps;
}
}  // namespace

/**
 * @brief Build all fixed integer programs for code generation and execution.
 * @return One kernel per Warp integer type in fixture order.
 * @throws std::logic_error For a failed graph expansion.
 */
std::vector<Kernel> IntegerProbes() {
    std::vector<Kernel> graphs;
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        graphs.push_back(Program(group, kSeed, true));
    }
    return graphs;
}

/**
 * @brief Compare fixed integer columns, including high words, with Warp CPU.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixtures or differing bits.
 */
void TestInteger(const Computer& computer) {
    std::ifstream input("benchmark/parallix/integer-reference.txt");
    const auto    graphs = IntegerProbes();
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        const auto                 width = kSteps * (group >= 6 ? 2 : 1) + kConversions;
        std::vector<std::uint32_t> expected(kFixed * width);
        for (auto& word : expected) {
            if (!(input >> word)) {
                throw std::runtime_error("Invalid integer reference word");
            }
        }
        std::vector<std::uint32_t> words(expected.size(), UINT32_MAX);
        const std::array           params{static_cast<float>(group * kFixed)};
        const std::array           outputs{std::span<std::uint32_t>(words)};
        computer.Run(graphs[group], Dispatch{kFixed, {}, params, {}, {}, outputs, {}});

        /*
         * The audit consumes contiguous columns grouped by result type.
         */
        for (unsigned col = 0; col < width; ++col) {
            for (unsigned lane = 0; lane < kFixed; ++lane) {
                const auto index = lane * width + col;
                ObserveWord(kLabels[group], words[index]);
                if (words[index] != expected[index]) {
                    std::cerr << kLabels[group] << " column " << col << " lane " << lane
                              << " Warp 0x" << std::hex << expected[index] << " device 0x"
                              << words[index] << std::dec << '\n';
                    throw std::runtime_error("Integer reference mismatch");
                }
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after integer samples");
    }
}

/**
 * @brief Replay all eight types against Warp and then against the verified CPU trace.
 * @param computer Target device.
 * @param input Binary stream positioned at the first result.
 * @param seed Seed for lane-specific random states.
 * @param lanes Total number of programs, divided evenly among eight types.
 * @param steps Number of instructions in each program.
 * @param reference CPU trace retained by the caller across devices.
 * @return Number of unequal 32-bit words.
 * @throws std::runtime_error For an invalid stream, missing CPU trace or dispatch failure.
 */
std::size_t TestIntegerStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference) {
    const auto&    device  = computer.Target();
    const bool     cpu     = device.backend_ == Backend::CPU;
    const unsigned perType = lanes / kTypes.size();
    const auto     total   = perType * kSteps * 10 + lanes * kConversions;
    if (!lanes || lanes > 1000000 || lanes % kTypes.size() || steps != kSteps ||
        (!cpu && reference.size() != total)) {
        throw std::runtime_error("Invalid integer program header or missing CPU trace");
    }
    if (cpu) {
        reference.clear();
        reference.reserve(total);
    }

    /*
     * The same trace is read for every backend. Reject changes even if the
     * new expected value happens to match the current device.
     */
    std::size_t differences = 0, offset = 0;
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        const auto                 kernel = Program(group, seed, false);
        const unsigned             width  = group >= 6 ? 2 : 1;
        const auto                 stride = width * kSteps + kConversions;
        std::vector<std::uint32_t> words(stride * kBatch);
        for (unsigned first = 0; first < perType; first += kBatch) {
            const auto                 count = std::min(perType - first, kBatch);
            const auto                 start = group * perType + first;
            std::vector<std::uint32_t> expected(count * stride);
            if (!input.read(
                    reinterpret_cast<char*>(expected.data()),
                    expected.size() * sizeof(std::uint32_t))) {
                throw std::runtime_error("Truncated integer trace");
            }
            if (!cpu && !std::equal(expected.begin(), expected.end(), reference.begin() + offset)) {
                throw std::runtime_error("Integer reference changed after CPU verification");
            }
            std::ranges::fill(words, UINT32_MAX);
            const std::array params{static_cast<float>(start)};
            const std::array outputs{std::span<std::uint32_t>(words)};
            computer.Run(kernel, Dispatch{count, {}, params, {}, {}, outputs, {}});
            for (unsigned i = 0; i < expected.size(); ++i) {
                const auto target = cpu ? expected[i] : reference[offset + i];
                if (words[i] != target && ++differences <= 8) {
                    const auto lane = start + i / stride, column = i % stride;
                    const bool conversion = column >= kSteps * width;
                    const auto step = conversion ? 8 * (column - kSteps * width) : column / width;
                    std::cerr << Name(device.backend_) << " seed " << seed << ' ' << kLabels[group]
                              << " program " << lane << " step " << step << " op "
                              << Opcode(seed, lane, step)
                              << (conversion ? " conversion " : " word ")
                              << (conversion ? 0 : column % width) << (cpu ? " Warp 0x" : " CPU 0x")
                              << std::hex << target << " actual 0x" << words[i] << std::dec << '\n';
                }
            }
            if (cpu) {
                reference.insert(reference.end(), words.begin(), words.begin() + expected.size());
            }
            offset += expected.size();
        }
    }
    if (offset != total || input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after integer trace");
    }
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << total << ',' << differences << ",integer\n";
    return differences;
}

}  // namespace XOS::Parallix
