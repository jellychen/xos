/**
 * @file packed.cc
 * @brief Times equivalent four-word additions with scalar, packed and Clang-generated code.
 */

#include "packing.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace {

using namespace XOS::ASM;

/**
 * @brief Computes independent word sums using the same read-before-write alias contract.
 * @param a First readable 16-byte range.
 * @param b Second readable 16-byte range.
 * @param output Destination with room for 16 bytes, possibly overlapping the inputs.
 * @param value Unchanged fourth ABI argument.
 * @return The original fourth argument.
 */
Word Reference(Word a, Word b, Word output, Word value) {
    std::array<std::uint32_t, 4> left{}, right{};
    std::memcpy(left.data(), reinterpret_cast<const void*>(a), 16);
    std::memcpy(right.data(), reinterpret_cast<const void*>(b), 16);
    for (unsigned i = 0; i < 4; ++i) {
        left[i] += right[i];
    }
    std::memcpy(reinterpret_cast<void*>(output), left.data(), 16);
    return value;
}

/**
 * @brief Measures the loop-carried latency of an in-place array update.
 * @param fn Borrowed entry with the same signature as Reference.
 * @return Nanoseconds per verified call.
 */
[[nodiscard]] double Measure(NativeFunction* fn) {
    /*
     * Make every store visible to the following iteration. Check all
     * four final lanes and the ABI return value outside the timer.
     */
#if defined(XOS_ASM_GUEST_OPCODES)
    constexpr unsigned kBatch = 4096;
#else
    /*
     * Keep subnanosecond native calls in the timed loop long enough
     * to reduce the effect of scheduler and clock jitter.
     */
    constexpr unsigned kBatch = 1u << 24;
#endif
    alignas(16) std::array<std::uint32_t, 4>       value{1, 2, 3, 4};
    alignas(16) const std::array<std::uint32_t, 4> step{13, 17, 23, 31};
    const Word                                     a      = reinterpret_cast<Word>(value.data());
    const Word                                     b      = reinterpret_cast<Word>(step.data());
    Word                                           digest = 0;
    const auto                                     start  = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < kBatch; ++i) {
        digest = fn(a, b, a, digest + 1);
    }
    const auto end = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 4; ++i) {
        if (value[i] != i + 1 + kBatch * step[i] || digest != kBatch) {
            std::abort();
        }
    }
    return std::chrono::duration<double, std::nano>(end - start).count() / kBatch;
}

}

/**
 * @brief Rotates execution order across nine rounds after an untimed warm-up.
 * @return Zero when all programs produced the expected results.
 */
int main() {
    Benchmark::CheckPacking();
    const auto program                   = Benchmark::ScalarTrees(Opcode::ADD32);
    const auto scalar                    = CompileFunction(program, Optimization::BALANCED);
    const auto packed                    = CompileFunction(program, Optimization::AGGRESSIVE);
    NativeFunction* volatile functions[] = {
        scalar.Entry<NativeFunction>(), packed.Entry<NativeFunction>(), Reference};
    if (!functions[0] || !functions[1]) {
        return 1;
    }

    /*
     * A volatile entry pointer keeps the reference behind the same
     * indirect call as the two JIT implementations.
     */
    std::array<double, 9> samples[3]{};
    for (unsigned round = 0; round <= 9; ++round) {
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned side = (round + i) % 3;
            const double   time = Measure(functions[side]);
            if (round) {
                samples[side][round - 1] = time;
            }
        }
    }
    for (auto& series : samples) {
        std::sort(series.begin(), series.end());
    }
    std::printf(
        "scalar_bytes=%zu packed_bytes=%zu scalar_ns=%.4f packed_ns=%.4f clang_ns=%.4f\n",
        scalar.GetSize(),
        packed.GetSize(),
        samples[0][4],
        samples[1][4],
        samples[2][4]);
}
