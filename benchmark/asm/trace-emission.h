/**
 * @file trace-emission.h
 * @brief Counts static helper call sites without instrumenting the timed machine code.
 */

#ifndef XOS_BENCHMARK_ASM_TRACE_EMISSION_H
#define XOS_BENCHMARK_ASM_TRACE_EMISSION_H

#include "asm/compiler.h"
#include "asm/arch/function.h"
#include "asm/opt/frame.h"
#include "asm/opt/storage.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <span>

namespace XOS::ASM::Benchmark {

/**
 * @brief Repeats the compiler's layout pass and checks the actual code size.
 * @param program Original source borrowed for this call.
 * @param size Bytes in the published aggressive entry.
 * @return Number of instructions lowered to calls into the operation table.
 * @details Explicit calls requested by the program are excluded. A discrepancy
 * between the measured entry and the diagnostic layout terminates the benchmark.
 */
[[nodiscard]] inline unsigned CountHelpers(std::span<const Instruction> program, std::size_t size) {
#if defined(XOS_ASM_NATIVE_FUNCTION)
    /*
     * Retain both the rewritten instruction buffer and the jump table through
     * the dry run. A successful register leaf has no calls into the table.
     */
    constexpr auto                 kLevel = Optimization::AGGRESSIVE;
    Detail::Storage                storage;
    std::unique_ptr<std::size_t[]> targets;
    if (storage.Prepare(program, targets, kLevel) != Status::READY) {
        std::abort();
    }
#if defined(XOS_ASM_LEAF)
    std::uint8_t   bytes[512];
    Detail::Buffer leaf{bytes, sizeof(bytes)};
    if (Detail::Leaf(leaf, program, targets.get()) && leaf.size_ <= sizeof(bytes)) {
        if (size != leaf.size_) {
            std::abort();
        }
        return 0;
    }
#endif

    /*
     * All frame branch encodings have fixed sizes. The zero placeholder
     * matches the layout pass in CompileFunction before relocation.
     */
    Detail::Buffer layout;
    Detail::AnalyzeFrame(layout, program, kLevel);
    Detail::Enter(layout);
    for (const auto& ins : program) {
        Detail::Emit(layout, ins, 0);
    }
    if (layout.size_ != size) {
        std::fprintf(stderr, "Diagnostic layout differs from the published entry\n");
        std::abort();
    }
    return layout.helper_calls_;
#else
    static_cast<void>(program);
    static_cast<void>(size);
    std::abort();
#endif
}

}

#endif
