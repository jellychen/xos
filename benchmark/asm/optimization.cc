/**
 * @file optimization.cc
 * @brief Checks optimizer invariants and compares every tier to the original evaluator.
 */

#include "asm/function.h"
#include "packing.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
 * @brief Verifies the lifetime and alias conditions for memory and vector rewrites.
 * @param native True when generated functions can execute on this host.
 */
void MemoryRewrites(bool native) {
    constexpr auto kLevel  = Optimization::AGGRESSIVE;
    constexpr Word kLayout = VectorLayout(16, 4);

    /*
     * Two local pointers see the same high half. The unread low half
     * must still start at zero after promotion to virtual registers.
     */
    Instruction local[] = {
        {LOCAL, 4, 0, 0, 16},
        {LOCAL, 5, 0, 0, 24},
        {STORE64, 0, 5, 0},
        {V_LOAD, 8, 4, 0, kLayout},
        {ADD, 10, 8, 9},
        {RETURN, 0, 10}
    };
    const auto                code  = CompileFunction(local, kLevel);
    const auto                view  = OptimizeInPlace(local, kLevel);
    const auto                entry = code.Entry<NativeFunction>();
    Word                      value = 0;
    const std::array<Word, 4> args{0x123456789abcdef0ULL};
    Check(
        std::none_of(
            view.begin(),
            view.end(),
            [](const auto& ins) {
                return ins.opcode_ == LOCAL || ins.opcode_ == STORE64 || ins.opcode_ == V_LOAD;
            }),
        __LINE__);
    Check(Evaluate(view, args, value) == Status::READY && value == args[0], __LINE__);
    Check(!native || (entry && entry(args[0], 0, 0, 0) == args[0]), __LINE__);

    Instruction escape[] = {
        {LOCAL, 4},
        {STORE64, 0, 4, 1},
        {RETURN, 0, 4}
    };
    const auto retained = OptimizeInPlace(escape, kLevel);
    Check(!retained.empty() && retained.front().opcode_ == LOCAL, __LINE__);

    /*
     * The second pointer may alias the first even though the registers
     * differ. An intervening fence or a killed store operand also bars reuse.
     */
    constexpr Instruction kBarriers[] = {
        {STORE64, 0, 2, 3},
        {FENCE},
        {ADD, 1, 1, 3},
        {MOVE, 0, 2}
    };
    for (const auto& barrier : kBarriers) {
        Instruction program[] = {
            {STORE64, 0, 0, 1},
            barrier, {LOAD64, 4, 0},
            {RETURN, 0, 4}
        };
        const auto run = CompileFunction(program, kLevel);
        const auto fn  = run.Entry<NativeFunction>();
        const auto ir  = OptimizeInPlace(program, kLevel);
        Check(
            std::any_of(
                ir.begin(), ir.end(), [](const auto& ins) { return ins.opcode_ == LOAD64; }),
            __LINE__);
        Word       x = 0, y = 37;
        const auto ptr      = reinterpret_cast<Word>(&x);
        const auto other    = barrier.opcode_ == MOVE ? reinterpret_cast<Word>(&y) : ptr;
        const Word expected = barrier.opcode_ == MOVE ? 37 : barrier.opcode_ == STORE64 ? 19 : 11;
        Check(!native || (fn && fn(ptr, 11, other, 19) == expected), __LINE__);
    }
    Instruction sign[] = {
        {STORE8, 0, 0, 1, 2},
        {LOAD_S8, 4, 0, 0, 2},
        {RETURN, 0, 4}
    };
    const auto forward = OptimizeInPlace(sign, kLevel);
    Check(forward.size() == 3 && forward[1].opcode_ == SEXT8, __LINE__);

    /*
     * An exposed scalar result, a store before the final read, or a
     * nonconsecutive offset invalidates the proposed four-lane bundle.
     */
    for (unsigned i = 0; i < 3; ++i) {
        auto trees = Benchmark::ScalarTrees(ADD32);
        if (!i) {
            trees.back().left_ = 8;
        } else if (i == 1) {
            std::swap(trees[9], trees[12]);
        } else {
            trees[12].value_ = 20;
        }
        const auto scalar = OptimizeInPlace(trees, kLevel);
        Check(
            std::none_of(
                scalar.begin(),
                scalar.end(),
                [](const auto& ins) { return ins.opcode_ >= V_COPY; }),
            __LINE__);
    }
    if (native) {
        Benchmark::CheckPacking();
    }
}

/**
 * @brief Exercises aliased implicit registers, carry chains and signed extrema.
 * @details Inputs two and three occupy RDX and RCX in the AMD64 System V ABI.
 * Both must remain live when division or a variable shift borrows a register.
 */
void RegisterAliases() {
    constexpr Word kInputs[] = {
        0,
        1,
        ~Word{0},
        Word{1} << 63,
        0x80000000,
        0x100000000,
        0x7fffffffffffffff,
        0xffffffffffffffe1,
        0x7ff8000000000001};
    constexpr Opcode kOps[] = {UDIV,
                               UREM,
                               SDIV,
                               SREM,
                               UDIV32,
                               UREM32,
                               SDIV32,
                               SREM32,
                               MUL_HIGH,
                               SMUL_HIGH,
                               ADD_OVERFLOW,
                               SUB_OVERFLOW,
                               MUL_OVERFLOW,
                               ADD_OVERFLOW32,
                               SUB_OVERFLOW32,
                               MUL_OVERFLOW32,
                               ADC,
                               SBB,
                               ADC32,
                               SBB32,
                               SHL,
                               LSHR,
                               ASHR,
                               ROTL,
                               ROTR,
                               F32_MIN,
                               F32_MAX,
                               F64_MIN,
                               F64_MAX};
    for (const auto op : kOps) {
        for (const std::uint8_t dest : {2, 3, 4}) {
            const Instruction program[] = {
                {MOVE, 63, 0},
                {op, dest, 3, 2},
                {XOR, 5, 2, 3},
                {ADD, 6, 5, dest},
                {XOR, 7, 6, 63},
                {RETURN, 0, 7}
            };
            for (const auto level : kLevels) {
                const auto code  = CompileFunction(program, level);
                const auto entry = code.Entry<NativeFunction>();
                Check(entry != nullptr, __LINE__, level, unsigned(op));
                for (const auto a : kInputs) {
                    for (const auto b : kInputs) {
                        const std::array<Word, 4> args{a ^ b, 0, b, a};
                        Word                      expected = 0;
                        Check(
                            Evaluate(program, args, expected) == Status::READY &&
                                entry(args[0], 0, b, a) == expected,
                            __LINE__,
                            level,
                            unsigned(op));
                    }
                }
            }
        }
    }
}

/**
 * @brief Checks saturation and rounding at the boundaries of all integer destinations.
 * @details Include both neighbors of each representable threshold and NaN in both precisions.
 * The interpreter handles out-of-domain values without undefined C++ casts.
 */
void ConversionEdges() {
    constexpr Opcode kOps[] = {
        F32_TO_S32,
        F32_TO_S64,
        F32_TO_U32,
        F32_TO_U64,
        F32_FROM_U64,
        F64_TO_S32,
        F64_TO_S64,
        F64_TO_U32,
        F64_TO_U64,
        F64_FROM_U64};
    constexpr Word kLimits[] = {
        0,
        0x80000000,
        0x7f800000,
        0xff800000,
        0x7fc00001,
        0x4f000000,
        0x4f800000,
        0x5f000000,
        0x5f800000,
        0xcf000000,
        0xdf000000,
        0x7ff0000000000000,
        0xfff0000000000000,
        0x7ff8000000000001,
        0x41e0000000000000,
        0x41f0000000000000,
        0x43e0000000000000,
        0x43f0000000000000,
        0xc1e0000000000000,
        0xc3e0000000000000,
        Word{1} << 63,
        0x8000008000000000,
        0x8000000000000400,
        ~Word{0}};
    for (const auto op : kOps) {
        const Instruction program[] = {
            {    op, 0, 0},
            {RETURN, 0, 0}
        };
        const auto code  = CompileFunction(program, Optimization::AGGRESSIVE);
        const auto entry = code.Entry<NativeFunction>();
        Check(entry != nullptr, __LINE__);
        for (const Word limit : kLimits) {
            for (const Word x : {limit - 1, limit, limit + 1}) {
                const std::array<Word, 4> arguments{x};
                Word                      expected = 0;
                Check(
                    Evaluate(program, arguments, expected) == Status::READY &&
                        entry(x, 0, 0, 0) == expected,
                    __LINE__,
                    Optimization::AGGRESSIVE,
                    x);
            }
        }
    }
}

/**
 * @brief Checks compare exchange when the expected input aliases an address or desired value.
 * @tparam T Unsigned object type corresponding to the atomic width.
 * @param op Compare exchange operation matching the destination object.
 */
template <typename T>
void AtomicAliases(Opcode op) {
    /*
     * Exercise both outcomes with the address, the desired value or
     * an independent argument serving as the expected value.
     */
    for (const std::uint8_t dest : {0, 1, 2}) {
        const Instruction program[] = {
            {op, dest, 0, 1},
            {RETURN, 0, dest}
        };
        const auto code  = CompileFunction(program, Optimization::AGGRESSIVE);
        const auto entry = code.Entry<NativeFunction>();
        Check(entry != nullptr, __LINE__);
        alignas(std::atomic_ref<T>::required_alignment) T cell = 0;
        const std::array<Word, 4> args{reinterpret_cast<Word>(&cell), ~Word{0}, 0xabcffead, 0};
        for (Word mismatch : {0, 1}) {
            const auto initial = static_cast<T>(args[dest] ^ mismatch);
            cell               = initial;
            Word observed      = 0;
            Check(Evaluate(program, args, observed) == Status::READY, __LINE__);
            const auto expected = cell;
            cell                = initial;
            Check(entry(args[0], args[1], args[2], 0) == observed && cell == expected, __LINE__);
        }
    }
}

/**
 * @brief Checks that redundant vector definitions disappear without losing live source words.
 * @param native True when a callable machine-code entry must also match the interpreter.
 */
void VectorRewrites(bool native) {
    /*
     * The second addition has swapped operands. Its full result is copied
     * twice before an idempotent OR and a store. Only one add is needed.
     */
    constexpr Word kLayout    = VectorLayout(16, 4);
    Instruction    repeated[] = {
        {V_ADD, 8, 0, 2, kLayout},
        {V_ADD, 10, 2, 0, kLayout},
        {V_COPY, 12, 10, 0, kLayout},
        {V_OR, 14, 12, 12, kLayout},
        {V_COPY, 16, 14, 0, kLayout},
        {V_STORE, 0, 3, 16, kLayout},
        {RETURN, 0, 8}
    };
    const auto simplified = OptimizeInPlace(repeated, Optimization::AGGRESSIVE);
    Check(
        simplified.size() == 3 && simplified[0].opcode_ == V_ADD &&
            simplified[1].opcode_ == V_STORE && simplified[1].right_ == 8,
        __LINE__);

    /*
     * A write to the high half of the original or to the copy invalidates
     * forwarding of the group. The unrelated dead multiply may still vanish.
     */
    for (const std::uint8_t slot : {5, 9}) {
        constexpr Word            kFirst  = 0xffff000010203040ULL;
        constexpr Word            kSecond = 0x800000007fffffffULL;
        const std::array<Word, 4> args{kFirst, kSecond, 0x1234, 0};
        constexpr Optimization    kPolicies[] = {Optimization::BALANCED, Optimization::AGGRESSIVE};
        for (const auto level : kPolicies) {
            Instruction program[] = {
                {V_COPY, 4, 0, 0, kLayout},
                {V_COPY, 8, 4, 0, kLayout},
                {MOVE, slot, 2},
                {V_MUL, 32, 8, 4, kLayout},
                {V_XOR, 12, 4, 8, kLayout},
                {RETURN, 0, 13}
            };
            const auto code    = CompileFunction(program, level);
            const auto reduced = OptimizeInPlace(program, level);
            const auto entry   = code.Entry<NativeFunction>();
            Word       actual  = 0;
            Check(
                std::none_of(
                    reduced.begin(),
                    reduced.end(),
                    [](const Instruction& ins) { return ins.opcode_ == V_MUL; }),
                __LINE__,
                level);
            Check(
                Evaluate(reduced, args, actual) == Status::READY && actual == (kSecond ^ args[2]),
                __LINE__,
                level);
            if (native) {
                Check(
                    entry && entry(args[0], args[1], args[2], args[3]) == actual, __LINE__, level);
            }
        }
    }

    /*
     * A group ending in r63 is written on only one path. The
     * other path must still see zero in all eight words of the initial frame.
     */
    constexpr Word        kWide     = VectorLayout(64, 4);
    constexpr Instruction kBranch[] = {
        {JUMP_ZERO, 0, 0, 0, 1},
        {V_SPLAT, 56, 1, 0, kWide},
        {LABEL, 0, 0, 0, 1},
        {V_EXTRACT, 2, 56, 0, VectorLayout(64, 4, 15)},
        {RETURN, 0, 2}
    };
    for (const auto level : kLevels) {
        const auto code  = CompileFunction(kBranch, level);
        const auto entry = code.Entry<NativeFunction>();
        if (native) {
            Check(entry && entry(0, 37, 0, 0) == 0 && entry(1, 37, 0, 0) == 37, __LINE__, level);
        }
    }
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
        {MUL, 9, 1, 0},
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
    Instruction diamond[] = {
        {JUMP_ZERO, 0, 0, 0, 1},
        {CONSTANT, 6, 0, 0, 7},
        {JUMP, 0, 0, 0, 2},
        {LABEL, 0, 0, 0, 1},
        {CONSTANT, 6, 0, 0, 7},
        {LABEL, 0, 0, 0, 2},
        {ADD, 7, 6, 6},
        {RETURN, 0, 7}
    };
    const auto merged = OptimizeInPlace(diamond, Optimization::AGGRESSIVE);
    Check(
        merged.size() >= 2 && merged[merged.size() - 2].opcode_ == CONSTANT &&
            merged[merged.size() - 2].value_ == 14,
        __LINE__);

    Instruction counted[] = {
        {CONSTANT, 3, 0, 0, 3},
        {LABEL},
        {CONSTANT, 4, 0, 0, 1},
        {XOR, 5, 1, 2},
        {ADD, 0, 0, 5},
        {SUB, 3, 3, 4},
        {JUMP_NONZERO, 0, 3},
        {RETURN}
    };
    const auto moved  = OptimizeInPlace(counted, Optimization::AGGRESSIVE);
    Word       result = 0;
    const Word args[] = {7, 2, 1, 0};
    Check(
        moved.size() == 8 && moved[3].opcode_ == LABEL && moved[6].opcode_ == JUMP_NONZERO &&
            Evaluate(moved, args, result) == Status::READY && result == 16,
        __LINE__);

    /*
     * A zero trip count must still return the incoming value of r1.
     */
    Instruction early[] = {
        {LABEL},
        {JUMP_ZERO, 0, 0, 0, 1},
        {CONSTANT, 1, 0, 0, 7},
        {CONSTANT, 0},
        {JUMP},
        {LABEL, 0, 0, 0, 1},
        {RETURN, 0, 1}
    };
    const auto guarded = OptimizeInPlace(early, Optimization::AGGRESSIVE);
    const Word zero[]  = {0, 99, 0, 0};
    Check(Evaluate(guarded, zero, result) == Status::READY && result == 99, __LINE__);
    Check(Evaluate(guarded, args, result) == Status::READY && result == 7, __LINE__);

    Instruction mask[] = {
        {CONSTANT, 4, 0, 0, 0xf00000008ULL},
        {UREM32, 0, 0, 4},
        {RETURN}
    };
    const auto reduced = OptimizeInPlace(mask, Optimization::AGGRESSIVE);
    Check(reduced.size() == 3 && reduced[0].value_ == 7 && reduced[1].opcode_ == AND32, __LINE__);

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
 * @brief Check live values across joins, comparison branches and vector group aliases.
 * @param native Whether native publication must succeed.
 */
void RegisterLoops(bool native) {
    if (!native) {
        return;
    }

    /*
     * The first comparison is also returned on the taken edge. The loop
     * comparison dies immediately. Registers 61 and 62 start at zero.
     */
    constexpr Instruction kLoop[] = {
        {ULT32, 58, 0, 1},
        {JUMP_NONZERO, 0, 58, 0, 1},
        {CONSTANT, 59, 0, 0, 1},
        {LABEL},
        {ADD, 61, 61, 0},
        {ADD, 62, 62, 59},
        {ULT, 60, 62, 2},
        {JUMP_NONZERO, 0, 60},
        {RETURN, 0, 61},
        {LABEL, 0, 0, 0, 1},
        {RETURN, 0, 58}
    };
    constexpr auto        kLayout   = VectorLayout(16, 4);
    constexpr Instruction kVector[] = {
        {V_LOAD, 60, 0, 0, kLayout},
        {V_SPLAT, 54, 2, 0, kLayout},
        {V_COPY, 50, 60, 0, kLayout},
        {LABEL},
        {V_FMUL, 50, 50, 54, kLayout},
        {V_FADD, 50, 50, 60, kLayout},
        {CONSTANT, 7, 0, 0, 1},
        {SUB, 3, 3, 7},
        {JUMP_NONZERO, 0, 3},
        {V_STORE, 0, 1, 50, kLayout},
        {RETURN, 0, 3}
    };
    constexpr Instruction kOverlap[] = {
        {V_LOAD, 40, 0, 0, kLayout},
        {V_COPY, 41, 40, 0, kLayout},
        {V_STORE, 0, 1, 41, kLayout},
        {RETURN, 0, 42}
    };
    for (auto level : kLevels) {
        const auto code = CompileFunction(kLoop, level);
        const auto fn   = code.Entry<NativeFunction>();
        Check(fn && fn(0x100000000ULL, 1, 7, 0) == 1 && fn(3, 1, 7, 0) == 21, __LINE__, level);
        for (auto program :
             {std::span<const Instruction>(kVector), std::span<const Instruction>(kOverlap)}) {
            const auto                owner = CompileFunction(program, level);
            const auto                entry = owner.Entry<NativeFunction>();
            std::array<float, 4>      source{1.5f, -5.f, 0.f, 32.f}, expected{}, actual{};
            const std::array<Word, 4> args{
                reinterpret_cast<Word>(source.data()),
                reinterpret_cast<Word>(expected.data()),
                0x3f000000,
                9};
            Word result = 0;
            Check(Evaluate(program, args, result) == Status::READY, __LINE__, level);
            Check(
                entry &&
                    entry(args[0], reinterpret_cast<Word>(actual.data()), args[2], args[3]) ==
                        result &&
                    actual == expected,
                __LINE__,
                level);
        }
    }
}

/**
 * @brief Compares random programs to the unoptimized evaluator across all four policies.
 * @param native Require generated functions in addition to portable comparisons.
 * @param trials Number of independently generated programs.
 */
void RandomPrograms(bool native, unsigned trials) {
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
    for (unsigned trial = 0; trial < trials; ++trial) {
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
 * @param argv --stress runs 100 times the random program count.
 * @return Zero after all structural, effect and randomized checks pass.
 */
int main(int argc, [[maybe_unused]] char** argv) {
    const bool native = CompileFunction({{RETURN}}).GetStatus() == Status::READY;
    Check(native || argc == 1, __LINE__);
    Structure();
    VectorRewrites(native);
    MemoryRewrites(native);
    if (native) {
        RegisterAliases();
        AtomicAliases<std::uint8_t>(ATOMIC_CAS8);
        AtomicAliases<std::uint16_t>(ATOMIC_CAS16);
        AtomicAliases<std::uint32_t>(ATOMIC_CAS32);
        AtomicAliases<Word>(ATOMIC_CAS64);
        ConversionEdges();
    }
    Effects(native);
    RegisterLoops(native);
    const unsigned trials = argc == 2 && !std::strcmp(argv[1], "--stress") ? 102400 : 1024;
    RandomPrograms(native, trials);
    std::printf("%u programs x 8 inputs x 4 levels checked\n", trials);
}
