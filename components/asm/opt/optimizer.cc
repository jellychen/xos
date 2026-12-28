/**
 * @file optimizer.cc
 * @brief Coordinates portable rewrites, register reuse and label relocation.
 */

#include "optimizer.h"

#include "checkpoint.h"
#include "effects.h"
#include "target.h"
#include "passes.h"

#include <bit>

namespace XOS::ASM::Detail {
namespace {

/**
 * @brief Removes dead register definitions locally, keeping all jump targets conservative.
 * @param program Slots with stable branch positions.
 * @param level FAST discards only dead constants created or exposed by folding.
 */
void Eliminate(std::span<Instruction> program, Optimization level) noexcept {
    Word live = 0;
    for (std::size_t i = program.size(); i-- > 0;) {
        auto& ins = program[i];
        if (IsBranch(ins.opcode_)) {
            live = ~Word{0};
            continue;
        }
        if (Stops(ins.opcode_)) {
            live = 0;
        }
        const Word written   = Writes(ins);
        const bool removable = level == Optimization::FAST ? ins.opcode_ == Opcode::CONSTANT
                                                           : Discardable(ins.opcode_);
        if (removable && !(live & written)) {
            ins = {};
        } else {
            live = (live & ~written) | Reads(ins);
        }
    }
}

/**
 * @brief Assigns nonoverlapping scalar lifetimes to the lowest free zero-initialized slots.
 * @param program Straight-line sequence without register groups or implicit carry.
 */
void ReuseRegisters(std::span<Instruction> program) noexcept {
    /*
     * Arguments remain pinned. Every other register starts at zero, so a live-in value
     * read before its first definition is still zero in the assigned slot.
     */
    Word         live      = 0;
    Word         available = ~Word{15};
    std::uint8_t slots[64]{};
    const auto   assign = [&](std::uint8_t reg) noexcept -> std::uint8_t {
        if (reg < 4) {
            return reg;
        }
        if (!slots[reg]) {
            /*
             * At most sixty distinct non-argument registers can be live at once.
             */
            slots[reg] = static_cast<std::uint8_t>(std::countr_zero(available));
            available &= ~Bit(slots[reg]);
        }
        return slots[reg];
    };
    for (std::size_t i = program.size(); i-- > 0;) {
        auto& ins = program[i];
        if (i && (ins.opcode_ == Opcode::UDIV || ins.opcode_ == Opcode::UREM ||
                  ins.opcode_ == Opcode::UDIV32 || ins.opcode_ == Opcode::UREM32)) {
            ReduceDivision(program[i - 1], ins, live);
        }
        const auto d       = ins.destination_;
        const Word read    = Reads(ins);
        const Word written = Writes(ins);
        live               = (live & ~written) | read;
        ins.destination_   = written ? assign(d) : 0;
        if (d >= 4 && written && !(read & written)) {
            /*
             * Inputs are read before the result is written. Reuse this slot only when
             * the old destination is not also an input, as it is for SELECT and CAS.
             */
            available |= Bit(slots[d]);
            slots[d] = 0;
        }
        ins.left_  = read & Bit(ins.left_) ? assign(ins.left_) : 0;
        ins.right_ = read & Bit(ins.right_) ? assign(ins.right_) : 0;
        PreferLeft(ins);
    }
}

/**
 * @brief Relocates labels and compacts instructions without a second index allocation.
 * @param program Original fixed slots, shortened on return.
 * @param targets Resolved label indices or null when the program contains no labels.
 * @return True if all remaining dependencies permit straight-line register reuse.
 */
[[nodiscard]] bool Compact(std::span<Instruction>& program, std::size_t* targets) noexcept {
    if (targets) {
        /*
         * Label slots have no outgoing branch. Borrow their unused entries to map old
         * label positions to final indices, then relocate every edge before moving slots.
         */
        std::size_t position = 0;
        for (std::size_t i = 0; i < program.size(); ++i) {
            if (program[i].opcode_ == Opcode::LABEL) {
                targets[i] = position;
            }
            position += program[i].opcode_ != Opcode::NOP;
        }
        for (std::size_t i = 0; i < program.size(); ++i) {
            if (IsBranch(program[i].opcode_)) {
                targets[i] = targets[targets[i]];
            }
        }
    }
    bool        scalar = true;
    std::size_t size   = 0;
    for (std::size_t i = 0; i < program.size(); ++i) {
        const auto op = program[i].opcode_;
        if (op == Opcode::NOP) {
            continue;
        }
        if (op == Opcode::CALL || op == Opcode::TAIL_CALL || IsBranch(op) || op >= Opcode::V_COPY ||
            UsesCarry(op)) {
            scalar = false;
        }
        if (targets) {
            targets[size] = IsBranch(op) ? targets[i] : 0;
        }
        program[size++] = program[i];
    }
    program = program.first(size);
    return scalar;
}

}

/**
 * @brief Applies the requested tier and makes one final pass over the stable slots.
 * @param program Validated, private instruction buffer shortened after rewriting.
 * @param targets Original branch map to update, null for straight-line programs.
 * @param level Enabled optimization policy.
 * @return READY or OUT_OF_MEMORY with no changes.
 */
Status OptimizeValidated(
    std::span<Instruction>& program,
    std::size_t*            targets,
    Optimization            level) noexcept {
    if (level == Optimization::AGGRESSIVE && targets) {
        const auto status = OptimizeFlow(program, targets);
        if (status != Status::READY) {
            return status;
        }
    } else {
        /*
         * Without labels, no transfer can enter the suffix following the first return.
         */
        if (level == Optimization::AGGRESSIVE) {
            for (std::size_t i = 0; i < program.size(); ++i) {
                if (Stops(program[i].opcode_)) {
                    program = program.first(i + 1);
                    break;
                }
            }
            XOS_ASM_CHECKPOINT(TRIM, program, targets);
            PromoteLocals(program);
            XOS_ASM_CHECKPOINT(LOCALS, program, targets);
            PackStores(program);
            XOS_ASM_CHECKPOINT(PACK, program, targets);
        }
        Simplify(program, level);
        XOS_ASM_CHECKPOINT(SIMPLIFY, program, targets);
        Eliminate(program, level);
        XOS_ASM_CHECKPOINT(ELIMINATE, program, targets);
    }
    const bool scalar = Compact(program, targets);
    XOS_ASM_CHECKPOINT(COMPACT, program, targets);
    if (level == Optimization::AGGRESSIVE && program.size() > 1) {
        /*
         * Discard a structural return only when its predecessor already terminates
         * the function. A branch can target a label but never this return directly.
         */
        const auto previous = program[program.size() - 2].opcode_;
        if (previous == Opcode::RETURN || previous == Opcode::TAIL_CALL) {
            program = program.first(program.size() - 1);
        }
        XOS_ASM_CHECKPOINT(EXIT, program, targets);
    }
    if (level >= Optimization::BALANCED && scalar) {
        ReuseRegisters(program);
        XOS_ASM_CHECKPOINT(REGISTERS, program, targets);
        SelectReturn(program);
        XOS_ASM_CHECKPOINT(RESULT, program, targets);
    }
    return Status::READY;
}

}
