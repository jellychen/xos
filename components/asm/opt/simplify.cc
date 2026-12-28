/**
 * @file simplify.cc
 * @brief Propagates integer facts within single-entry instruction sequences.
 */

#include "passes.h"

#include "../operation.h"
#include "combine.h"
#include "checkpoint.h"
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
    const bool commutative = op == ADD || op == MUL || op == AND || op == OR || op == XOR ||
                             op == MIN || op == MAX || op == EQ || op == NE || op == ADD32 ||
                             op == MUL32 || op == AND32 || op == OR32 || op == XOR32 ||
                             op == MIN32 || op == MAX32 || op == EQ32 || op == NE32 ||
                             op == V_ADD || op == V_MUL || op == V_AND || op == V_OR || op == V_XOR;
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
        if (!Discardable(other.opcode_) || (output & inputs)) {
            return;
        }
        const bool same = (other.left_ == ins.left_ && other.right_ == ins.right_) ||
                          (commutative && other.left_ == ins.right_ && other.right_ == ins.left_);
        if (!(output & changed) && other.opcode_ == op && same && other.value_ == ins.value_) {
            if (PureVector(op) && op != V_SIGN && op != V_EXTRACT && op != V_EXTRACT_SIGNED) {
                ins = {V_COPY, ins.destination_, other.destination_, 0, ins.value_};
            } else {
                ins = {MOVE, ins.destination_, other.destination_};
            }
            return;
        }
        changed |= output;
    }
}

/**
 * @brief Forward complete copies only when neither group has been overwritten.
 * @param prior Earlier instructions in execution order.
 * @param ins Validated instruction to lower.
 * @param base First logical register of the requested group.
 * @return Unchanged base or the original source of a valid whole-group copy.
 */
std::uint8_t VectorSource(
    std::span<const Instruction> prior,
    const Instruction&           ins,
    std::uint8_t                 base) noexcept {
    const Word group   = VectorGroup(ins, base);
    Word       changed = 0;
    for (std::size_t i = 0; i < 16 && i < prior.size(); ++i) {
        const auto& other = prior[prior.size() - 1 - i];
        if (other.opcode_ == LABEL || Stops(other.opcode_)) {
            break;
        }
        const Word written = Writes(other);
        changed |= written;
        if (written & group) {
            /*
             * A partially overlapping copy may have already destroyed its source.
             */
            if (other.opcode_ == V_COPY && written == group && !(changed & Reads(other))) {
                return other.left_;
            }
            break;
        }
    }
    return base;
}

/**
 * @brief Forwards whole vector groups and removes redundant integer identities within a block.
 * @param prior Earlier instructions in execution order.
 * @param ins Validated instruction updated in place when a rewrite is safe.
 * @param level Optimization policy for this instruction.
 */
void SimplifyVector(
    std::span<const Instruction> prior,
    Instruction&                 ins,
    Optimization                 level) noexcept {
    const auto op = ins.opcode_;
    if (op != V_STORE && op != V_LOAD && op != V_SPLAT) {
        ins.left_ = VectorSource(prior, ins, ins.left_);
    }
    if (VectorRight(op)) {
        ins.right_ = VectorSource(prior, ins, ins.right_);
    }
    if ((op == V_OR || op == V_AND) && ins.left_ == ins.right_) {
        ins.opcode_ = V_COPY;
    }
    if (level == Optimization::AGGRESSIVE && PureVector(ins.opcode_) && ins.opcode_ != V_COPY) {
        Reuse(prior, ins);
    }
    if ((ins.opcode_ == V_COPY || ins.opcode_ == MOVE) && ins.destination_ == ins.left_) {
        ins = {};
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
     * @param program Borrowed function with stable positions during this round.
     * @param index Index of the instruction to rewrite in place.
     * @param level Enabled optimization policy.
     */
    void Visit(std::span<Instruction> program, std::size_t index, Optimization level) noexcept {
        const auto prior = program.first(index);
        auto&      ins   = program[index];
        if (ins.opcode_ == LABEL) {
            known_  = 0;
            copies_ = 0;
            return;
        }
        if (ins.opcode_ == NOP) {
            return;
        }

#if defined(XOS_ASM_VERIFY_PASSES)
        /*
         * Record each changed expression before a later rule can hide it.
         * Compare fields explicitly because padding is not part of the IR.
         */
        auto       previous = ins;
        const auto record   = [&](Stage stage) noexcept {
            if (ins.opcode_ != previous.opcode_ || ins.destination_ != previous.destination_ ||
                ins.left_ != previous.left_ || ins.right_ != previous.right_ ||
                ins.value_ != previous.value_) {
                Checkpoint(stage, program);
                previous = ins;
            }
        };
#endif

        /*
         * A call consumes a consecutive register group. A vector may span eight registers.
         * Replacing just its first register would silently change the remaining operands.
         */
        const bool propagate = level >= Optimization::BALANCED;
        if (level == Optimization::AGGRESSIVE) {
            ForwardLoad(prior, ins);
            XOS_ASM_REWRITE(MEMORY);
        }
        if (propagate && ins.opcode_ >= V_COPY) {
            SimplifyVector(prior, ins, level);
            XOS_ASM_REWRITE(VECTOR);
        }
        if (propagate && copies_ && ins.opcode_ < V_COPY && ins.opcode_ != CALL &&
            ins.opcode_ != TAIL_CALL) {
            ins.left_  = Source(ins.left_);
            ins.right_ = Source(ins.right_);
            XOS_ASM_REWRITE(COPIES);
        }
        if (level == Optimization::AGGRESSIVE &&
            (ins.opcode_ == JUMP_ZERO || ins.opcode_ == JUMP_NONZERO) &&
            (known_ & Bit(ins.left_))) {
            const bool taken = (values_[ins.left_] == 0) == (ins.opcode_ == JUMP_ZERO);
            ins              = taken ? Instruction{JUMP, 0, 0, 0, ins.value_} : Instruction{};
            XOS_ASM_REWRITE(PREDICATE);
            return;
        }

        /*
         * Fold only audited integer operations. Never dereference a constant pointer or
         * assume the compile-time floating environment matches a later invocation.
         */
        if (IsPure(ins.opcode_)) {
            if (level == Optimization::AGGRESSIVE) {
                Combine(prior, ins);
                XOS_ASM_REWRITE(COMBINE);
            }
            Fold(ins);
            XOS_ASM_REWRITE(FOLD);
            if (propagate) {
                SelectInteger(ins, known_, values_);
                XOS_ASM_REWRITE(STRENGTH);
            }
            if (level == Optimization::AGGRESSIVE) {
                Reuse(prior, ins);
                XOS_ASM_REWRITE(REUSE);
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
        values.Visit(program, i, level);
    }
}

}
