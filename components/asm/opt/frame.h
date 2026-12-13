/**
 * @file frame.h
 * @brief Omits redundant initialization of register homes on frame-based backends.
 */

#ifndef XOS_ASM_OPT_FRAME_H
#define XOS_ASM_OPT_FRAME_H

#include "../arch/buffer.h"
#include "effects.h"
#include "optimization.h"

namespace XOS::ASM::Detail {

/**
 * @brief Finds slots that must be zeroed before their first possible use.
 * @param out Empty layout buffer receiving the initialization mask and local storage flag.
 * @param program Final instruction stream shared by both emission passes.
 * @param level Only balanced and aggressive policies reduce the initialization mask.
 */
inline void
AnalyzeFrame(Buffer& out, std::span<const Instruction> program, Optimization level) noexcept {
#if defined(__riscv)
    /*
     * The original RV32 and RV64 emitters initialize the entire frame.
     */
    if (level == Optimization::NONE) {
        return;
    }
#endif
    if (level < Optimization::BALANCED) {
        out.Analyze(program);
        return;
    }

    /*
     * Incoming arguments are always initialized. Discard definite writes at joins so
     * a store on only one predecessor never suppresses a required zero on another.
     */
    Word defined = 15;
    out.used_    = 0;
    out.locals_  = false;
    for (const auto& ins : program) {
        if (ins.opcode_ == Opcode::LABEL) {
            defined = 15;
        }
        if (ins.opcode_ == Opcode::LOCAL) {
            out.locals_ = true;
        }
        if (ins.opcode_ >= Opcode::V_COPY) {
            /*
             * Vector groups may overlap and helpers stage complete vectors.
             */
            out.used_ = ~Word{0};
        }

        /*
         * Even ignored scalar fields may be read by the helper's operand snapshot.
         * Keep these slots initialized on debug builds and paired 32-bit targets.
         */
        out.used_ |= (Reads(ins) | Bit(ins.left_) | Bit(ins.right_)) & ~defined;
        defined |= Writes(ins);
    }
}

}

#endif
