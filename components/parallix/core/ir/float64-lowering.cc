/**
 * @file float64-lowering.cc
 * @brief Share the device arithmetic inside long runs of packed floating-point operations.
 */

#include "float64-lowering.h"

#include "float64-arithmetic.h"
#include "../nodes/integer-access.h"
#include "recording.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Supported operations before final device expansion.
 */
constexpr std::array kOpcodes{Op::ADD, Op::SUB, Op::MUL, Op::DIV, Op::REM, Op::SQRT, Op::FMA};

/**
 * @brief Apply one operation to raw unsigned pairs without introducing more deferred calls.
 * @param op Arithmetic opcode.
 * @param a First operand.
 * @param b Second operand, ignored for a square root.
 * @param c Third operand of a fused multiply-add.
 * @return Exact binary64 encoding.
 * @throws std::logic_error For an invalid operation.
 */
Value Compute(Op op, Value a, Value b, Value c) {
    if (op == Op::FMA) {
        return Binary64Fma(a, b, c);
    }
    return op == Op::SQRT ? Binary64Root(a) : Binary64Arithmetic(op, a, b);
}

/**
 * @brief Expand a short run directly without allocating private storage.
 * @param nodes Source instructions.
 * @param calls Call indices followed by two consecutive word projections each.
 * @param remap Destination handles indexed by source instruction.
 * @throws std::logic_error For invalid arithmetic or scope.
 */
void Inline(
    std::span<const Node>        nodes,
    std::span<const std::size_t> calls,
    std::span<Value>             remap) {
    for (auto pc : calls) {
        const auto& node    = nodes[pc];
        const auto  operand = [&](unsigned offset) {
            return offset < node.inputs_.size() ? Integer(
                                                      IntegerType::U64,
                                                      remap[node.inputs_[offset]],
                                                      remap[node.inputs_[offset + 1]])
                                                 : Value{};
        };
        const auto bits = Compute(static_cast<Op>(node.data_), operand(0), operand(2), operand(4));
        remap[pc + 1]   = LowWord(bits);
        remap[pc + 2]   = HighWord(bits);
    }
}

}  // namespace

/**
 * @brief Lower a group of pure operations belonging to one lexical region.
 * @param nodes Original typed graph.
 * @param calls Arithmetic calls in execution order.
 * @param remap New graph values keyed by original instruction index.
 * @param last Final consumer of each word in the original program.
 * @param base First private word after all user allocations.
 * @throws std::logic_error For malformed operations or unsupported storage requirements.
 */
void LowerBinary64(
    std::span<const Node>        nodes,
    std::span<const std::size_t> calls,
    std::span<Value>             remap,
    std::span<const std::size_t> last,
    std::size_t                  base) {
    /*
     * Each instruction needs at most three external pairs and one result.
     * Nine bits per index permit 128 worst-case instructions per batch.
     */
    if (calls.empty()) {
        return;
    }
    std::array<bool, kOpcodes.size()> used{};
    for (auto pc : calls) {
        const auto it = std::ranges::find(kOpcodes, static_cast<Op>(nodes[pc].data_));
        if (it == kOpcodes.end()) {
            throw std::logic_error("Invalid packed floating-point opcode");
        }
        used[it - kOpcodes.begin()] = true;
    }
    const auto kinds = static_cast<std::size_t>(std::ranges::count(used, true));
    if (calls.size() <= 2 * kinds) {
        Inline(nodes, calls, remap);
        return;
    }
    auto&      graph = Recording::Current();
    const auto count = static_cast<unsigned>(calls.size());
    using Pair       = std::pair<std::size_t, std::size_t>;
    std::vector<Pair>          sources;
    std::vector<std::uint32_t> instructions;
    for (auto pc : calls) {
        const auto& node = nodes[pc];
        const auto  slot = [&](unsigned offset) {
            const auto lo = node.inputs_[offset], hi = node.inputs_[offset + 1];
            if (!remap[lo].recording_) {
                const auto it = std::ranges::lower_bound(calls, lo - 1);
                if (it == calls.end() || *it + 1 != lo || lo + 1 != hi || *it >= pc) {
                    throw std::logic_error("Invalid binary64 dependency");
                }
                return static_cast<unsigned>(it - calls.begin());
            }
            const Pair pair{lo, hi};
            const auto found = std::ranges::find(sources, pair);
            const auto index = static_cast<unsigned>(found - sources.begin());
            if (found == sources.end()) {
                sources.push_back(pair);
            }
            return count + index;
        };
        const auto a = slot(0);
        const auto b = node.inputs_.size() >= 4 ? slot(2) : a;
        const auto c = node.inputs_.size() >= 6 ? slot(4) : a;
        const auto tag =
            std::ranges::find(kOpcodes, static_cast<Op>(node.data_)) - kOpcodes.begin();
        instructions.push_back(a | (b << 9) | (c << 18) | (static_cast<unsigned>(tag) << 27));
    }

    /*
     * Materialize incoming snapshots and the compact address schedule in
     * thread-private memory, reusing the same range across disjoint runs.
     */
    const auto words = count + 2 * (count + sources.size());
    if (count + sources.size() > 512 || base > UINT32_MAX - words) {
        throw std::logic_error("Binary64 batch exceeds private addressing");
    }
    if (const auto end = graph.Program().ScratchWords(); end < base + words) {
        (void)graph.ReservePrivate(static_cast<std::uint32_t>(base + words - end));
    }
    const auto spill = [&](std::size_t offset, Value index, Value value) {
        graph.Append(Op::SPILL, "void", std::array{index, value}, base + offset);
    };
    const auto read = [&](std::size_t offset, Value index) {
        return graph.Append(Op::RELOAD, "u32", std::array{index}, base + offset);
    };
    const auto write = [&](Value slot, Value lo, Value hi) {
        const auto address = slot << UInt(1);
        spill(count, address, lo);
        spill(count + 1, address, hi);
    };
    for (unsigned i = 0; i < count; ++i) {
        spill(0, UInt(i), UInt(instructions[i]));
    }
    for (unsigned i = 0; i < sources.size(); ++i) {
        const auto [lo, hi] = sources[i];
        write(UInt(count + i), remap[lo], remap[hi]);
    }
    ForRange(UInt(count), [&](Value step) {
        const auto code = read(0, step);
        const auto load = [&](unsigned shift) {
            const auto address = ((code >> UInt(shift)) & UInt(511)) << UInt(1);
            return Integer(IntegerType::U64, read(count, address), read(count + 1, address));
        };
        const auto a = load(0), b = load(9);
        const auto c = used.back() ? load(18) : Value{};
        for (unsigned i = 0; i < used.size(); ++i) {
            if (!used[i]) {
                continue;
            }
            const auto emit = [&] {
                const auto value = Compute(kOpcodes[i], a, b, c);
                write(step, LowWord(value), HighWord(value));
            };
            if (kinds == 1) {
                emit();
            } else {
                If(((code >> UInt(27)) ^ UInt(i)) < UInt(1), emit);
            }
        }
    });

    /*
     * Recreate SSA only for words that escape the last instruction of this
     * group. Internal products and partial sums remain in private storage.
     */
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            const auto id = calls[i] + 1 + j;
            if (last[id] > calls.back() + 2) {
                remap[id] = read(count, UInt(2 * i + j));
            }
        }
    }
}

}  // namespace XOS::Parallix::Detail
