/**
 * @file target.h
 * @brief Selects profitable equivalent instructions for the active native emitter.
 */

#ifndef XOS_ASM_OPT_TARGET_H
#define XOS_ASM_OPT_TARGET_H

#include "../arch/function.h"
#include "effects.h"

#include <bit>
#include <span>
#include <utility>

namespace XOS::ASM::Detail {

/**
 * @brief Native capabilities used by integer strength reduction and operand selection.
 * @details Only operations directly emitted by the selected backend are candidates.
 * The architecture selector already accounts for disabled and unsupported ABIs.
 */
enum class Backend {
    /**
     * @brief Paired-word, helper-based or unavailable native target.
     */
    PORTABLE,
    /**
     * @brief Three-operand integer ALU, shifts and division.
     */
    ARM64,
    /**
     * @brief Destructive two-operand integer ALU.
     */
    X86_64,
    /**
     * @brief Full-width add and bitwise instructions without assuming extension M.
     */
    RISCV64
};

/**
 * @brief Follow the actual selected emitter, including ARM64EC and stub exclusions.
 */
#if defined(XOS_ASM_ARCH_ARM64_LEAF_H)
inline constexpr Backend kBackend = Backend::ARM64;
#elif defined(XOS_ASM_ARCH_X86_64_LEAF_H)
inline constexpr Backend kBackend = Backend::X86_64;
#elif defined(XOS_ASM_ARCH_RISCV64_FUNCTION_H)
inline constexpr Backend kBackend = Backend::RISCV64;
#else
inline constexpr Backend kBackend = Backend::PORTABLE;
#endif

/**
 * @brief Replaces a helper or multiply by a directly encoded integer ALU instruction.
 * @param ins Pure instruction after ordinary constant folding.
 * @param known Registers with known exact values.
 * @param values Current register facts, valid only where known is set.
 */
inline void SelectInteger(Instruction& ins, Word known, const Word* values) noexcept {
    using enum Opcode;
    if constexpr (kBackend == Backend::PORTABLE) {
        return;
    }
    const auto op     = ins.opcode_;
    const auto a      = ins.left_;
    const auto b      = ins.right_;
    const bool narrow = op == MUL32 || op == SHL32;
    if constexpr (kBackend == Backend::RISCV64) {
        if (narrow) {
            return;
        }
    } else if (op == ZEXT32) {
        /*
         * Both emitters zero the high half of a 32-bit logical result.
         */
        ins = {AND32, ins.destination_, a, a};
        return;
    }
    if (op == MUL || op == MUL32) {
        if ((known & Bit(b)) && values[b] == 2) {
            ins = {narrow ? ADD32 : ADD, ins.destination_, a, a};
        } else if ((known & Bit(a)) && values[a] == 2) {
            ins = {narrow ? ADD32 : ADD, ins.destination_, b, b};
        }
    } else if (
        (op == SHL || op == SHL32) && (known & Bit(b)) && (values[b] & (narrow ? 31 : 63)) == 1) {
        ins = {narrow ? ADD32 : ADD, ins.destination_, a, a};
    }
}

/**
 * @brief Changes an adjacent single-use power-of-two divisor into a mask or shift count.
 * @param literal Previous instruction in a straight-line program.
 * @param ins Current instruction before register assignment.
 * @param live Registers required after the current operation.
 */
inline void ReduceDivision(Instruction& literal, Instruction& ins, Word live) noexcept {
    using enum Opcode;
    if constexpr (kBackend == Backend::PORTABLE) {
        return;
    }
    const auto divisor = ins.right_;
    if (literal.opcode_ != CONSTANT || literal.destination_ != divisor || ins.left_ == divisor ||
        (ins.destination_ != divisor && (live & Bit(divisor))) ||
        !std::has_single_bit(literal.value_)) {
        return;
    }

    /*
     * The RV64 and AMD64 emitters implement variable shifts through helpers. Only
     * AArch64 benefits from the division rewrite. Unsigned remainder needs just AND.
     */
    if (ins.opcode_ == UREM) {
        ins.opcode_ = AND;
        --literal.value_;
    } else if (kBackend == Backend::ARM64 && ins.opcode_ == UDIV) {
        ins.opcode_    = LSHR;
        literal.value_ = std::countr_zero(literal.value_);
    }
}

/**
 * @brief Avoids saving the right operand in RAX for commutative x86-64 leaf operations.
 * @param ins Instruction with final register assignments.
 */
inline void PreferLeft(Instruction& ins) noexcept {
    using enum Opcode;
    if constexpr (kBackend == Backend::X86_64) {
        const auto op = ins.opcode_;
        if (ins.destination_ == ins.right_ &&
            (op == ADD || op == MUL || op == AND || op == OR || op == XOR)) {
            std::swap(ins.left_, ins.right_);
        }
    }
}

/**
 * @brief Lets an AArch64 leaf produce its last plain integer result directly in x0.
 * @param program Straight-line program with final register assignments.
 */
inline void SelectReturn(std::span<Instruction> program) noexcept {
    using enum Opcode;
    if constexpr (kBackend == Backend::ARM64) {
        if (program.size() < 2 || program.back().opcode_ != RETURN) {
            return;
        }
        auto&      result = program.back();
        auto&      value  = program[program.size() - 2];
        const auto op     = value.opcode_;
        if (value.destination_ == result.left_ && IsPure(op) && op != SELECT && op != MUL_ADD &&
            op != MUL_ADD32) {
            value.destination_ = 0;
            result.left_       = 0;
        }
    }
}

}

#endif
