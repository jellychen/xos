/**
 * @file atomic.cc
 * @brief Check typed atomic return values, address resolution and storage against Warp CPU.
 */

#include "atomic.h"

#include "comparison.h"

#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/random.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Warp registration order for rank-one coordinates.
 */
constexpr std::array kIndices{
    IntegerType::I16,
    IntegerType::I32,
    IntegerType::I64,
    IntegerType::I8,
    IntegerType::U16,
    IntegerType::U32,
    IntegerType::U64,
    IntegerType::U8};

/**
 * @brief Names in the fixed fixture, followed by the mixed-shape cases.
 */
constexpr std::array kLabels{
    "atomic.int16",
    "atomic.int32",
    "atomic.int64",
    "atomic.int8",
    "atomic.uint16",
    "atomic.uint32",
    "atomic.uint64",
    "atomic.uint8",
    "atomic.rank2",
    "atomic.rank3",
    "atomic.rank4",
    "atomic.float"};

/**
 * @brief Order of independent operations in the fixed probes.
 */
constexpr std::array kNames{
    "atomic_add",
    "atomic_sub",
    "atomic_min",
    "atomic_max",
    "atomic_and",
    "atomic_or",
    "atomic_xor",
    "atomic_exch",
    "atomic_cas"};

/**
 * @brief One row per thread, with a partial last workgroup.
 */
constexpr unsigned kFixed = 37;

/**
 * @brief Two results per operation for three storage classes.
 */
constexpr unsigned kWidth = kNames.size() * 6;

/**
 * @brief Number of dynamic updates per random program.
 */
constexpr unsigned kSteps = 32;

/**
 * @brief Reuse one device pipeline for all batches within a type.
 */
constexpr unsigned kBatch = 8192;

/**
 * @brief Build one checked update sequence over three distinct storage classes.
 * @param group Rank-one index specialization or higher-rank fixture number.
 * @param options Per-graph optimization policy.
 * @return A graph writing the original value and the post-update word for every call.
 * @throws std::logic_error For a failed expansion.
 */
Kernel Probe(unsigned group, KernelOptions options = {}) {
    const int  rank  = group < kIndices.size() ? 1 : static_cast<int>(group) - 6;
    const auto type  = rank == 1 ? ScalarType::U32 : ScalarType::I32;
    const auto index = rank == 1 ? kIndices[group] : IntegerType::I32;
    return Kernel(
        [=] {
            /*
             * The second array is addressed through a reversed row map.
             * The third one has only three rows, private to each invocation.
             */
            ArrayShape shape(rank, 2);
            shape[0]          = kFixed;
            const auto a      = AtomicBuffer("a", shape, type);
            const auto b      = IndexedAtomic(AtomicBuffer("b", shape, type), Table("rows"));
            const auto output = AtomicBuffer("output", kFixed * kWidth);
            shape[0]          = 3;
            const auto c      = Zeros(shape, type);
            const auto lane = Tid(), rem = lane % UInt(3);
            const auto coordinate = [&](Value x, unsigned extent) {
                if (group < 4 || rank > 1) {
                    x = Select(rem < UInt(1), x, x - UInt(extent));
                }
                if (index == IntegerType::I64 || index == IntegerType::U64) {
                    return Integer(
                        index, x, Select(x < UInt(0x80000000u), UInt(0), UInt(UINT32_MAX)));
                }
                return Integer(index, x);
            };

            /*
             * Keep the complete tuple in the named call, including negative
             * coordinates on both the mapped and ordinary axes.
             */
            std::vector<Value> indices{coordinate(lane, kFixed)};
            if (rank >= 2) {
                indices.push_back(coordinate(lane & UInt(1), 2));
            }
            if (rank >= 3) {
                indices.push_back(Integer(index, (lane >> UInt(1)) & UInt(1)));
            }
            if (rank >= 4) {
                indices.push_back(coordinate((lane >> UInt(2)) & UInt(1), 2));
            }
            const auto row = indices.front(), local = coordinate(rem, 3);
            const auto match = Cast((lane + UInt(11)) * UInt(0u - 10u) + (lane & UInt(1)), type);
            const std::array arrays{a, b, c};
            for (unsigned op = 0; op < kNames.size(); ++op) {
                const auto factor = (op & 1) ? 0u - (op + 3) : op + 3;
                const auto value  = Cast((lane + UInt(11)) * UInt(factor), type);
                for (unsigned storage = 0; storage < arrays.size(); ++storage) {
                    const auto target = arrays[storage];
                    indices.front()   = storage == 2 ? local : row;
                    std::vector<Value> args{target};
                    args.insert(args.end(), indices.begin(), indices.end());
                    if (op == 8) {
                        args.push_back(match);
                    }
                    args.push_back(value);
                    const auto before = Exercised::Apply(kNames[op], args);
                    const auto after  = AtomicLoad(target, indices);
                    const auto offset = lane * UInt(kWidth) + UInt(op * 6 + storage * 2);
                    (void)AtomicExchange(output, offset, LowWord(before));
                    (void)AtomicExchange(output, offset + UInt(1), LowWord(after));
                }
            }
        },
        options);
}

/**
 * @brief Check floating-point CAS on signed zero and matching or distinct NaN payloads.
 * @param options Per-graph optimization policy.
 * @return A graph also covering min, max, exchange, add and subtract.
 * @throws std::logic_error For a failed expansion.
 */
Kernel FloatingProbe(KernelOptions options = {}) {
    return Kernel(
        [] {
            const auto a = AtomicBuffer("a", kFixed, ScalarType::F32), b = Table("other");
            const auto output = AtomicBuffer("output", kFixed * 18);
            const auto lane = Tid(), original = AtomicLoad(a, lane),
                       other  = AsFloat(ReadWord(b, lane));
            unsigned   column = 0;
            const auto check  = [&](Value before) {
                const auto offset = lane * UInt(18) + UInt(column);
                (void)AtomicExchange(output, offset, AsUInt(before));
                (void)AtomicExchange(output, offset + UInt(1), AsUInt(AtomicLoad(a, lane)));
                column += 2;
            };
            check(AtomicCas(a, lane, other, Constant(3.25f)));
            check(AtomicExchange(a, lane, original));
            check(AtomicMin(a, lane, other));
            check(AtomicExchange(a, lane, original));
            check(AtomicMax(a, lane, other));
            check(AtomicExchange(a, lane, original));
            check(AtomicCas(a, lane, original, Constant(0.0625f)));
            check(AtomicAdd(a, lane, Float(lane) * -0.125f));
            check(AtomicSub(a, lane, Float(lane) * -0.25f));
        },
        options);
}

/**
 * @brief Build all nine atomic operations without using any node callbacks.
 * @param group Coordinate representation or higher-rank fixture ordinal.
 * @return A replayable instruction list with physical, indexed and private destinations.
 */
IR::Builder IntegerInstructions(unsigned group) {
    constexpr std::array formats{
        ScalarType::I16,
        ScalarType::I32,
        ScalarType::I64,
        ScalarType::I8,
        ScalarType::U16,
        ScalarType::U32,
        ScalarType::U64,
        ScalarType::U8};
    const auto rank  = group < 8 ? 1u : group - 6;
    const auto type  = rank == 1 ? ScalarType::U32 : ScalarType::I32;
    const auto index = rank == 1 ? formats[group] : ScalarType::I32;
    ArrayShape shape(rank, 2);
    shape[0] = kFixed;
    IR::Builder g;
    const auto  a      = g.AtomicBuffer("a", shape, type);
    const auto  cells  = g.AtomicBuffer("b", shape, type);
    const auto  b      = g.IndexedAtomic(cells, g.Add({Op::TABLE, {}, "rows"}));
    const auto  output = g.AtomicBuffer("output", kFixed * kWidth);
    shape[0]           = 3;
    const auto c       = g.Zeros(shape, type);
    const auto t       = g.Add({Op::TID});
    const auto binary  = [&](Op op, IR::Id x, IR::Id y) {
        return g.Add({
            op, {x, y}
        });
    };
    const auto rem        = binary(Op::REM, t, g.UInt(3));
    const auto even       = binary(Op::LT, rem, g.UInt(1));
    const auto first      = binary(Op::BIT_AND, t, g.UInt(1));
    const auto coordinate = [&](IR::Id x, unsigned extent) {
        if (group < 4 || rank > 1) {
            const auto negative = binary(Op::SUB, x, g.UInt(extent));
            x                   = g.Add({
                Op::SELECT, {even, x, negative}
            });
        }
        if (index == ScalarType::I64 || index == ScalarType::U64) {
            const auto positive = binary(Op::LT, x, g.UInt(0x80000000u));
            const auto high     = g.Add({
                Op::SELECT, {positive, g.UInt(0), g.UInt(UINT32_MAX)}
            });
            return g.FromWords(index, x, high);
        }
        return g.FromWords(index, x);
    };
    std::vector<IR::Id> coords{coordinate(t, kFixed)};
    if (rank >= 2) {
        coords.push_back(coordinate(first, 2));
    }
    if (rank >= 3) {
        const auto bit = binary(Op::BIT_AND, binary(Op::SHR, t, g.UInt(1)), g.UInt(1));
        coords.push_back(g.FromWords(index, bit));
    }
    if (rank == 4) {
        const auto bit = binary(Op::BIT_AND, binary(Op::SHR, t, g.UInt(2)), g.UInt(1));
        coords.push_back(coordinate(bit, 2));
    }
    const auto local = coordinate(rem, 3);
    const auto base  = binary(Op::ADD, t, g.UInt(11));
    const auto match =
        g.FromWords(type, binary(Op::ADD, binary(Op::MUL, base, g.UInt(0u - 10u)), first));
    const std::array arrays{a, b, c};
    for (unsigned op = 0; op < kNames.size(); ++op) {
        const auto factor = (op & 1) ? 0u - (op + 3) : op + 3;
        const auto value  = g.FromWords(type, binary(Op::MUL, base, g.UInt(factor)));
        for (unsigned storage = 0; storage < arrays.size(); ++storage) {
            std::vector<IR::Id> address{arrays[storage]};
            address.insert(address.end(), coords.begin(), coords.end());
            if (storage == 2) {
                address[1] = local;
            }
            auto args = address;
            if (op == 8) {
                args.push_back(match);
            }
            args.push_back(value);
            const auto before = g.Call(kNames[op], std::move(args));
            const auto after  = g.Add({Op::ATOMIC_LOAD, std::move(address)});
            const auto offset =
                binary(Op::ADD, binary(Op::MUL, t, g.UInt(kWidth)), g.UInt(op * 6 + storage * 2));
            g.Call("atomic_exch", {output, offset, g.Word(type, before)});
            g.Call(
                "atomic_exch", {output, binary(Op::ADD, offset, g.UInt(1)), g.Word(type, after)});
        }
    }
    return g;
}

/**
 * @brief Reproduce the bit-sensitive floating fixture through the explicit frontend.
 * @return Single instruction list for both optimizer policies.
 */
IR::Builder FloatInstructions() {
    IR::Builder g;
    const auto  cells    = g.AtomicBuffer("a", {kFixed}, ScalarType::F32);
    const auto  table    = g.Add({Op::TABLE, {}, "other"});
    const auto  output   = g.AtomicBuffer("output", kFixed * 18);
    const auto  lane     = g.Add({Op::TID});
    const auto  original = g.Add({
        Op::ATOMIC_LOAD, {cells, lane}
    });
    const auto  other    = g.FromWords(
        ScalarType::F32,
        g.Add({
            Op::READ_WORD, {table, lane}
    }));
    unsigned   column = 0;
    const auto check  = [&](IR::Id before) {
        const auto row    = g.Add({
            Op::MUL, {lane, g.UInt(18)}
        });
        const auto offset = g.Add({
            Op::ADD, {row, g.UInt(column)}
        });
        const auto next   = g.Add({
            Op::ADD, {offset, g.UInt(1)}
        });
        g.Call("atomic_exch", {output, offset, g.Word(ScalarType::F32, before)});
        const auto after = g.Add({
            Op::ATOMIC_LOAD, {cells, lane}
        });
        g.Call("atomic_exch", {output, next, g.Word(ScalarType::F32, after)});
        column += 2;
    };
    check(g.Call("atomic_cas", {cells, lane, other, g.Float(3.25f)}));
    check(g.Call("atomic_exch", {cells, lane, original}));
    check(g.Call("atomic_min", {cells, lane, other}));
    check(g.Call("atomic_exch", {cells, lane, original}));
    check(g.Call("atomic_max", {cells, lane, other}));
    check(g.Call("atomic_exch", {cells, lane, original}));
    check(g.Call("atomic_cas", {cells, lane, original, g.Float(0.0625f)}));
    const auto t = g.Add({Op::CAST, {lane}});
    check(g.Call(
        "atomic_add",
        {
            cells, lane, g.Add({Op::MUL, {t, g.Float(-0.125f)}}
              )
    }));
    check(g.Call(
        "atomic_sub",
        {
            cells, lane, g.Add({Op::MUL, {t, g.Float(-0.25f)}}
              )
    }));
    return g;
}

/**
 * @brief Reject wraparound and invalid indirection even when the low bits name valid words.
 * @return A graph with one legal write and several deliberate misses.
 * @throws std::logic_error For a failed expansion.
 */
Kernel BoundsProbe() {
    return Kernel([] {
        const auto words  = AtomicBuffer("words", 6);
        const auto matrix = Array(words, {2, 3}, ScalarType::U32);
        const auto mapped =
            IndexedAtomic(IndexedAtomic(matrix, Table("rows")), Table("columns"), 1);
        const auto offset = Array(words, {2}, ScalarType::U32, UInt(UINT32_MAX));
        const auto zero = UInt(0), one = UInt(1);
        auto       misses = AtomicAdd(matrix, {zero, UInt(3)}, one);
        misses            = misses | AtomicAdd(mapped, {one, zero}, one);
        misses            = misses | AtomicLoad(mapped, {zero, UInt(2)});
        misses            = misses | AtomicAdd(Array(words, {1}, ScalarType::U32), one, one);
        misses            = misses | AtomicAdd(mapped, {zero, UInt(2)}, one);
        misses            = misses | AtomicAdd(words, Integer(IntegerType::I8, -7), one);
        misses = misses | AtomicAdd(words, Integer(IntegerType::I64, UINT64_C(0x100000000)), one);
        misses = misses | AtomicAdd(words, Integer(IntegerType::U64, UINT64_C(0x100000001)), one);
        misses =
            misses | AtomicAdd(words, Integer(IntegerType::I64, UINT64_C(0xffffffff00000000)), one);
        misses = misses | AtomicAdd(offset, one, one);
        (void)AtomicAdd(mapped, {zero, one}, misses + UInt(20));
    });
}

/**
 * @brief Stress CAS retries while keeping every possible accumulation order exact.
 * @return A shared float counter and two signed extrema with order-independent results.
 * @throws std::logic_error For a failed expansion.
 */
Kernel ContentionProbe() {
    return Kernel([] {
        const auto sum    = AtomicBuffer("sum", 1, ScalarType::F32);
        const auto limits = AtomicBuffer("limits", 2, ScalarType::I32);
        const auto i      = Tid();
        const auto x      = Integer(IntegerType::I32, i - UInt(2048));
        (void)AtomicAdd(sum, UInt(0), Constant(0.25f));
        (void)AtomicMin(limits, UInt(0), x);
        (void)AtomicMax(limits, UInt(1), x);
    });
}

/**
 * @brief Build dependent, deterministic random updates without prescribing a thread order.
 * @param type Scalar type of both cells owned by a lane.
 * @param seed Reproducible seed.
 * @return One device program with old and new bits after each operation.
 * @throws std::logic_error For a failed expansion.
 */
Kernel Program(ScalarType type, std::uint32_t seed) {
    return Kernel([=] {
        const auto cells  = AtomicBuffer("cells", 2 * kBatch, type);
        const auto output = AtomicBuffer("result", kBatch * kSteps * 2);
        const auto lane = Tid(), state = RandInit(UInt(seed), ToUInt(Param("start")) + lane);
        const auto last     = Local(RandU(state));
        const bool floating = type == ScalarType::F32;
        ForRange(UInt(kSteps), [&](Value step) {
            /*
             * The last returned word affects both the next operand and
             * which cell is updated. All operations use three random draws.
             */
            const auto code = RandU(state) % UInt(floating ? 6 : 9);
            const auto a = RandU(state), b = RandU(state), bits = last.Get();
            const auto index = lane * UInt(2) + ((b ^ bits) & UInt(1));
            const auto raw   = a ^ bits;
            Value      value = raw;
            if (type != ScalarType::U32) {
                value = Integer(IntegerType::I32, (raw & UInt(65535)) - UInt(32768));
                if (floating) {
                    const auto x = Float(value);
                    value        = Select((b & UInt(2)) < UInt(1), x, x * 0x1p-20f);
                }
            }

            /*
             * Side effects are guarded by structural branches. The CAS
             * comparison can be either a fresh read or the new operand.
             */
            constexpr std::array kUpdates{
                AtomicOp::ADD,
                AtomicOp::SUB,
                AtomicOp::MIN,
                AtomicOp::MAX,
                AtomicOp::EXCHANGE,
                AtomicOp::CAS,
                AtomicOp::AND,
                AtomicOp::OR,
                AtomicOp::XOR};
            for (unsigned op = 0; op < (floating ? 6u : 9u); ++op) {
                If((code ^ UInt(op)) < UInt(1), [&] {
                    std::optional<Value> expected;
                    if (kUpdates[op] == AtomicOp::CAS) {
                        expected = Select((b & UInt(4)) < UInt(1), AtomicLoad(cells, index), value);
                    }
                    const auto old =
                        AtomicUpdate(kUpdates[op], cells, std::array{index}, value, expected);
                    last.Set(Cast(old, ScalarType::U32));
                });
            }
            const auto offset = (lane * UInt(kSteps) + step) * UInt(2);
            (void)AtomicExchange(output, offset, last.Get());
            (void)AtomicExchange(
                output, offset + UInt(1), Cast(AtomicLoad(cells, index), ScalarType::U32));
        });
    });
}

/**
 * @brief Run each physical layout against the same original Warp snapshots.
 * @param computer Active device.
 * @param graphs Kernels in fixture order.
 * @param observe Publish the canonical smoke stream only once.
 */
void CompareFixtures(const Computer& computer, std::span<const Kernel> graphs, bool observe) {
    std::ifstream input("benchmark/parallix/atomic-reference.txt");
    for (unsigned group = 0; group < kLabels.size(); ++group) {
        const bool                 floating = group + 1 == kLabels.size();
        const unsigned             extent   = floating ? 0 : 1u << (group < 8 ? 0 : group - 7);
        const unsigned             width    = floating ? 18 : kWidth + 2 * extent;
        const auto                 size     = kFixed * (floating ? 1 : extent);
        std::vector<std::uint32_t> a(size), b(size), table(kFixed), expected(kFixed * width);
        std::iota(a.begin(), a.end(), 100u);
        std::iota(b.begin(), b.end(), 200u);
        std::iota(table.rbegin(), table.rend(), 0u);
        for (unsigned lane = 0; lane < kFixed; ++lane) {
            if (floating) {
                input >> a[lane] >> table[lane];
            }
            for (unsigned column = 0; column < width; ++column) {
                if (!(input >> expected[lane * width + column])) {
                    throw std::runtime_error("Invalid atomic reference");
                }
            }
        }

        /*
         * Read the physical arrays back only after all logical writes.
         * This detects wrong addresses even when the returned bits agree.
         */
        std::vector<std::uint32_t>            words(kFixed * (floating ? 18 : kWidth), UINT32_MAX);
        const std::array                      tables{std::span<const std::uint32_t>(table)};
        std::vector<std::span<std::uint32_t>> outputs{a};
        if (!floating) {
            outputs.emplace_back(b);
        }
        outputs.emplace_back(words);
        computer.Run(graphs[group], Dispatch{kFixed, {}, {}, {}, tables, outputs, {}});
        for (unsigned column = 0; column < width; ++column) {
            for (unsigned lane = 0; lane < kFixed; ++lane) {
                const auto target = expected[lane * width + column];
                const auto actual = floating          ? words[lane * 18 + column]
                                    : column < kWidth ? words[lane * kWidth + column]
                                    : column < kWidth + extent
                                        ? a[lane * extent + column - kWidth]
                                        : b[lane * extent + column - kWidth - extent];
                if (observe) {
                    ObserveWord(kLabels[group], actual);
                }
                if (actual != target) {
                    std::cerr << kLabels[group] << " column " << column << " lane " << lane
                              << " Warp 0x" << std::hex << target << " device 0x" << actual
                              << std::dec << '\n';
                    throw std::runtime_error("Atomic reference mismatch");
                }
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after atomic samples");
    }
}

}  // namespace

/**
 * @brief Validate both graph frontends with and without the common optimizer.
 * @param computer Selected compute adapter.
 * @throws std::runtime_error For malformed reference data or a changed word.
 */
void TestAtomicIR(const Computer& computer) {
    static const auto variants = [] {
        std::array<std::vector<Kernel>, 4> sets;
        for (unsigned i = 0; i < kLabels.size(); ++i) {
            const bool floating = i + 1 == kLabels.size();
            const auto graph    = floating ? FloatInstructions() : IntegerInstructions(i);
            for (unsigned pass = 0; pass < 2; ++pass) {
                const KernelOptions options{.optimize_ = pass == 0};
                sets[2 * pass].push_back(floating ? FloatingProbe(options) : Probe(i, options));
                sets[2 * pass + 1].push_back(graph.Compile(options));
            }
        }
        return sets;
    }();
    for (const auto& kernels : variants) {
        CompareFixtures(computer, kernels, false);
    }
}

/**
 * @brief Build the complete structural test set for offline and device runs.
 * @return One graph per layout plus boundary and contention probes.
 * @throws std::logic_error For a failed expansion.
 */
std::vector<Kernel> AtomicProbes() {
    std::vector<Kernel> graphs;
    for (unsigned group = 0; group + 1 < kLabels.size(); ++group) {
        graphs.push_back(Probe(group));
    }
    graphs.push_back(FloatingProbe());
    graphs.push_back(BoundsProbe());
    graphs.push_back(ContentionProbe());
    return graphs;
}

/**
 * @brief Compare snapshots and physical words with independent Warp launches.
 * @param computer Selected adapter.
 * @throws std::runtime_error For malformed data, wrong results or lost updates.
 */
void TestAtomic(const Computer& computer) {
    const auto graphs = AtomicProbes();
    CompareFixtures(computer, graphs, true);
    /*
     * Invalid accesses have no defined Warp result. Check the Parallix
     * no-write contract separately and keep it out of the Warp manifest.
     */
    std::vector<std::uint32_t> words{1, 2, 3, 4, 5, 6};
    const std::array           rows{1u, UINT32_MAX}, columns{0u, 2u};
    const std::array           tables{
        std::span<const std::uint32_t>(rows), std::span<const std::uint32_t>(columns)};
    const std::array outputs{std::span<std::uint32_t>(words)};
    computer.Run(graphs[kLabels.size()], Dispatch{1, {}, {}, {}, tables, outputs, {}});
    if (words != std::vector<std::uint32_t>{1, 2, 3, 4, 5, 26}) {
        throw std::runtime_error("Atomic out-of-range access reached a real destination");
    }
    std::array<std::uint32_t, 1> sum{};
    std::array<std::uint32_t, 2> limits{};
    const std::array shared{std::span<std::uint32_t>(sum), std::span<std::uint32_t>(limits)};
    computer.Run(graphs.back(), Dispatch{4097, {}, {}, {}, {}, shared, {}});
    if (sum[0] != std::bit_cast<std::uint32_t>(1024.25f) || limits[0] != 0u - 2048 ||
        limits[1] != 2048) {
        throw std::runtime_error("Lost atomic update under contention");
    }
}

/**
 * @brief Verify every random atomic operation on CPU before checking any other adapter.
 * @param computer Selected adapter.
 * @param input Binary stream positioned at the first observation.
 * @param seed Stream seed.
 * @param lanes Total number of independent programs.
 * @param steps Number of updates per program.
 * @param reference CPU results retained across all devices.
 * @return Number of mismatched words.
 * @throws std::runtime_error For invalid inputs, a changed reference or a dispatch failure.
 */
std::size_t TestAtomicStress(
    const Computer&             computer,
    std::istream&               input,
    std::uint32_t               seed,
    std::uint32_t               lanes,
    std::uint32_t               steps,
    std::vector<std::uint32_t>& reference) {
    constexpr unsigned   kStride = kSteps * 2;
    constexpr std::array kTypes{ScalarType::U32, ScalarType::I32, ScalarType::F32};
    constexpr std::array kTags{"uint32", "int32", "float32"};
    const auto&          device = computer.Target();
    const bool           cpu    = device.backend_ == Backend::CPU;
    const auto           total  = lanes * kStride;
    if (!lanes || lanes > 1000000 || lanes % 4 || steps != kSteps ||
        (!cpu && reference.size() != total)) {
        throw std::runtime_error("Invalid atomic program header or missing CPU trace");
    }
    if (cpu) {
        reference.clear();
        reference.reserve(total);
    }

    /*
     * The last group has twice as many lanes to exercise both rounded
     * arithmetic and successful versus failed floating comparisons.
     */
    std::size_t                differences = 0;
    std::vector<std::uint32_t> cells(2 * kBatch), words(kStride * kBatch), expected(words.size());
    const std::array outputs{std::span<std::uint32_t>(cells), std::span<std::uint32_t>(words)};
    for (unsigned group = 0; group < kTypes.size(); ++group) {
        const auto kernel = Program(kTypes[group], seed);
        const auto limit  = group == 2 ? lanes : (group + 1) * (lanes / 4);
        for (unsigned start = group * (lanes / 4); start < limit; start += kBatch) {
            const auto count = std::min(limit - start, kBatch), size = count * kStride;
            const auto offset = start * kStride;
            if (!input.read(
                    reinterpret_cast<char*>(expected.data()), size * sizeof(std::uint32_t))) {
                throw std::runtime_error("Truncated atomic trace");
            }
            if (!cpu &&
                !std::equal(
                    expected.begin(), expected.begin() + size, reference.begin() + offset)) {
                throw std::runtime_error("Atomic reference changed after CPU verification");
            }
            std::ranges::fill(cells, 0u);
            std::ranges::fill(words, UINT32_MAX);
            const std::array params{static_cast<float>(start)};
            computer.Run(kernel, Dispatch{count, {}, params, {}, {}, outputs, {}});
            for (unsigned i = 0; i < size; ++i) {
                const auto target = cpu ? expected[i] : reference[offset + i];
                if (words[i] != target && ++differences <= 8) {
                    std::cerr << Name(device.backend_) << " seed " << seed << " atomic."
                              << kTags[group] << " program " << start + i / kStride << " step "
                              << i % kStride / 2 << (i % 2 ? " after " : " before ")
                              << (cpu ? "Warp 0x" : "CPU 0x") << std::hex << target << " actual 0x"
                              << words[i] << std::dec << '\n';
                }
            }
            if (cpu) {
                reference.insert(reference.end(), words.begin(), words.begin() + size);
            }
        }
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after atomic trace");
    }
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << total << ',' << differences << ",atomic\n";
    return differences;
}

}  // namespace XOS::Parallix
