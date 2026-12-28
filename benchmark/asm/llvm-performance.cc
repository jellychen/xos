/**
 * @file llvm-performance.cc
 * @brief Compare hot JIT entries with independently compiled Clang -O3 functions.
 */

#include "asm/compiler.h"

#if defined(XOS_BENCH_SPARC)
#include "asm/opt/storage.h"
#if XOS_BENCH_SPARC == 32
#include "asm/arch/sparc32/function.h"
#else
#include "asm/arch/sparc64/function.h"
#endif
#include "asm/arch/integer-leaf.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>

#ifndef XOS_ASM_STRESS
#define XOS_ASM_STRESS 1
#endif

namespace {
using namespace XOS::ASM;
using enum Opcode;
using Clock = std::chrono::steady_clock;

/**
 * @brief Mix both halves using modular arithmetic and overlapping destinations.
 * @param x Initial accumulator word.
 * @param y Second input word.
 * @param mask Bits toggled after addition.
 * @param bias Unsigned subtraction and mask operand.
 * @return Wrapped result of the combined integer expression.
 */
Word Mix(Word x, Word y, Word mask, Word bias) {
    return (((x + y) ^ mask) - bias) | (x & bias);
}

/**
 * @brief A data-dependent recurrence with a runtime iteration count.
 * @param x Initial accumulator word.
 * @param y Second input word.
 * @param mask Bits toggled after addition.
 * @param n Positive iteration count.
 * @return Accumulator after the last iteration.
 */
Word Recurrence(Word x, Word y, Word mask, Word n) {
    do {
        x = (x + y) ^ mask;
        y = (y - mask) | x;
    } while (--n);
    return x;
}

/**
 * @brief Prepare and verify identical dependent calls through both indirect entries.
 * @param name Kernel label printed with the result.
 * @param program Validated instruction sequence borrowed for this call.
 * @param reference Independently compiled reference entry.
 * @param fourth Fourth ABI argument used in timed calls.
 * @param count Number of calls per round at unit scale.
 * @param scale Multiplier applied to the baseline iteration count.
 * @return True when compilation and every result comparison succeed.
 */
bool Measure(
    const char*                  name,
    std::span<const Instruction> program,
    NativeFunction*              reference,
    Word                         fourth,
    unsigned                     count,
    unsigned                     scale) {
    count *= scale;
    const auto start   = Clock::now();
    const auto code    = CompileFunction(program, Optimization::AGGRESSIVE);
    const auto compile = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    NativeFunction* volatile entries[] = {code.Entry<NativeFunction>(), reference};
    if (!entries[0]) {
        return false;
    }
    constexpr Word kY    = 0x76543210ffffffffULL;
    constexpr Word kMask = 0xab34567812345678ULL;
    for (Word i = 0; i < 128 * scale; ++i) {
        const Word a = i * kMask;
        const Word n = 1 + i % 33;
        if (entries[0](a, kY + i, kMask - i, n) != entries[1](a, kY + i, kMask - i, n)) {
            return false;
        }
    }
    constexpr unsigned          kRounds = 7;
    std::array<double, kRounds> elapsed[2]{};
    Word                        expected = 0;
    for (unsigned round = 0; round <= kRounds; ++round) {
        for (unsigned index = 0; index < 2; ++index) {
            const unsigned side   = (round + index) % 2;
            const auto     entry  = entries[side];
            Word           result = 0xaaaaaaaa55555555ULL;
            const auto     begin  = Clock::now();
            for (unsigned i = 0; i < count; ++i) {
                result = entry(result, kY, kMask, fourth);
            }
            const auto end = Clock::now();
            if (!round && !index) {
                expected = result;
            }
            if (result != expected) {
                return false;
            }
            if (round) {
                elapsed[side][round - 1] =
                    std::chrono::duration<double, std::nano>(end - begin).count() / count;
            }
        }
    }
    for (auto& times : elapsed) {
        std::sort(times.begin(), times.end());
    }
    const double jit = elapsed[0][kRounds / 2], llvm = elapsed[1][kRounds / 2];
    std::printf(
        "%s bytes=%zu compile_us=%.2f asm_ns=%.3f llvm_ns=%.3f ratio=%.3f result=%016llx\n",
        name,
        code.GetSize(),
        compile,
        jit,
        llvm,
        jit / llvm,
        static_cast<unsigned long long>(expected));
    return true;
}
}

/**
 * @brief Runs the selected correctness and timing probes.
 * @param argc Argument count including the executable name.
 * @param argv Borrowed command-line arguments selecting the test mode.
 * @return Zero on success or a nonzero test failure status.
 */
int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    constexpr Instruction kMix[] = {
        {ADD, 4, 0, 1},
        {XOR, 4, 4, 2},
        {SUB, 4, 4, 3},
        {AND, 5, 0, 3},
        {OR, 0, 4, 5},
        {RETURN}
    };
    constexpr Instruction kLoop[] = {
        {LABEL},
        {ADD, 0, 0, 1},
        {XOR, 0, 0, 2},
        {SUB, 1, 1, 2},
        {OR, 1, 1, 0},
        {CONSTANT, 4, 0, 0, 1},
        {SUB, 3, 3, 4},
        {JUMP_NONZERO, 0, 3},
        {RETURN}
    };
#if defined(XOS_BENCH_SPARC)
    /*
     * Export the same optimized leaf for a guest without a static C++ runtime.
     */
    std::span<const Instruction> program = kLoop;
    if (argc == 1) {
        program = kMix;
    }
    std::unique_ptr<std::size_t[]> targets;
    Detail::Storage                storage;
    std::uint8_t                   bytes[512];
    Detail::Buffer                 out{bytes, sizeof(bytes)};
    if (storage.Prepare(program, targets, Optimization::AGGRESSIVE) != Status::READY ||
        !Detail::Leaf(out, program, targets.get())) {
        return 1;
    }
    return std::fwrite(bytes, 1, out.size_, stdout) == out.size_ ? 0 : 1;
#else
    const unsigned scale = argc == 2 && !std::strcmp(argv[1], "--stress") ? 100 : XOS_ASM_STRESS;
    std::printf("scale=%u checks=%u rounds=7 + warmup\n", scale, 128 * scale);
    if (!Measure("mix", kMix, Mix, 0x4321000000000003ULL, 32768, scale) ||
        !Measure("loop", kLoop, Recurrence, 16, 4096, scale)) {
        std::puts("Unavailable native entry or result mismatch");
        return 1;
    }
#endif
}
