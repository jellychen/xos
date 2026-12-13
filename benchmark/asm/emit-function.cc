/**
 * @file emit-function.cc
 * @brief Exports a native branch program for execution under Linux user-mode emulators.
 */

#include "asm/compiler.h"
#include "asm/opt/frame.h"
#include "asm/opt/storage.h"

#include <cstdio>
#include <cstdlib>

namespace XOS::ASM::Detail {

/**
 * @brief Binds the guest-only ABI probe at a fixed address in the test ELF.
 * @param opcode Operation requiring a host helper.
 * @return Guest helper address, with a Thumb tag when required.
 */
Operation* Resolve(Opcode opcode) noexcept {
    if (opcode == Opcode::POPCOUNT) {
#if defined(XOS_TEST_THUMB)
        return reinterpret_cast<Operation*>(0x403001);
#else
        return reinterpret_cast<Operation*>(0x403000);
#endif
    }
    std::fprintf(stderr, "Unexpected helper %u\n", static_cast<unsigned>(opcode));
    std::abort();
}

}

/**
 * @brief Checks the frame and both branch directions without depending on an external runtime.
 * @param argc Optional probe or optimization level argument.
 * @param argv Select the ABI probe or an integer policy from one to three.
 * @return Zero when the native bytes were written.
 */
int main(int argc, char** argv) {
    using namespace XOS::ASM;
    using enum Opcode;
    /*
     * A false branch must skip the early return, a true branch must skip the trap
     * result and the final return must preserve the materialized low byte.
     */
    Instruction source[] = {
        {CONSTANT, 4, 0, 0, 0x123456789abcde2aULL},
        {CONSTANT, 5, 0, 0, 1},
        {JUMP_ZERO, 0, 5, 0, 7},
        {JUMP_NONZERO, 0, 5, 0, 5},
        {RETURN, 0, 63},
        {LABEL, 0, 0, 0, 5},
        {MOVE, 6, 4},
        {JUMP_ZERO, 0, 63, 0, 8},
        {LABEL, 0, 0, 0, 7},
        {RETURN, 0, 5},
        {LABEL, 0, 0, 0, 8},
        {RETURN, 0, 6}
    };
    /*
     * The guest helper writes its literal to slot two. The optimizer probe must fold
     * ADD before emission since no arithmetic helper is linked into this tiny ELF.
     */
    Optimization level = Optimization::NONE;
    if (argc > 1 && argv[1][0] == 'p') {
        source[6]  = {POPCOUNT, 2, 0, 0, 42};
        source[11] = {RETURN, 0, 2};
    } else if (argc > 1) {
        level     = static_cast<Optimization>(std::atoi(argv[1]));
        source[0] = {CONSTANT, 4, 0, 0, 41};
        source[1] = {CONSTANT, 5, 0, 0, 1};
        source[2] = {ADD, 4, 4, 5};
        source[4] = {NOP};
    }
    std::span<const Instruction>   program = source;
    std::unique_ptr<std::size_t[]> targets;
    Detail::Storage                storage;
    if (storage.Prepare(program, targets, level) != Status::READY) {
        return 4;
    }
    std::size_t    offsets[std::size(source)]{};
    Detail::Buffer layout;
    Detail::AnalyzeFrame(layout, program, level);
    Detail::Enter(layout);
    for (unsigned i = 0; i < program.size(); ++i) {
        offsets[i] = layout.size_;
        Detail::Emit(layout, program[i], 0);
    }

    /*
     * Preserve instruction sizes across layout and final emission.
     */
    std::uint8_t   bytes[4096];
    Detail::Buffer out{bytes, sizeof(bytes)};
    Detail::AnalyzeFrame(out, program, level);
    Detail::Enter(out);
    for (unsigned i = 0; i < program.size(); ++i) {
        if (out.size_ != offsets[i]) {
            return 1;
        }
        Detail::Emit(out, program[i], targets ? offsets[targets[i]] : 0);
    }
    if (out.size_ != layout.size_ || out.size_ > sizeof(bytes)) {
        return 2;
    }
    return std::fwrite(bytes, 1, out.size_, stdout) == out.size_ ? 0 : 3;
}
