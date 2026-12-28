/**
 * @file pack.cc
 * @brief Packs independent 32-bit integer expressions rooted at adjacent stores.
 */

#include "passes.h"

#include "effects.h"

#include <algorithm>
#include <bit>

namespace XOS::ASM::Detail {
namespace {

using enum Opcode;

/**
 * @brief Four word stores consume four binary nodes and eight independent loads.
 * @details Keep the tree bounded to limit the work per candidate store chain.
 */
constexpr unsigned kLanes  = 4;
constexpr unsigned kNodes  = 3 * kLanes;
constexpr unsigned kWindow = kNodes + kLanes;
constexpr Word     kLayout = VectorLayout(16, 4);

/**
 * @brief Selects a packed instruction with identical per-lane wrapping semantics.
 * @param op Candidate binary operation.
 * @return Packed operation, or NOP if integer packing is not exact.
 */
[[nodiscard]] constexpr Opcode Packed(Opcode op) noexcept {
    switch (op) {
    case ADD32: return V_ADD;
    case SUB32: return V_SUB;
    case MUL32: return V_MUL;
    case AND32: return V_AND;
    case OR32:  return V_OR;
    case XOR32: return V_XOR;
    default:    return NOP;
    }
}

/**
 * @brief Collects one store chain and the two load streams that feed it.
 * @details Each scalar definition must be consumed exactly once inside the tree.
 * All loads precede the first store, so overlapping external arrays are safe.
 */
struct StoreTree {
    /**
     * @brief Index of the original definition for each matched scalar node.
     */
    Word consumed_ = 0;

    /**
     * @brief Base registers of the left input, right input and destination array.
     */
    std::uint8_t left_ = 0, right_ = 0, output_ = 0;

    /**
     * @brief Common packed operation selected by the first lane.
     */
    Opcode op_ = NOP;

    /**
     * @brief Finds the last write before a use within the candidate tree.
     * @param nodes Earlier instructions with single scalar destinations.
     * @param reg Requested register.
     * @return Defining index, or kNodes if the value is external or already consumed.
     */
    [[nodiscard]] unsigned Definition(std::span<const Instruction> nodes, unsigned reg) noexcept {
        for (unsigned i = unsigned(nodes.size()); i-- > 0;) {
            if (nodes[i].destination_ == reg) {
                if (consumed_ & Bit(i)) {
                    break;
                }
                consumed_ |= Bit(i);
                return i;
            }
        }
        return kNodes;
    }

    /**
     * @brief Checks that all four dataflow trees agree on order, width and addresses.
     * @param window Exactly sixteen consecutive instructions ending in four stores.
     * @param live Registers read after the final store before their next definition.
     * @return True only when replacing the complete region preserves visible values.
     */
    [[nodiscard]] bool Match(std::span<const Instruction> window, Word live) noexcept {
        /*
         * Reject other effects before examining operands. A surviving
         * scalar output would require extractions and change the cost.
         */
        Word       written = 0;
        const auto nodes   = window.first(kNodes);
        for (const auto& ins : nodes) {
            if (ins.opcode_ != LOAD32 && Packed(ins.opcode_) == NOP) {
                return false;
            }
            written |= Bit(ins.destination_);
        }
        if (written & live) {
            return false;
        }
        for (unsigned i = 0; i < kLanes; ++i) {
            const auto& store = window[kNodes + i];
            if (store.opcode_ != STORE32 || store.value_ != 4 * i) {
                return false;
            }
            const unsigned parent = Definition(nodes, store.right_);
            if (parent == kNodes || Packed(nodes[parent].opcode_) == NOP) {
                return false;
            }

            /*
             * Walk backward from each operand independently. Neither
             * address may have been computed or overwritten in the window.
             */
            const auto&    value = nodes[parent];
            const unsigned a     = Definition(nodes.first(parent), value.left_);
            const unsigned b     = Definition(nodes.first(parent), value.right_);
            if (a == kNodes || b == kNodes || nodes[a].opcode_ != LOAD32 ||
                nodes[b].opcode_ != LOAD32 || nodes[a].value_ != 4 * i ||
                nodes[b].value_ != 4 * i) {
                return false;
            }
            if (!i) {
                op_     = Packed(value.opcode_);
                left_   = nodes[a].left_;
                right_  = nodes[b].left_;
                output_ = store.left_;
            } else if (
                op_ != Packed(value.opcode_) || nodes[a].left_ != left_ ||
                nodes[b].left_ != right_ || store.left_ != output_) {
                return false;
            }
        }
        return consumed_ == Bit(kNodes) - 1 &&
               !(written & (Bit(left_) | Bit(right_) | Bit(output_)));
    }
};

}

/**
 * @brief Replaces four independent scalar expression trees by two loads, an ALU and a store.
 * @param program Validated straight-line program with stable instruction positions.
 */
void PackStores(std::span<Instruction> program) noexcept {
    if (program.size() < kWindow) {
        return;
    }

    /*
     * Two disjoint pairs suffice because the left input dies at the
     * arithmetic instruction. Keep both pairs outside the scalar graph.
     */
    Word     used   = 15 | Bit(63);
    unsigned stores = 0;
    for (const auto& ins : program) {
        used |= Reads(ins) | Writes(ins);
        stores += ins.opcode_ == STORE32;
    }
    if (stores < kLanes) {
        return;
    }
    const Word free   = ~used;
    const Word starts = free & (free >> 1) & (free >> 2) & (free >> 3);
    if (!starts) {
        return;
    }
    const auto a    = static_cast<std::uint8_t>(std::countr_zero(starts));
    const auto b    = static_cast<std::uint8_t>(a + 2);
    Word       live = 0;
    for (std::size_t end = program.size(); end >= kWindow; --end) {
        auto& last = program[end - 1];
        if (last.opcode_ == STORE32 && last.value_ == 12) {
            auto      window = program.subspan(end - kWindow, kWindow);
            StoreTree tree;
            if (tree.Match(window, live)) {
                /*
                 * Preserve the original program length until the normal
                 * compaction pass. Recompute live-in from the three bases.
                 */
                std::fill(window.begin(), window.end(), Instruction{});
                window[0] = {V_LOAD, a, tree.left_, 0, kLayout};
                window[1] = {V_LOAD, b, tree.right_, 0, kLayout};
                window[2] = {tree.op_, a, a, b, kLayout};
                window[3] = {V_STORE, 0, tree.output_, a, kLayout};
                live |= Bit(tree.left_) | Bit(tree.right_) | Bit(tree.output_);
                end -= kWindow - 1;
                continue;
            }
        }
        live = (live & ~Writes(last)) | Reads(last);
    }
}

}
