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
 * @brief Finds argument spills and zero stores needed before the first possible read.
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
     * Track every frame home, including the four argument slots. A definition
     * on one predecessor cannot suppress an incoming value on another, so
     * discard definite writes at each possible branch target.
     */
    Word defined = 0;
    out.used_    = 0;
    out.locals_  = false;
    for (const auto& ins : program) {
        if (ins.opcode_ == Opcode::LABEL) {
            defined = 0;
        }
        if (ins.opcode_ == Opcode::LOCAL) {
            out.locals_ = true;
        }

        /*
         * Control transfers, moves and vector operations read only their
         * declared inputs. Scalar helpers may snapshot both operand fields
         * even when only one is consumed by the underlying arithmetic.
         */
        Word inputs = Reads(ins);
        if (ins.opcode_ > Opcode::MOVE && ins.opcode_ < Opcode::V_COPY) {
            inputs |= Bit(ins.left_) | Bit(ins.right_);
        }
        out.used_ |= inputs & ~defined;
        defined |= Writes(ins);
    }
}

}

#endif
