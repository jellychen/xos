/**
 * @file registers.h
 * @brief Assigns stable caller-saved registers across branches of short native functions.
 */

#ifndef XOS_ASM_OPT_REGISTERS_H
#define XOS_ASM_OPT_REGISTERS_H

#include "effects.h"

#include <bit>
#include <span>

namespace XOS::ASM::Detail {

/**
 * @brief Pin arguments to colors 0..3. Assign scalars and vector pairs in separate banks.
 * @details Integer operations can read either half of a vector. Scalar writes and
 * partially overlapping vector pairs still require the frame emitter.
 */
struct LeafRegisters {
    /**
     * @brief Physical colors for logical slots, with the arguments pinned at entry.
     */
    unsigned reg_[64]{0, 1, 2, 3};

    /**
     * @brief Low words of the two-slot groups assigned to vector registers.
     */
    Word vector_bases_{};

    /**
     * @brief Instruction bound for the fixed scratch arrays and per-instruction live-out masks.
     */
    static constexpr unsigned limit_ = 128;
    Word                      after_[limit_]{};

    /**
     * @brief Only explicit scalar sources may be taken from a vector pair.
     * @param op Validated operation code.
     * @return True if the source can be extracted at the instruction.
     */
    static constexpr bool CanExtract(Opcode op) noexcept {
        using enum Opcode;
        return op == RETURN || op == MOVE || (op >= ADD && op <= FUNNEL_RIGHT32);
    }

    /**
     * @brief Use one bit per scalar or vector base after checking for overlapping groups.
     * @param program Validated instruction sequence borrowed for this call.
     * @param targets Resolved label indices, null when the program has no branches.
     * @param scalarMask Available scalar colors as a bit mask.
     * @param vectorMask Available vector colors, or zero to disable vector allocation.
     * @param initialize Callback for clearing live-in registers before the first instruction.
     * @param extractionScratch Scalar colors reserved when moving words out of the vector bank.
     * @return True if all live values fit the permitted registers without spilling.
     */
    template <class Initialize>
    bool Assign(
        std::span<const Instruction> program,
        const std::size_t*           targets,
        Word                         scalarMask,
        Word                         vectorMask,
        Initialize                   initialize,
        Word                         extractionScratch = 0) noexcept {
        using enum Opcode;
        if (program.size() > limit_) {
            return false;
        }
        Word scalars = 15, vectors = 0;
        Word reads[limit_], writes[limit_];
        for (std::size_t i = 0; i < program.size(); ++i) {
            const auto& ins = program[i];
            const auto  op  = ins.opcode_;
            if (op < V_COPY) {
                reads[i]  = Reads(ins);
                writes[i] = Writes(ins);
                scalars |= writes[i];
                if (!vectorMask || !CanExtract(op)) {
                    scalars |= reads[i];
                }
                continue;
            }
            if (!vectorMask || (ins.value_ & 0xffff) != VectorLayout(16, 4)) {
                return false;
            }
            const Word a = Bit(ins.left_), b = Bit(ins.right_), d = Bit(ins.destination_);
            writes[i] = op == V_STORE ? 0 : d;
            if (op == V_EXTRACT || op == V_EXTRACT_SIGNED || op == V_SIGN) {
                scalars |= d;
                vectors |= a;
                reads[i] = a;
                continue;
            }
            vectors |= writes[i];
            switch (op) {
            case V_LOAD:
            case V_SPLAT:
                scalars |= a;
                reads[i] = a;
                break;
            case V_STORE:
                scalars |= a;
                if (ins.right_ < 3) {
                    reads[i] = a | b | (b << 1);
                } else {
                    vectors |= b;
                    reads[i] = a | b;
                }
                break;
            case V_INSERT:
                scalars |= b;
                vectors |= a;
                reads[i] = a | b;
                break;
            case V_COPY:
                if (ins.left_ < 3) {
                    reads[i] = a | (a << 1);
                    break;
                }
                [[fallthrough]];
            case V_EXTEND:
            case V_EXTEND_SIGNED:
                vectors |= a;
                reads[i] = a;
                break;
            case V_SHUFFLE:
            case V_ADD:
            case V_SUB:
            case V_MUL:
            case V_AND:
            case V_OR:
            case V_XOR:
            case V_FADD:
            case V_FSUB:
            case V_FMUL:
            case V_FDIV:
                vectors |= a | b;
                reads[i] = a | b;
                break;
            default: return false;
            }
        }

        /*
         * Keep a vector live through the last use of either word. Other reads
         * still need an ordinary scalar color, including uninitialized locals.
         */
        if (vectorMask) {
            vector_bases_ = vectors;
            for (std::size_t i = 0; i < program.size(); ++i) {
                if (!CanExtract(program[i].opcode_)) {
                    continue;
                }
                const Word high = reads[i] & (vectors << 1);
                reads[i]        = (reads[i] & ~high) | (high >> 1);
                if (reads[i] & vectors) {
                    scalarMask &= ~extractionScratch;
                }
                scalars |= reads[i] & ~vectors;
            }
        }
        if ((scalars & (vectors | (vectors << 1))) || (vectors & (vectors << 1))) {
            return false;
        }

        /*
         * A jump always targets a label with no reads or writes, so its live-in
         * and live-out sets agree. Iterate over back edges to a fixed point.
         */
        bool changed;
        Word live;
        do {
            live    = 0;
            changed = false;
            for (std::size_t i = program.size(); i-- > 0;) {
                const auto op = program[i].opcode_;
                if (Stops(op)) {
                    live = 0;
                }
                if (IsBranch(op)) {
                    live |= after_[targets[i]];
                }
                changed |= after_[i] != live;
                after_[i] = live;
                live      = (live & ~writes[i]) | reads[i];
            }
        } while (targets && changed);

        /*
         * A definition may share a register with a dying source, but never
         * with a value live on either successor. Arguments stay pinned.
         */
        Word conflicts[64]{};
        for (std::size_t i = 0; i < program.size(); ++i) {
            /*
             * ADC and SBB define both a value and the implicit carry slot.
             * Each definition interferes with every surviving value in its bank.
             */
            for (Word defs = writes[i]; defs; defs &= defs - 1) {
                const unsigned d      = std::countr_zero(defs);
                const Word     bank   = vectors & Bit(d) ? vectors : scalars;
                const Word     others = after_[i] & bank & ~Bit(d);
                conflicts[d] |= others;
                for (Word bits = others; bits; bits &= bits - 1) {
                    conflicts[std::countr_zero(bits)] |= Bit(d);
                }
            }
        }
        for (Word pending = (scalars & ~Word{15}) | vectors; pending; pending &= pending - 1) {
            const unsigned slot   = std::countr_zero(pending);
            const bool     vector = vectors & Bit(slot);
            Word           free   = vector ? vectorMask : scalarMask;

            /*
             * A zero live-in must never clobber an incoming argument at entry.
             */
            if (!vector && (live & Bit(slot))) {
                free &= ~Word{15};
            }
            for (Word bits = conflicts[slot] & (Bit(slot) - 1); bits; bits &= bits - 1) {
                free &= ~Bit(reg_[std::countr_zero(bits)]);
            }
            if (!free) {
                return false;
            }
            reg_[slot] = std::countr_zero(free);
            if (live & Bit(slot)) {
                initialize(reg_[slot], vector);
            }
        }
        return true;
    }
};

}

#endif
