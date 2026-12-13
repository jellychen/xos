/**
 * @file optimization.cc
 * @brief Checks optimizer invariants and compares every tier to the original evaluator.
 */

#include "asm/function.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {

using namespace XOS::ASM;
using enum Opcode;

/**
 * @brief Policies in order of increasing compile-time work.
 */
constexpr Optimization kLevels[] = {
    Optimization::NONE,
    Optimization::FAST,
    Optimization::BALANCED,
    Optimization::AGGRESSIVE};

/**
 * @brief Prints the failing source line and deterministic reproduction parameters.
 * @param valid Required predicate.
 * @param line Check location.
 * @param level Active optimization policy.
 * @param seed Initial generator state of the failing function.
 */
void Check(bool valid, int line, Optimization level = Optimization::NONE, Word seed = 0) {
    if (!valid) {
        std::fprintf(
            stderr,
            "Optimization failure at %d level %u seed %llu\n",
            line,
            static_cast<unsigned>(level),
            static_cast<unsigned long long>(seed));
        std::exit(1);
    }
}

/**
 * @brief Compares operands without inspecting structure padding.
 * @param a Original instruction.
 * @param b Instruction after compilation.
 * @return True when the caller's input is intact.
 */
bool Same(const Instruction& a, const Instruction& b) noexcept {
    return a.opcode_ == b.opcode_ && a.destination_ == b.destination_ && a.left_ == b.left_ &&
           a.right_ == b.right_ && a.value_ == b.value_;
}

/**
 * @brief Proves that the levels actually change the intermediate representation.
 */
void Structure() {
    constexpr Instruction kInput[] = {
        {NOP},
        {CONSTANT, 58, 0, 0, 10},
        {CONSTANT, 59, 0, 0, 20},
        {ADD, 60, 58, 59},
        {CONSTANT, 61, 0, 0, 2},
        {MUL, 62, 60, 61},
        {RETURN, 0, 62}
    };
    auto copy = std::to_array(kInput);
    Check(
        OptimizeInPlace(copy).size() == copy.size() &&
            std::equal(copy.begin(), copy.end(), kInput, Same),
        __LINE__);
    const auto fast = OptimizeInPlace(copy, Optimization::FAST);
    Check(
        fast.size() == 2 && fast[0].opcode_ == CONSTANT && fast[0].value_ == 60 &&
            fast[0].destination_ == 62,
        __LINE__);
    const auto balanced = OptimizeInPlace(fast, Optimization::BALANCED);
    Check(
        balanced.size() == 2 && balanced[0].opcode_ == CONSTANT && balanced[0].value_ == 60 &&
            balanced[0].destination_ < 6 && balanced[1].left_ == balanced[0].destination_,
        __LINE__);

    /*
     * The repeated product survives local copy elimination. Expression reuse must remove
     * exactly one multiply when both operands are unchanged.
     */
    Instruction expressions[] = {
        {MUL, 8, 0, 1},
        {MUL, 9, 0, 1},
        {ADD, 10, 8, 9},
        {RETURN, 0, 10}
    };
    const auto local = OptimizeInPlace(expressions, Optimization::BALANCED);
    Check(local.size() == 4, __LINE__);
    const auto full = OptimizeInPlace(local, Optimization::AGGRESSIVE);
    Check(full.size() == 3 && full.front().opcode_ == MUL && full[1].opcode_ == ADD, __LINE__);

    /*
     * Never erase bad operands in unreachable code, nor partially rewrite failed input.
     */
    constexpr Instruction kBad[] = {
        {NOP},
        {RETURN},
        {MOVE, 64, 0},
        {RETURN}
    };
    for (const auto level : kLevels) {
        auto bad = std::to_array(kBad);
        Check(
            OptimizeInPlace(bad, level).empty() && std::equal(bad.begin(), bad.end(), kBad, Same) &&
                CompileFunction(bad, level).GetStatus() == Status::INVALID_ARGUMENT,
            __LINE__,
            level);
    }
    constexpr auto kInvalid = static_cast<Optimization>(255);
    Check(
        CompileFunction(kInput, kInvalid).GetStatus() == Status::INVALID_ARGUMENT &&
            OptimizeInPlace(copy, kInvalid).empty(),
        __LINE__);
    Instruction infinite[] = {{LABEL}, {JUMP}, {RETURN}};
    const auto  loop       = OptimizeInPlace(infinite, Optimization::AGGRESSIVE);
    Check(loop.size() == 3 && loop[1].opcode_ == JUMP && loop.back().opcode_ == RETURN, __LINE__);
}

/**
 * @brief Tracks externally observable operations that must remain ordered.
 */
Word calls = 0;

/**
 * @brief Increments an externally visible sequence number.
 * @param input Previous value read by generated code.
 * @return Input combined with the current call count.
 */
Word Tick(Word input) noexcept {
    return input + ++calls;
}

/**
 * @brief Tests callback order, external state, floating bits and optimized source entry points.
 * @param native Whether the native path must execute.
 */
void Effects(bool native) {
    for (auto level : kLevels) {
        Word output = 0;
        calls       = 0;
        Assembler program;
        program.Read(0, calls)
            .Call<&Tick>(0)
            .Read(1, calls)
            .Emit({ADD, 0, 0, 1})
            .Write(output, 0)
            .Call<&Tick>(2)
            .Return(0);
        std::array<Instruction, 64> copy{};
        const auto                  source = program.Instructions();
        std::copy(source.begin(), source.end(), copy.begin());
        const auto view   = OptimizeInPlace(std::span(copy).first(source.size()), level);
        Word       result = 0;
        Check(
            calls == 0 && output == 0 && Evaluate(view, {}, result) == Status::READY &&
                result == 2 && calls == 2 && output == 2,
            __LINE__,
            level);
        const Function<Word()> run(program, level);
        Check(calls == 2 && output == 2, __LINE__, level);
        if (native) {
            Check(run && run() == 8 && calls == 4 && output == 8, __LINE__, level);
            Check(run() == 14 && calls == 6 && output == 14, __LINE__, level);
        }

        /*
         * A floating division and a dead atomic return still carry observable effects.
         */
        alignas(16) Word counter   = 0;
        Instruction      effects[] = {
            {CONSTANT, 5, 0, 0, ToWord(1.0)},
            {F64_DIV, 6, 5, 4},
            {CONSTANT, 8, 0, 0, reinterpret_cast<Word>(&counter)},
            {CONSTANT, 9, 0, 0, 1},
            {ATOMIC_ADD64, 10, 8, 9},
            {FENCE},
            {RETURN, 0, 1}
        };
        const auto ir = OptimizeInPlace(effects, level);
        Check(
            ir.size() == 7 && ir[1].opcode_ == F64_DIV && ir[4].opcode_ == ATOMIC_ADD64 &&
                ir[5].opcode_ == FENCE && !counter,
            __LINE__,
            level);
        if (native) {
            const auto code  = CompileFunction(ir, level);
            const auto entry = code.Entry<NativeFunction>();
            Check(entry && entry(0, 42, 0, 0) == 42 && counter == 1, __LINE__, level);
        }

        /*
         * Exercise every public source compilation form and both sides of a loop.
         */
        Function<Word(Word)> sum("let n=0;while(arg0){n=n+arg0;arg0=arg0-1;}return n;", level);
        Function<Word(Word)> bound("x=x+arg0;return x;", {Binding::Variable("x", output)}, level);
        const auto           translated = Translate("return arg0+2*3;");
        const auto           compiled   = translated.Compile(level);
        const auto           direct     = Compile("return arg0+2*3;", level);
        const auto withBindings = Compile("return x;", {Binding::Variable("x", output)}, level);
        if (native) {
            Check(sum && sum(0) == 0 && sum(100) == 5050, __LINE__, level);
            Check(bound && bound(28) == 42 && output == 42, __LINE__, level);
            for (const auto* owner : {&compiled, &direct, &withBindings}) {
                const auto entry = owner->Entry<NativeFunction>();
                Check(entry && entry(36, 0, 0, 0) == 42, __LINE__, level);
            }
        } else {
            Check(
                !run && !bound && !sum && direct.GetStatus() == Status::UNSUPPORTED,
                __LINE__,
                level);
        }
    }
}

/**
 * @brief Generates a deterministic full-width word.
 * @param state Nonzero generator state.
 * @return Next bit pattern.
 */
Word Next(Word& state) noexcept {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

/**
 * @brief Compares random programs to the unoptimized evaluator across all four policies.
 * @param native Require generated functions in addition to portable comparisons.
 */
void RandomPrograms(bool native) {
    /*
     * Each function combines constants, unknown inputs, overlapping destinations and high
     * registers. Odd cases include a diamond and a bounded back edge with a private counter.
     */
    constexpr Opcode kOps[] = {
        ADD,    SUB,    MUL,      UDIV,      SDIV,    UREM,      SREM,
        NEG,    SHL,    LSHR,     ASHR,      ROTR,    ROTL,      AND,
        OR,     XOR,    NOT,      CLZ,       CTZ,     POPCOUNT,  REVERSE,
        EQ,     NE,     SLT,      ULT,       MIN,     MAX,       FUNNEL_LEFT,
        ADD32,  SUB32,  MUL32,    SHL32,     SDIV32,  UREM32,    FUNNEL_RIGHT32,
        ZEXT32, SEXT16, MUL_HIGH, SMUL_HIGH, MUL_ADD, MUL_ADD32, ADD_OVERFLOW,
        SELECT, MOVE,   MOVE,     CONSTANT,  CONSTANT};
    constexpr Word         kEdges[] = {0, 1, 2, 8, 32, 63, 64, ~Word{0}, Word{1} << 63, 0xffffffff};
    constexpr std::uint8_t kRegs[]  = {0, 1, 4, 5, 6, 7, 8, 9, 12, 32, 59, 60, 61, 62, 63};
    Word                   state    = 0x93c467e37db0c131ULL;
    for (unsigned trial = 0; trial < 1024; ++trial) {
        const Word     seed = state;
        Assembler<128> function;
        const bool     loop = trial % 2;
        if (loop) {
            function.Emit({CONSTANT, 2, 0, 0, 1}).Emit({CONSTANT, 3, 0, 0, 3}).Emit({LABEL});
        }
        const unsigned count = trial % 3 == 0 ? 72 : 24;
        for (unsigned i = 0; i < count; ++i) {
            if (loop && i == 5) {
                function.Emit({JUMP_ZERO, 0, 1, 0, 19});
            }
            if (loop && i == 10) {
                function.Emit({JUMP, 0, 0, 0, 20}).Emit({LABEL, 0, 0, 0, 19});
            }
            if (loop && i == 15) {
                function.Emit({LABEL, 0, 0, 0, 20});
            }
            const auto op    = kOps[Next(state) % std::size(kOps)];
            const auto d     = kRegs[Next(state) % std::size(kRegs)];
            const auto a     = kRegs[Next(state) % std::size(kRegs)];
            const auto b     = kRegs[Next(state) % std::size(kRegs)];
            const Word value = i % 2 ? Next(state) : kEdges[Next(state) % std::size(kEdges)];
            function.Emit({op, d, a, b, value});
        }
        if (loop) {
            function.Emit({SUB, 3, 3, 2}).Emit({JUMP_NONZERO, 0, 3});
        }
        for (auto reg : kRegs) {
            if (reg) {
                function.Emit({ADD, 0, 0, reg});
            }
        }
        function.Return();
        const auto                         original = function.Instructions();
        std::array<Instruction, 128>       copy{};
        std::array<std::array<Word, 4>, 8> args{};
        std::array<Word, 8>                expected{};
        for (unsigned i = 0; i < args.size(); ++i) {
            args[i] = {Next(state), i % 2 ? Next(state) : 0, Next(state), Next(state)};
            Check(Evaluate(original, args[i], expected[i]) == Status::READY, __LINE__);
        }
        for (auto level : kLevels) {
            std::copy(original.begin(), original.end(), copy.begin());
            const auto code = CompileFunction(original, level);
            Check(
                std::equal(original.begin(), original.end(), copy.begin(), Same),
                __LINE__,
                level,
                seed);
            const auto optimized = OptimizeInPlace(std::span(copy).first(original.size()), level);
            const auto entry     = code.Entry<NativeFunction>();
            Check(!optimized.empty() && (!native || entry), __LINE__, level, seed);
            for (unsigned i = 0; i < args.size(); ++i) {
                const auto& input  = args[i];
                Word        result = 0;
                Check(
                    Evaluate(optimized, input, result) == Status::READY && result == expected[i],
                    __LINE__,
                    level,
                    seed);
                if (native) {
                    Check(
                        entry(input[0], input[1], input[2], input[3]) == expected[i],
                        __LINE__,
                        level,
                        seed);
                }
            }
        }
    }
}

}

/**
 * @brief Exercises both the disabled path and each enabled level.
 * @param argc Extra argument requests mandatory native execution.
 * @param argv Unused argument values.
 * @return Zero after all structural, effect and randomized checks pass.
 */
int main(int argc, [[maybe_unused]] char** argv) {
    const bool native = CompileFunction({{RETURN}}).GetStatus() == Status::READY;
    Check(native || argc == 1, __LINE__);
    Structure();
    Effects(native);
    RandomPrograms(native);
    std::puts("1024 programs x 8 inputs x 4 levels checked");
}
