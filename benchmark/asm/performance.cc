/**
 * @file performance.cc
 * @brief Measures compilation and repeated native calls separately for each policy.
 */

#include "asm/function.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace {

using namespace XOS::ASM;
using Clock = std::chrono::steady_clock;

/**
 * @brief Round count, dependent calls per sample and corresponding policy names.
 */
constexpr unsigned     kRounds   = 11;
constexpr unsigned     kCalls    = 10000000;
constexpr Optimization kLevels[] = {
    Optimization::NONE,
    Optimization::FAST,
    Optimization::BALANCED,
    Optimization::AGGRESSIVE};
constexpr const char* kNames[] = {"NONE", "FAST", "BALANCED", "AGGRESSIVE"};

/**
 * @brief Times validated programs with a fixed additive recurrence.
 * @param name Workload name.
 * @param program Unmodified original instructions for every compilation.
 * @param step Expected increment per call.
 * @param output Optional borrowed object written by each invocation.
 * @param second Second argument supplied on every call.
 * @param iterations Dependent calls per sample.
 * @return True when all executions return the expected values.
 */
bool Measure(
    const char*                  name,
    std::span<const Instruction> program,
    Word                         step,
    Word*                        output     = nullptr,
    Word                         second     = 1,
    unsigned                     iterations = kCalls) {
    /*
     * Keep four independent functions live. Rotate order across rounds to share drift.
     * The first round warms up each path and is excluded from the medians.
     */
    std::array<Code, 4> owners;
    double              compile[4][kRounds]{};
    double              execute[4][kRounds]{};
    for (unsigned round = 0; round <= kRounds; ++round) {
        for (unsigned index = 0; index < 4; ++index) {
            const unsigned tier      = (index + round) % 4;
            const auto     start     = Clock::now();
            auto           code      = CompileFunction(program, kLevels[tier]);
            const auto     published = Clock::now();
            owners[tier]             = std::move(code);
            const auto entry         = owners[tier].Entry<NativeFunction>();
            if (!entry) {
                return false;
            }

            /*
             * Accumulating a dependent result prevents removal or parallelization of calls.
             */
            Word value = 0;
            if (output) {
                *output = 0;
            }
            const auto begin = Clock::now();
            for (unsigned i = 0; i < iterations; ++i) {
                value = entry(value, second, 0, 0);
            }
            const auto end = Clock::now();
            if (value != step * iterations || (output && *output != value)) {
                return false;
            }
            if (round) {
                compile[tier][round - 1] =
                    std::chrono::duration<double, std::micro>(published - start).count();
                execute[tier][round - 1] =
                    std::chrono::duration<double, std::nano>(end - begin).count() / iterations;
            }
        }
    }

    /*
     * Report medians without imposing hardware-dependent thresholds on correctness tests.
     */
    for (unsigned tier = 0; tier < 4; ++tier) {
        std::sort(std::begin(compile[tier]), std::end(compile[tier]));
        std::sort(std::begin(execute[tier]), std::end(execute[tier]));
        std::printf(
            "%s %s %zu %.3f %.3f\n",
            name,
            kNames[tier],
            owners[tier].GetSize(),
            compile[tier][kRounds / 2],
            execute[tier][kRounds / 2]);
    }
    return true;
}

/**
 * @brief Measures the complete typed call through a six-argument capturing lambda.
 * @return True if all levels preserve the dependent checksum on every round.
 */
bool MeasureForwarding() {
    /*
     * The entry and the receiver are retained for the entire measurement. The
     * loop includes input preparation, generated code and the callback itself.
     */
    constexpr unsigned kIterations = 1000000;
    constexpr auto     kSource     = "return add(arg0,arg1,arg2,arg3,arg4,arg5);";
    const auto add = [offset = Word{1}](Word a, Word b, Word c, Word d, Word e, Word f) noexcept {
        return a + b + c + d + e + f + offset;
    };
    const auto binding      = Binding::Function("add", add);
    using Entry             = Function<Word(Word, Word, Word, Word, Word, Word)>;
    const Entry functions[] = {
        Entry(kSource, {binding}, kLevels[0]),
        Entry(kSource, {binding}, kLevels[1]),
        Entry(kSource, {binding}, kLevels[2]),
        Entry(kSource, {binding}, kLevels[3])};
    double timings[4][kRounds]{};
    for (unsigned round = 0; round <= kRounds; ++round) {
        for (unsigned index = 0; index < 4; ++index) {
            const unsigned tier = (index + round) % 4;
            const auto&    fn   = functions[tier];
            if (!fn) {
                return false;
            }
            Word       value = 0;
            const auto start = Clock::now();
            for (unsigned i = 0; i < kIterations; ++i) {
                value = fn(value, 1, 2, 3, 4, 5);
            }
            const auto end = Clock::now();
            if (value != 16 * kIterations) {
                return false;
            }
            if (round) {
                timings[tier][round - 1] =
                    std::chrono::duration<double, std::nano>(end - start).count() / kIterations;
            }
        }
    }

    /*
     * Report a separate series because this path also times the typed facade.
     */
    std::puts("typed_workload level call_ns");
    for (unsigned tier = 0; tier < 4; ++tier) {
        std::sort(std::begin(timings[tier]), std::end(timings[tier]));
        std::printf("host6 %s %.3f\n", kNames[tier], timings[tier][kRounds / 2]);
    }
    return true;
}

}

/**
 * @brief Runs the benchmark only on a native backend.
 * @return Zero on success, one on a mismatch or two if executable code is unavailable.
 */
int main() {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::SUPPORTED) {
        std::puts("UNSUPPORTED");
        return 2;
    }
    /*
     * Translation is outside the measurement. Each tier starts with identical IR.
     */
    Word      output = 0;
    Assembler host;
    host.Emit({Opcode::ADD, 0, 0, 1}).Write(output, 0).Return();
    const auto arithmetic = Translate("return arg0+(10+20)*2;");
    const auto branch     = Translate("if(0){return arg0+99;}return arg0+1;");
    const auto loop       = Translate("let s=arg0;while(arg1){s=s+arg1;arg1=arg1-1;}return s;");
    const auto real       = Translate("return u64(f64(arg0)*1.0+1.0);");
    std::puts("workload level bytes compile_us call_ns");
    return Measure("host", host.Instructions(), 1, &output) &&
                   Measure("arithmetic", arithmetic.Instructions(), 60) &&
                   Measure("branch", branch.Instructions(), 1) &&
                   Measure("loop16", loop.Instructions(), 136, nullptr, 16, 1000000) &&
                   Measure("float", real.Instructions(), 1, nullptr, 1, 2000000) &&
                   MeasureForwarding()
               ? 0
               : 1;
}
