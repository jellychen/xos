/**
 * @file packing.h
 * @brief Constructs scalar array expressions and checks the resulting packed code.
 */

#ifndef XOS_BENCHMARK_ASM_PACKING_H
#define XOS_BENCHMARK_ASM_PACKING_H

#include "asm/compiler.h"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace XOS::ASM::Benchmark {

/**
 * @brief Builds four independent scalar trees followed by a consecutive store chain.
 * @param op Modular binary operation on two 32-bit words.
 * @return Owned program taking source pointers, the destination pointer and a return value.
 */
[[nodiscard]] inline std::array<Instruction, 17> ScalarTrees(Opcode op) noexcept {
    using enum Opcode;
    std::array<Instruction, 17> program{};

    /*
     * Reuse the two load registers in each lane. The four scalar results
     * must remain disjoint until all memory reads have completed.
     */
    for (unsigned i = 0; i < 4; ++i) {
        const auto dest    = static_cast<std::uint8_t>(8 + i);
        program[3 * i]     = {LOAD32, 4, 0, 0, 4 * i};
        program[3 * i + 1] = {LOAD32, 5, 1, 0, 4 * i};
        program[3 * i + 2] = {op, dest, 4, 5};
        program[12 + i]    = {STORE32, 0, 2, dest, 4 * i};
    }
    program.back() = {RETURN, 0, 3};
    return program;
}

/**
 * @brief Verifies packing with overlapping byte ranges and unaligned output pointers.
 * @details The interpreter runs the original scalar operations on a private copy.
 * A packed result must preserve every byte outside the four destination words.
 */
inline void CheckPacking() {
    using enum Opcode;
    constexpr Opcode kOps[] = {ADD32, SUB32, MUL32, AND32, OR32, XOR32};
    for (auto op : kOps) {
        const auto source = ScalarTrees(op);
        const auto code   = CompileFunction(source, Optimization::AGGRESSIVE);
        const auto entry  = code.Entry<NativeFunction>();
        auto       copy   = source;
        const auto packed = OptimizeInPlace(copy, Optimization::AGGRESSIVE);
        if (!entry || packed.size() != 5 || packed[0].opcode_ != V_LOAD ||
            packed[1].opcode_ != V_LOAD || packed[3].opcode_ != V_STORE ||
            packed[4].opcode_ != RETURN) {
            std::fprintf(stderr, "Failed to pack opcode %u\n", unsigned(op));
            std::exit(1);
        }

        /*
         * Sweep the unaligned destination across both input arrays,
         * including bytes on opposite sides of the boundary between them.
         */
        for (unsigned offset = 0; offset <= 32; ++offset) {
            std::array<std::uint8_t, 64> actual{};
            for (unsigned i = 0; i < actual.size(); ++i) {
                actual[i] = static_cast<std::uint8_t>(i * 57 + offset * 3);
            }
            auto                      expected = actual;
            const auto                run      = reinterpret_cast<Word>(actual.data());
            const auto                ref      = reinterpret_cast<Word>(expected.data());
            const std::array<Word, 4> arguments{ref + 7, ref + 23, ref + offset, 0x9601};
            Word                      result = 0;
            if (Evaluate(source, arguments, result) != Status::READY ||
                entry(run + 7, run + 23, run + offset, 0x9601) != result || actual != expected) {
                std::fprintf(
                    stderr, "Packed memory mismatch op=%u offset=%u\n", unsigned(op), offset);
                std::exit(1);
            }
        }
    }
}

}

#endif
