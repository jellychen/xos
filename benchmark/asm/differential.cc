/**
 * @file differential.cc
 * @brief Compares immutable compiled functions with independent C++ reference expressions.
 */

#include "asm/function.h"

#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace {

using namespace XOS::ASM;

/**
 * @brief Advances a deterministic input stream for reproducible failures.
 * @param state Nonzero generator state.
 * @return Next full-width bit pattern.
 */
Word Next(Word& state) noexcept {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

/**
 * @brief Checks concurrent calls with separate frames and one shared atomic counter.
 * @param level Policy for the shared compiled function.
 * @param scale Multiplier applied to the baseline iteration count.
 * @return True if all increments are visible and no frame leaked across threads.
 */
bool Concurrent(Optimization level, unsigned scale) {
    /*
     * All threads borrow the same mapping. Finish every call before releasing it.
     */
    constexpr Instruction kProgram[] = {
        {Opcode::ATOMIC_ADD64, 2, 0, 1},
        {Opcode::RETURN, 0, 2}
    };
    auto code      = CompileFunction(kProgram, level);
    auto increment = code.Entry<NativeFunction>();
    if (!increment) {
        return false;
    }
    alignas(16) Word         counter = 0;
    std::atomic<Word>        sum     = 0;
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 4; ++i) {
        workers.emplace_back([&] {
            /*
             * The observed old values must sum to the triangular number below.
             */
            Word total = 0;
            for (unsigned j = 0; j < 4096 * scale; ++j) {
                total += increment(reinterpret_cast<Word>(&counter), 1, 0, 0);
            }
            sum.fetch_add(total);
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    return counter == 16384 * scale && sum.load() == counter * (counter - 1) / 2;
}

/**
 * @brief Compares control flow, live writes and numeric results at one optimization level.
 * @param level Policy for every function compiled in this run.
 * @param repetitions Number of baseline input batches to check.
 * @return Zero for successful comparisons or the first failing case.
 */
int Verify(Optimization level, unsigned repetitions) {
    Function<Word(Word, Word, Word)> mix("return ((arg0+arg1)*arg2)^(arg0>>arg1);", level);
    Function<Word(Word, Word)>       branch(
        "if(arg0<arg1){return arg0+arg1;}else{return arg0-arg1;}", level);
    Function<std::int32_t(std::int32_t, std::int32_t)> signedMath("return arg0*arg1+arg0;", level);
    double                                             scale  = 0;
    double                                             output = 0;
    Function<double(double)>                           real(
        "output=arg0*scale;return output;",
        {Binding::Variable("scale", scale), Binding::Variable("output", output)},
        level);
    const auto alias = CompileFunction(
        {
            {Opcode::SUB, 1, 0, 1},
            {Opcode::RETURN, 0, 1}
    },
        level);
    const auto subtract = alias.Entry<NativeFunction>();
    if (!mix || !branch || !signedMath || !real || !subtract) {
        return 1;
    }
    Word state = 0x4d595df4d0f33173ULL;
    for (unsigned i = 0; i < 65536 * repetitions; ++i) {
        /*
         * Use modular arithmetic in the oracle to avoid signed overflow in the test.
         */
        const auto a = Next(state);
        const auto b = Next(state);
        const auto c = Next(state);
        if (mix(a, b, c) != (((a + b) * c) ^ (a >> (b & 63)))) {
            return 2;
        }
        if (branch(a, b) != (a < b ? a + b : a - b)) {
            return 3;
        }
        if (subtract(a, b, 0, 0) != a - b) {
            return 4;
        }
        if (signedMath(static_cast<std::int32_t>(a), static_cast<std::int32_t>(b)) !=
            static_cast<std::int32_t>(a * b + a)) {
            return 5;
        }
        scale            = static_cast<double>(static_cast<std::int32_t>(b)) / 256;
        const auto input = static_cast<double>(static_cast<std::int32_t>(c)) / 128;
        if (real(input) != input * scale || output != input * scale) {
            return 6;
        }
    }
    if (!Concurrent(level, repetitions)) {
        return 7;
    }
    return 0;
}

}

/**
 * @brief Repeats the independent reference workload for every optimization policy.
 * @param argc Argument count including the executable name.
 * @param argv Borrowed command-line arguments selecting the test mode.
 * @return Zero on success or an explicitly unavailable native backend.
 */
int main(int argc, char** argv) {
    const unsigned scale = argc == 2 && !std::strcmp(argv[1], "--stress") ? 100 : 1;
    if (IsCurrentSystemSupported() != XOS::SystemSupport::SUPPORTED) {
        std::puts("Native differential tests unavailable");
        return scale == 1 ? 0 : 1;
    }
    for (auto level :
         {Optimization::NONE,
          Optimization::FAST,
          Optimization::BALANCED,
          Optimization::AGGRESSIVE}) {
        const int result = Verify(level, scale);
        if (result) {
            std::fprintf(
                stderr, "Failure at level %u case %d\n", static_cast<unsigned>(level), result);
            return result;
        }
    }
    std::printf(
        "4 levels x %u differential checks and %u concurrent increments passed\n",
        327680 * scale,
        16384 * scale);
    return 0;
}
