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
    } else if (argc > 1 && argv[1][0] >= '1' && argv[1][0] <= '3') {
        level     = static_cast<Optimization>(std::atoi(argv[1]));
        source[0] = {CONSTANT, 4, 0, 0, 41};
        source[1] = {CONSTANT, 5, 0, 0, 1};
        source[2] = {ADD, 4, 4, 5};
        source[4] = {NOP};
    }

    /*
     * Keep this probe unoptimized. Every target must encode the operations
     * directly. Any helper call aborts the exporter. Compare all 64 bits,
     * including a low-word carry, borrow and upper-word truncation.
     */
    constexpr Word    kA = 0x12345678ffffffffULL, kB = 0x2345678900000003ULL;
    constexpr Word    kMix      = (((kA + kB) ^ kA) - kB) | (kA & kB);
    constexpr Word    kExpected = kMix ^ static_cast<std::uint32_t>((kA + kB) - kA);
    const Instruction integer[] = {
        {CONSTANT, 4, 0, 0, kA},
        {CONSTANT, 5, 0, 0, kB},
        {ADD, 6, 4, 5},
        {XOR, 6, 6, 4},
        {SUB, 6, 6, 5},
        {AND, 7, 4, 5},
        {OR, 6, 7, 6},
        {ADD32, 8, 4, 5},
        {SUB32, 8, 8, 4},
        {XOR, 6, 6, 8},
        {CONSTANT, 5, 0, 0, kExpected},
        {XOR, 6, 6, 5},
        {JUMP_NONZERO, 0, 6, 0, 9},
        {CONSTANT, 0, 0, 0, 42},
        {RETURN},
        {LABEL, 0, 0, 0, 9},
        {RETURN, 0, 63}
    };

    /*
     * Exercise high-word carry/borrow, both branch directions and a loop across
     * register joins. Keep the result observable even on 8-bit exit statuses.
     */
    constexpr Word    kIncrement = 0x2345678980000003ULL;
    constexpr Word    kSum       = kA + 3 * kIncrement;
    const Instruction loop[]     = {
        {CONSTANT, 0, 0, 0, kA},
        {CONSTANT, 1, 0, 0, kIncrement},
        {CONSTANT, 2, 0, 0, 3},
        {CONSTANT, 3, 0, 0, 1},
        {LABEL},
        {ADD, 0, 0, 1},
        {SUB, 2, 2, 3},
        {JUMP_NONZERO, 0, 2},
        {CONSTANT, 46, 0, 0, kSum},
        {XOR, 0, 0, 46},
        {JUMP_ZERO, 0, 0, 0, 1},
        {RETURN, 0, 2},
        {LABEL, 0, 0, 0, 1},
        {CONSTANT, 0, 0, 0, 42},
        {RETURN}
    };
    const bool                   testLoop = argc > 1 && argv[1][0] == 'l';
    std::span<const Instruction> program  = source;
    if (argc > 1 && argv[1][0] == 'i') {
        program = integer;
    } else if (testLoop) {
        program = loop;
    }
    std::unique_ptr<std::size_t[]> targets;
    Detail::Storage                storage;
    if (storage.Prepare(program, targets, level) != Status::READY) {
        return 4;
    }
#if defined(XOS_TEST_LEAF)
    if (testLoop) {
        std::uint8_t   scratch[512];
        Detail::Buffer leaf{scratch, sizeof(scratch)};
        if (!Detail::Leaf(leaf, program, targets.get())) {
            return 5;
        }
        return std::fwrite(scratch, 1, leaf.size_, stdout) == leaf.size_ ? 0 : 3;
    }
#endif
    std::size_t    offsets[std::size(integer)]{};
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
