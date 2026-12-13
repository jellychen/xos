/**
 * @file simplify.cc
 * @brief Propagates integer facts within single-entry instruction sequences.
 */

#include "passes.h"

#include "../operation.h"
#include "effects.h"
#include "target.h"

namespace XOS::ASM::Detail {
namespace {

using enum Opcode;

/**
 * @brief Reuses a nearby pure expression if neither its inputs nor its result changed.
 * @param prior Earlier slots in execution order.
 * @param ins Pure instruction to replace on a match.
 */
void Reuse(std::span<const Instruction> prior, Instruction& ins) noexcept {
    /*
     * Old destinations participate in these expressions, so ordinary operand matching
     * would miss one of their inputs. Bound the search cost independently of program length.
     */
    const auto op = ins.opcode_;
    if (op == CONSTANT || op == MOVE || op == SELECT || op == MUL_ADD || op == MUL_ADD32) {
        return;
    }
    constexpr std::size_t kWindow = 16;
    const Word            inputs  = Reads(ins);
    Word                  changed = 0;
    for (std::size_t i = 0; i < kWindow && i < prior.size(); ++i) {
        const auto& other = prior[prior.size() - i - 1];
        if (other.opcode_ == NOP) {
            continue;
        }

        /*
         * Include the candidate's own write when checking whether a source was overwritten.
         */
        const Word output = Writes(other);
        if (!IsPure(other.opcode_) || (output & inputs)) {
            return;
        }
        if (!(output & changed) && other.opcode_ == op && other.left_ == ins.left_ &&
            other.right_ == ins.right_ && other.value_ == ins.value_) {
            ins = {MOVE, ins.destination_, other.destination_};
            return;
        }
        changed |= output;
    }
}

/**
 * @brief Tracks exact constants and direct copies until a label merges control flow.
 * @details Registers above the incoming arguments start at zero only at function entry.
 */
class Values {
public:

    /**
     * @brief Rewrites one instruction using facts available on every incoming path.
     * @param prior Earlier slots for bounded expression reuse.
     * @param ins Instruction updated in place without moving labels.
     * @param level Enabled optimization policy.
     */
    void Visit(std::span<const Instruction> prior, Instruction& ins, Optimization level) noexcept {
        if (ins.opcode_ == LABEL) {
            known_  = 0;
            copies_ = 0;
            return;
        }
        if (ins.opcode_ == NOP) {
            return;
        }

        /*
         * A call consumes a consecutive register group. A vector may span eight registers.
         * Replacing just its first register would silently change the remaining operands.
         */
        const bool propagate = level >= Optimization::BALANCED;
        if (propagate && copies_ && ins.opcode_ < V_COPY && ins.opcode_ != CALL &&
            ins.opcode_ != TAIL_CALL) {
            ins.left_  = Source(ins.left_);
            ins.right_ = Source(ins.right_);
        }
        if (level == Optimization::AGGRESSIVE &&
            (ins.opcode_ == JUMP_ZERO || ins.opcode_ == JUMP_NONZERO) &&
            (known_ & Bit(ins.left_))) {
            const bool taken = (values_[ins.left_] == 0) == (ins.opcode_ == JUMP_ZERO);
            ins              = taken ? Instruction{JUMP, 0, 0, 0, ins.value_} : Instruction{};
            return;
        }

        /*
         * Fold only audited integer operations. Never dereference a constant pointer or
         * assume the compile-time floating environment matches a later invocation.
         */
        if (IsPure(ins.opcode_)) {
            Fold(ins);
            if (propagate) {
                SelectInteger(ins, known_, values_);
            }
            if (level == Optimization::AGGRESSIVE) {
                Reuse(prior, ins);
            }
            if (ins.opcode_ == MOVE && ins.destination_ == ins.left_) {
                ins = {};
                return;
            }
        }
        const Word written = Writes(ins);
        if (!written) {
            return;
        }
        known_ &= ~written;
        const auto dest = ins.destination_;
        if (ins.opcode_ == CONSTANT) {
            known_ |= Bit(dest);
            values_[dest] = ins.value_;
        }
        if (propagate) {
            UpdateCopies(ins, written);
        }
    }

private:

    /**
     * @brief Resolves one copy to its unchanged source register.
     * @param reg Register read by the current instruction.
     * @return Equivalent register or the original operand.
     */
    [[nodiscard]] std::uint8_t Source(std::uint8_t reg) const noexcept {
        return copies_ & Bit(reg) ? source_[reg] : reg;
    }

    /**
     * @brief Invalidates dependent copies before installing a new direct copy.
     * @param ins Rewritten instruction with at least one output.
     * @param written Mask including implicit writes.
     */
    void UpdateCopies(const Instruction& ins, Word written) noexcept {
        const auto dest = ins.destination_;
        if (written != Bit(dest)) {
            copies_ = 0;
            return;
        }
        /*
         * Overwriting either end breaks a copy. Stale reverse links can only discard a fact.
         */
        copies_ &= ~(written | dependents_[dest]);
        dependents_[dest] = 0;
        if (ins.opcode_ == MOVE) {
            source_[dest] = ins.left_;
            dependents_[ins.left_] |= written;
            copies_ |= written;
        }
    }

    /**
     * @brief Uses the evaluator's integer semantics for constants and exact word identities.
     * @param ins Pure computation with no observable effects beyond its destination.
     */
    void Fold(Instruction& ins) noexcept {
        const auto op = ins.opcode_;
        const auto d  = ins.destination_;
        const auto a  = ins.left_;
        const auto b  = ins.right_;
        if (op == CONSTANT) {
            return;
        }
        if ((Reads(ins) & ~known_) == 0) {
            /*
             * Resolve reads the original operands before writing even when d aliases a or b.
             */
            Resolve(op)(values_, Pack(ins), ins.value_);
            ins = {CONSTANT, d, 0, 0, values_[d]};
            return;
        }

        /*
         * A 32-bit identity still clears high bits. Only use full-width moves where the
         * original instruction preserves every bit of the chosen operand.
         */
        if (op == SELECT && (known_ & Bit(d))) {
            ins = {MOVE, d, values_[d] ? a : b};
        } else if (a == b && (op == SUB || op == XOR || op == SUB32 || op == XOR32)) {
            ins = {CONSTANT, d};
        } else if (a == b && (op == AND || op == OR || op == SELECT || op == MIN || op == MAX)) {
            ins = {MOVE, d, a};
        } else if (
            (known_ & Bit(b)) && values_[b] == 0 &&
            (op == ADD || op == SUB || op == OR || op == XOR || op == SHL || op == LSHR ||
             op == ASHR || op == ROTL || op == ROTR || op == UREM || op == SREM)) {
            ins = {MOVE, d, a};
        } else if ((known_ & Bit(a)) && values_[a] == 0 && (op == ADD || op == OR || op == XOR)) {
            ins = {MOVE, d, b};
        } else if (
            (op == MUL || op == MUL32 || op == AND || op == AND32) &&
            (((known_ & Bit(a)) && values_[a] == 0) || ((known_ & Bit(b)) && values_[b] == 0))) {
            ins = {CONSTANT, d};
        } else if (
            (known_ & Bit(b)) && values_[b] == 1 && (op == MUL || op == UDIV || op == SDIV)) {
            ins = {MOVE, d, a};
        } else if ((known_ & Bit(a)) && values_[a] == 1 && op == MUL) {
            ins = {MOVE, d, b};
        }
    }

    /**
     * @brief Known-value mask and integer operand storage in evaluator register order.
     */
    Word known_ = ~Word{15};
    Word values_[64]{};

    /**
     * @brief Active copies, their canonical sources and reverse invalidation masks.
     */
    Word         copies_ = 0;
    std::uint8_t source_[64]{};
    Word         dependents_[64]{};
};

}

/**
 * @brief Scans in execution order and forgets path-specific facts at every label.
 * @param program Mutable validated slots. Branch indices remain stable.
 * @param level Selected passes.
 */
void Simplify(std::span<Instruction> program, Optimization level) noexcept {
    Values values;
    for (std::size_t i = 0; i < program.size(); ++i) {
        values.Visit(program.first(i), program[i], level);
    }
}

}
