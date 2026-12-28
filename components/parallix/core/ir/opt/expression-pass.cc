/**
 * @file expression-pass.cc
 * @brief Share exact scalar expressions within a lexical block after differentiation.
 */

#include "expression-pass.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Restrict sharing to immutable scalar results with no side effects.
 * @param op Frozen instruction kind.
 * @return False for bindings, memory observations, control flow and collective operations.
 */
bool IsExpression(Op op) noexcept {
    switch (op) {
    case Op::TID:
    case Op::COUNT:
    case Op::UINT:
    case Op::LITERAL:
    case Op::AS_FLOAT:
    case Op::AS_UINT:
    case Op::TO_UINT:
    case Op::CAST:
    case Op::BIT_AND:
    case Op::BIT_OR:
    case Op::BIT_XOR:
    case Op::SHL:
    case Op::SHR:
    case Op::LT:
    case Op::LE:
    case Op::SELECT:
    case Op::ADD:
    case Op::SUB:
    case Op::MUL:
    case Op::DIV:
    case Op::REM:
    case Op::FMA:
    case Op::NEG:
    case Op::ABS:
    case Op::SQRT:
    case Op::MIN:
    case Op::MAX:
    case Op::TRUNC:
    case Op::FLOOR:
    case Op::CEIL:
    case Op::SIN:
    case Op::COS:
    case Op::TAN:
    case Op::ASIN:
    case Op::ACOS:
    case Op::ATAN:
    case Op::ATAN2:
    case Op::SINH:
    case Op::COSH:
    case Op::TANH:
    case Op::CBRT:
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV:
    case Op::EXP:
    case Op::POW:
    case Op::LOG:
    case Op::LOG2:
    case Op::LOG10:    return true;
    default:           return false;
    }
}

/**
 * @brief Choose a candidate slot without allocating a second copy of the operands.
 * @param node Instruction with already canonical operand indices.
 * @return Mixed index. An exact node comparison resolves every collision.
 */
std::size_t Fingerprint(const Node& node) noexcept {
    std::size_t hash = static_cast<std::size_t>(node.op_) + 1;
    const auto  mix  = [&](std::size_t word) {
        hash ^= word + 0x9e3779b9u + (hash << 6) + (hash >> 2);
    };
    mix(node.data_);
    mix(node.block_);
    for (auto operand : node.inputs_) {
        mix(operand);
    }
    return hash ^ (hash >> 16);
}

}  // namespace

/**
 * @brief Remove dead and repeated pure expressions without changing observable evaluation order.
 * @param nodes Balanced instructions after differentiation and math expansion.
 * @param live Scratch flags reused after counting consumers.
 * @param remap Graph-sized scratch indices reused after copy propagation.
 * @param candidates Power-of-two scratch table for candidate lookup.
 * @throws std::bad_alloc If the temporary index tables cannot be allocated.
 */
void CompactExpressions(
    std::vector<Node>&      nodes,
    std::span<std::uint8_t> live,
    std::span<std::size_t>  remap,
    std::span<std::size_t>  candidates) {
    /*
     * A reverse walk marks operands of retained statements. Bindings and
     * regions always survive, including both projections of binary64 calls.
     */
    std::ranges::fill(live, 0);
    for (auto i = nodes.size(); i-- > 0;) {
        if (!live[i] && IsExpression(nodes[i].op_)) {
            continue;
        }
        live[i] = 1;
        for (auto arg : nodes[i].inputs_) {
            live[arg] = 1;
        }
    }

    /*
     * Bound the candidate cache independently of graph size. Keep exact
     * operand order, type, signed zeros, NaN policy and lexical ownership.
     * Never merge across collective phases, which would extend spill ranges.
     */
    const auto slots = candidates.size();
    std::ranges::fill(candidates, SIZE_MAX);
    std::size_t next = 0, phase = 0;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!live[i]) {
            continue;
        }
        auto& node = nodes[i];
        if (node.block_) {
            node.block_ = remap[node.block_ - 1] + 1;
        }
        for (auto& input : node.inputs_) {
            input = remap[input];
        }
        /*
         * When both operands now name one snapshot, the first check
         * already preserves its NaN payload. Match the mask produced
         * for a manually shared operand before comparing instructions.
         */
        if (node.nan_inputs_ == 3 && node.inputs_[0] == node.inputs_[1]) {
            node.nan_inputs_ = 1;
        }
        if (node.op_ == Op::END || node.op_ == Op::TEST) {
            node.data_ = remap[node.data_];
            if (node.op_ == Op::END) {
                nodes[node.data_].data_ = next;
            }
        }
        if (node.op_ == Op::GROUP_BARRIER || node.op_ == Op::EXCHANGE) {
            phase = next + 1;
        }
        if (IsExpression(node.op_)) {
            /*
             * Probe neighboring entries before eviction. Long chains of
             * additions must not immediately evict a reused product.
             */
            const auto hash  = Fingerprint(node);
            auto       slot  = hash & (slots - 1);
            auto       match = next;
            for (unsigned probe = 0; probe < 4; ++probe) {
                const auto index = (hash + probe) & (slots - 1);
                const auto prior = candidates[index];
                if (prior == SIZE_MAX || prior < phase) {
                    slot = index;
                    break;
                }
                if (nodes[prior] == node) {
                    match = prior;
                    break;
                }
            }
            if (match != next) {
                remap[i] = match;
                continue;
            }
            candidates[slot] = next;
        }
        remap[i] = next;
        if (i != next) {
            nodes[next] = std::move(node);
        }
        ++next;
    }
    nodes.resize(next);
}

}  // namespace XOS::Parallix::Detail
