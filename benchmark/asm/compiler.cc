/**
 * @file compiler.cc
 * @brief Checks each opcode against known values in the evaluator and native backend.
 */

#include "asm/compiler.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using namespace XOS::ASM;
using enum Opcode;

/**
 * @brief One source occurrence count for every opcode and the required execution mode.
 */
unsigned covered[static_cast<unsigned>(V_FDIV) + 1]{};
bool     native = false;

/**
 * @brief Verify every case with the optimizer disabled and at each enabled level.
 */
constexpr Optimization kLevels[] = {
    Optimization::NONE,
    Optimization::FAST,
    Optimization::BALANCED,
    Optimization::AGGRESSIVE};

/**
 * @brief Stops the test on a mismatch in any execution mode.
 * @param condition Required result.
 * @param line Source location of the case.
 */
void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "Compiler case failed on line %d\n", line);
        std::exit(1);
    }
}

/**
 * @brief Verifies a program with deterministic initial arguments.
 * @param program Trusted test instructions.
 * @param expected Expected full return value.
 * @param line Source line for diagnostics.
 * @param args Four input words.
 */
void Verify(
    std::initializer_list<Instruction> program,
    Word                               expected,
    int                                line,
    const std::array<Word, 4>&         args = {}) {
    /*
     * Require an independent expected value so shared helper bugs remain visible.
     */
    std::array<Instruction, 64> buffer{};
    Check(program.size() <= buffer.size(), line);
    for (const auto level : kLevels) {
        /*
         * Compare both consumers of the optimized stream to the original expected bits.
         */
        std::copy(program.begin(), program.end(), buffer.begin());
        const auto optimized = OptimizeInPlace(std::span(buffer).first(program.size()), level);
        Word       result    = 0;
        Check(Evaluate(optimized, args, result) == Status::READY && result == expected, line);
        auto code = CompileFunction(program, level);
        if (native) {
            auto fn = code.Entry<NativeFunction>();
            Check(fn && fn(args[0], args[1], args[2], args[3]) == expected, line);
        } else {
            Check(code.GetStatus() == Status::UNSUPPORTED, line);
        }
    }
    for (const auto& ins : program) {
        ++covered[static_cast<unsigned>(ins.opcode_)];
    }
}

/**
 * @brief Runs an arithmetic case with the incoming destination in register two.
 * @param op Operation under test.
 * @param a Left operand.
 * @param b Right operand.
 * @param expected Expected register bits.
 * @param line Test location.
 * @param seed Initial destination.
 * @param value Optional immediate.
 */
void Arithmetic(Opcode op, Word a, Word b, Word expected, int line, Word seed = 0, Word value = 0) {
    Verify(
        {
            {op, 2, 0, 1, value},
            {RETURN, 0, 2}
    },
        expected,
        line,
        {a, b, seed, 0});
}

/**
 * @brief Checks mixed operand order and the fourth ABI argument.
 * @param a First input.
 * @param b Second input.
 * @param c Third input.
 * @param d Fourth input.
 * @return Weighted sum.
 */
Word Combine(Word a, Word b, Word c, Word d) noexcept {
    return a + 2 * b + 3 * c + 4 * d;
}

/**
 * @brief Tests arithmetic, conversions, edge cases and bit-exact floating representations.
 */
void Scalars() {
    Arithmetic(ADD, 20, 3, 23, __LINE__);
    Arithmetic(SUB, 20, 3, 17, __LINE__);
    Arithmetic(MUL, 20, 3, 60, __LINE__);
    Arithmetic(UDIV, 20, 3, 6, __LINE__);
    Arithmetic(UREM, 20, 3, 2, __LINE__);
    Arithmetic(SDIV, 20, 3, 6, __LINE__);
    Arithmetic(SREM, 20, 3, 2, __LINE__);
    Arithmetic(NEG, 20, 3, 0xffffffffffffffecULL, __LINE__);
    Arithmetic(AND, 20, 3, 0, __LINE__);
    Arithmetic(OR, 20, 3, 23, __LINE__);
    Arithmetic(XOR, 20, 3, 23, __LINE__);
    Arithmetic(NOT, 20, 3, 0xffffffffffffffebULL, __LINE__);
    Arithmetic(SHL, 20, 3, 160, __LINE__);
    Arithmetic(LSHR, 20, 3, 2, __LINE__);
    Arithmetic(ASHR, 20, 3, 2, __LINE__);
    Arithmetic(ROTL, 20, 3, 160, __LINE__);
    Arithmetic(ROTR, 20, 3, 0x8000000000000002ULL, __LINE__);
    Arithmetic(CLZ, 20, 3, 59, __LINE__);
    Arithmetic(CTZ, 20, 3, 2, __LINE__);
    Arithmetic(POPCOUNT, 20, 3, 2, __LINE__);
    Arithmetic(REVERSE, 20, 3, 0x1400000000000000ULL, __LINE__);
    Arithmetic(EQ, 20, 3, 0, __LINE__);
    Arithmetic(NE, 20, 3, 1, __LINE__);
    Arithmetic(ULT, 20, 3, 0, __LINE__);
    Arithmetic(ULE, 20, 3, 0, __LINE__);
    Arithmetic(SLT, 20, 3, 0, __LINE__);
    Arithmetic(SLE, 20, 3, 0, __LINE__);
    Arithmetic(MIN, 20, 3, 3, __LINE__);
    Arithmetic(MAX, 20, 3, 20, __LINE__);
    Arithmetic(ADC, 20, 3, 23, __LINE__);
    Arithmetic(SBB, 20, 3, 17, __LINE__);
    Arithmetic(FUNNEL_LEFT, 20, 0xffffffffffffffffULL, 41, __LINE__, 0, 1);
    Arithmetic(FUNNEL_RIGHT, 20, 1, 0x800000000000000aULL, __LINE__, 0, 1);
    Arithmetic(SDIV, 0x8000000000000000ULL, 0xffffffffffffffffULL, 0x8000000000000000ULL, __LINE__);
    Arithmetic(SREM, 0x8000000000000000ULL, 0xffffffffffffffffULL, 0, __LINE__);
    Arithmetic(UDIV, 12, 0, 0, __LINE__);
    Arithmetic(UREM, 12, 0, 12, __LINE__);
    Arithmetic(ASHR, 0xffffffffffffffffULL, 99, 0xffffffffffffffffULL, __LINE__);
    Arithmetic(LSHR, 0xffffffffffffffffULL, 65, 0x7fffffffffffffffULL, __LINE__);
    Arithmetic(MUL_ADD, 3, 4, 17, __LINE__, 5, 0);
    Arithmetic(ADD_OVERFLOW, 0x7fffffffffffffffULL, 1, 1, __LINE__);
    Arithmetic(SUB_OVERFLOW, 0x8000000000000000ULL, 1, 1, __LINE__);
    Arithmetic(MUL_OVERFLOW, 0x8000000000000000ULL, 0xffffffffffffffffULL, 1, __LINE__);
    Arithmetic(
        F64_ADD, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4018000000000000ULL, __LINE__);
    Arithmetic(
        F64_SUB, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4000000000000000ULL, __LINE__);
    Arithmetic(
        F64_MUL, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4020000000000000ULL, __LINE__);
    Arithmetic(
        F64_DIV, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4000000000000000ULL, __LINE__);
    Arithmetic(
        F64_NEG, 0x4010000000000000ULL, 0x4000000000000000ULL, 0xc010000000000000ULL, __LINE__);
    Arithmetic(
        F64_ABS, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4010000000000000ULL, __LINE__);
    Arithmetic(
        F64_SQRT, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4000000000000000ULL, __LINE__);
    Arithmetic(
        F64_MIN, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4000000000000000ULL, __LINE__);
    Arithmetic(
        F64_MAX, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4010000000000000ULL, __LINE__);
    Arithmetic(
        F64_COPYSIGN,
        0x4010000000000000ULL,
        0x4000000000000000ULL,
        0x4010000000000000ULL,
        __LINE__);
    Arithmetic(
        F64_FMA, 0x4010000000000000ULL, 0x4000000000000000ULL, 0x4020000000000000ULL, __LINE__);
    Arithmetic(F64_EQ, 0x4010000000000000ULL, 0x4000000000000000ULL, 0, __LINE__);
    Arithmetic(F64_NE, 0x4010000000000000ULL, 0x4000000000000000ULL, 1, __LINE__);
    Arithmetic(F64_LT, 0x4010000000000000ULL, 0x4000000000000000ULL, 0, __LINE__);
    Arithmetic(F64_LE, 0x4010000000000000ULL, 0x4000000000000000ULL, 0, __LINE__);
    Arithmetic(F64_GT, 0x4010000000000000ULL, 0x4000000000000000ULL, 1, __LINE__);
    Arithmetic(F64_GE, 0x4010000000000000ULL, 0x4000000000000000ULL, 1, __LINE__);
    Arithmetic(F64_ORDERED, 0x4010000000000000ULL, 0x4000000000000000ULL, 1, __LINE__);
    Arithmetic(F64_UNORDERED, 0x4010000000000000ULL, 0x4000000000000000ULL, 0, __LINE__);
    Arithmetic(F64_TO_S32, 0x400c000000000000ULL, 0, 3, __LINE__);
    Arithmetic(F64_FROM_S32, 4, 0, 0x4010000000000000ULL, __LINE__);
    Arithmetic(F64_TO_S64, 0x400c000000000000ULL, 0, 3, __LINE__);
    Arithmetic(F64_FROM_S64, 4, 0, 0x4010000000000000ULL, __LINE__);
    Arithmetic(F64_TO_U32, 0x400c000000000000ULL, 0, 3, __LINE__);
    Arithmetic(F64_FROM_U32, 4, 0, 0x4010000000000000ULL, __LINE__);
    Arithmetic(F64_TO_U64, 0x400c000000000000ULL, 0, 3, __LINE__);
    Arithmetic(F64_FROM_U64, 4, 0, 0x4010000000000000ULL, __LINE__);
    Arithmetic(ADD32, 20, 3, 23, __LINE__);
    Arithmetic(SUB32, 20, 3, 17, __LINE__);
    Arithmetic(MUL32, 20, 3, 60, __LINE__);
    Arithmetic(UDIV32, 20, 3, 6, __LINE__);
    Arithmetic(UREM32, 20, 3, 2, __LINE__);
    Arithmetic(SDIV32, 20, 3, 6, __LINE__);
    Arithmetic(SREM32, 20, 3, 2, __LINE__);
    Arithmetic(NEG32, 20, 3, 0xffffffecULL, __LINE__);
    Arithmetic(AND32, 20, 3, 0, __LINE__);
    Arithmetic(OR32, 20, 3, 23, __LINE__);
    Arithmetic(XOR32, 20, 3, 23, __LINE__);
    Arithmetic(NOT32, 20, 3, 0xffffffebULL, __LINE__);
    Arithmetic(SHL32, 20, 3, 160, __LINE__);
    Arithmetic(LSHR32, 20, 3, 2, __LINE__);
    Arithmetic(ASHR32, 20, 3, 2, __LINE__);
    Arithmetic(ROTL32, 20, 3, 160, __LINE__);
    Arithmetic(ROTR32, 20, 3, 0x80000002ULL, __LINE__);
    Arithmetic(CLZ32, 20, 3, 27, __LINE__);
    Arithmetic(CTZ32, 20, 3, 2, __LINE__);
    Arithmetic(POPCOUNT32, 20, 3, 2, __LINE__);
    Arithmetic(REVERSE32, 20, 3, 0x14000000ULL, __LINE__);
    Arithmetic(EQ32, 20, 3, 0, __LINE__);
    Arithmetic(NE32, 20, 3, 1, __LINE__);
    Arithmetic(ULT32, 20, 3, 0, __LINE__);
    Arithmetic(ULE32, 20, 3, 0, __LINE__);
    Arithmetic(SLT32, 20, 3, 0, __LINE__);
    Arithmetic(SLE32, 20, 3, 0, __LINE__);
    Arithmetic(MIN32, 20, 3, 3, __LINE__);
    Arithmetic(MAX32, 20, 3, 20, __LINE__);
    Arithmetic(ADC32, 20, 3, 23, __LINE__);
    Arithmetic(SBB32, 20, 3, 17, __LINE__);
    Arithmetic(FUNNEL_LEFT32, 20, 0xffffffffULL, 41, __LINE__, 0, 1);
    Arithmetic(FUNNEL_RIGHT32, 20, 1, 0x8000000aULL, __LINE__, 0, 1);
    Arithmetic(SDIV32, 0x80000000ULL, 0xffffffffULL, 0x80000000ULL, __LINE__);
    Arithmetic(SREM32, 0x80000000ULL, 0xffffffffULL, 0, __LINE__);
    Arithmetic(UDIV32, 12, 0, 0, __LINE__);
    Arithmetic(UREM32, 12, 0, 12, __LINE__);
    Arithmetic(ASHR32, 0xffffffffULL, 99, 0xffffffffULL, __LINE__);
    Arithmetic(LSHR32, 0xffffffffULL, 33, 0x7fffffffULL, __LINE__);
    Arithmetic(MUL_ADD32, 3, 4, 17, __LINE__, 5, 0);
    Arithmetic(ADD_OVERFLOW32, 0x7fffffffULL, 1, 1, __LINE__);
    Arithmetic(SUB_OVERFLOW32, 0x80000000ULL, 1, 1, __LINE__);
    Arithmetic(MUL_OVERFLOW32, 0x80000000ULL, 0xffffffffULL, 1, __LINE__);
    Arithmetic(F32_ADD, 0x40800000ULL, 0x40000000ULL, 0x40c00000ULL, __LINE__);
    Arithmetic(F32_SUB, 0x40800000ULL, 0x40000000ULL, 0x40000000ULL, __LINE__);
    Arithmetic(F32_MUL, 0x40800000ULL, 0x40000000ULL, 0x41000000ULL, __LINE__);
    Arithmetic(F32_DIV, 0x40800000ULL, 0x40000000ULL, 0x40000000ULL, __LINE__);
    Arithmetic(F32_NEG, 0x40800000ULL, 0x40000000ULL, 0xc0800000ULL, __LINE__);
    Arithmetic(F32_ABS, 0x40800000ULL, 0x40000000ULL, 0x40800000ULL, __LINE__);
    Arithmetic(F32_SQRT, 0x40800000ULL, 0x40000000ULL, 0x40000000ULL, __LINE__);
    Arithmetic(F32_MIN, 0x40800000ULL, 0x40000000ULL, 0x40000000ULL, __LINE__);
    Arithmetic(F32_MAX, 0x40800000ULL, 0x40000000ULL, 0x40800000ULL, __LINE__);
    Arithmetic(F32_COPYSIGN, 0x40800000ULL, 0x40000000ULL, 0x40800000ULL, __LINE__);
    Arithmetic(F32_FMA, 0x40800000ULL, 0x40000000ULL, 0x41000000ULL, __LINE__);
    Arithmetic(F32_EQ, 0x40800000ULL, 0x40000000ULL, 0, __LINE__);
    Arithmetic(F32_NE, 0x40800000ULL, 0x40000000ULL, 1, __LINE__);
    Arithmetic(F32_LT, 0x40800000ULL, 0x40000000ULL, 0, __LINE__);
    Arithmetic(F32_LE, 0x40800000ULL, 0x40000000ULL, 0, __LINE__);
    Arithmetic(F32_GT, 0x40800000ULL, 0x40000000ULL, 1, __LINE__);
    Arithmetic(F32_GE, 0x40800000ULL, 0x40000000ULL, 1, __LINE__);
    Arithmetic(F32_ORDERED, 0x40800000ULL, 0x40000000ULL, 1, __LINE__);
    Arithmetic(F32_UNORDERED, 0x40800000ULL, 0x40000000ULL, 0, __LINE__);
    Arithmetic(F32_TO_S32, 0x40600000ULL, 0, 3, __LINE__);
    Arithmetic(F32_FROM_S32, 4, 0, 0x40800000ULL, __LINE__);
    Arithmetic(F32_TO_S64, 0x40600000ULL, 0, 3, __LINE__);
    Arithmetic(F32_FROM_S64, 4, 0, 0x40800000ULL, __LINE__);
    Arithmetic(F32_TO_U32, 0x40600000ULL, 0, 3, __LINE__);
    Arithmetic(F32_FROM_U32, 4, 0, 0x40800000ULL, __LINE__);
    Arithmetic(F32_TO_U64, 0x40600000ULL, 0, 3, __LINE__);
    Arithmetic(F32_FROM_U64, 4, 0, 0x40800000ULL, __LINE__);
    Arithmetic(ZEXT8, 0xffffffffffffffffULL, 0, 255, __LINE__);
    Arithmetic(SEXT8, 255, 0, 0xffffffffffffffffULL, __LINE__);
    Arithmetic(ZEXT16, 0xffffffffffffffffULL, 0, 0xffffULL, __LINE__);
    Arithmetic(SEXT16, 0xffffULL, 0, 0xffffffffffffffffULL, __LINE__);
    Arithmetic(ZEXT32, 0xffffffffffffffffULL, 0, 0xffffffffULL, __LINE__);
    Arithmetic(SEXT32, 0xffffffffULL, 0, 0xffffffffffffffffULL, __LINE__);
    Arithmetic(F32_TO_F64, 0x3f800000ULL, 0, 0x3ff0000000000000ULL, __LINE__);
    Arithmetic(F64_TO_F32, 0x3ff0000000000000ULL, 0, 0x3f800000ULL, __LINE__);
    Arithmetic(
        MUL_HIGH, 0xffffffffffffffffULL, 0xffffffffffffffffULL, 0xfffffffffffffffeULL, __LINE__);
    Arithmetic(SMUL_HIGH, 0xffffffffffffffffULL, 42, 0xffffffffffffffffULL, __LINE__);
    Arithmetic(SWAP16, 4660, 0, 0x3412ULL, __LINE__);
    Arithmetic(SELECT, 3, 4, 4, __LINE__);
    Arithmetic(F64_TO_S64, 0x7ff8000000000000ULL, 0, 0, __LINE__);
    Arithmetic(F32_TO_U32, 0x7f800000ULL, 0, 0xffffffffULL, __LINE__);
    Arithmetic(F64_UNORDERED, 0x7ff8000000000000ULL, 0, 1, __LINE__);
    Arithmetic(MOVE, 42, 0, 42, __LINE__);
    Verify(
        {
            {ADC, 2, 0, 1},
            {RETURN, 0, 63}
    },
        1,
        __LINE__,
        {~Word{0}, 1});
    Verify(
        {
            {SBB, 2, 0, 1},
            {RETURN, 0, 63}
    },
        1,
        __LINE__,
        {0, 1});
}

/**
 * @brief Checks frame addresses, unaligned access and data flow across calls.
 */
void Control() {
    /*
     * Sum the integers from one through ten using both branch directions.
     */
    Verify(
        {
            {NOP},
            {CONSTANT, 2, 0, 0, 1},
            {LABEL, 0, 0, 0, 1000},
            {JUMP_ZERO, 0, 0, 0, 2000},
            {ADD, 1, 0, 1},
            {SUB, 0, 0, 2},
            {JUMP, 0, 0, 0, 1000},
            {LABEL, 0, 0, 0, 2000},
            {RETURN, 0, 1}
    },
        55,
        __LINE__,
        {10});
    Verify(
        {
            {CONSTANT, 2, 0, 0, 1},
            {LABEL},
            {SUB, 0, 0, 2},
            {JUMP_NONZERO, 0, 0},
            {RETURN, 0, 0}
    },
        0,
        __LINE__,
        {3});

    /*
     * Use sparse label IDs. A back edge keeps the old accumulator and counter live.
     * Both registers are overwritten inside the loop before the final return.
     */
    Verify(
        {
            {CONSTANT, 54, 0, 0, 1},
            {CONSTANT, 55, 0, 0, 2},
            {CONSTANT, 56, 0, 0, 0},
            {LABEL, 0, 0, 0, ~Word{0}},
            {JUMP_ZERO, 0, 0, 0, 137},
            {ADD, 56, 56, 55},
            {SUB, 0, 0, 54},
            {JUMP, 0, 0, 0, ~Word{0}},
            {LABEL, 0, 0, 0, 137},
            {RETURN, 0, 56}
    },
        42,
        __LINE__,
        {21});

    /*
     * A divisor still used by ADD cannot be replaced with a mask or shift count.
     */
    for (auto op : {UDIV, UREM}) {
        Verify(
            {
                {CONSTANT, 62, 0, 0, 8},
                {op, 60, 0, 62},
                {RETURN, 0, 60}
        },
            op == UDIV ? 5 : 2,
            __LINE__,
            {42});
        Verify(
            {
                {CONSTANT, 62, 0, 0, 8},
                {op, 60, 0, 62},
                {ADD, 60, 60, 62},
                {RETURN, 0, 60}
        },
            op == UDIV ? 13 : 10,
            __LINE__,
            {42});
    }
    Verify(
        {
            {CONSTANT, 4, 0, 0, 2},
            {MUL, 5, 0, 4},
            {RETURN, 0, 5}
    },
        42,
        __LINE__,
        {21});
    Verify(
        {
            {CONSTANT, 4, 0, 0, 33},
            {SHL32, 5, 0, 4},
            {RETURN, 0, 5}
    },
        42,
        __LINE__,
        {0x8000000000000015ULL});
    Verify(
        {
            {MOVE, 4, 0},
            {MOVE, 0, 1},
            {ADD, 4, 4, 0},
            {RETURN, 0, 4}
    },
        42,
        __LINE__,
        {35, 7});
    Verify(
        {
            {CONSTANT, 63, 0, 0, 1},
            {ADC, 62, 0, 1},
            {ADC, 61, 62, 2},
            {RETURN, 0, 61}
    },
        42,
        __LINE__,
        {~Word{0}, 0, 41});
    Verify(
        {
            {CONSTANT, 62, 0, 0, 2},
            {MUL_ADD, 62, 0, 1},
            {RETURN, 0, 62}
    },
        42,
        __LINE__,
        {8, 5});

    /*
     * Keep the target outside the argument group so calls exercise the full ABI.
     */
    const auto address = reinterpret_cast<Word>(&Combine);
    Verify(
        {
            {CONSTANT, 4, 0, 0, address},
            {CALL, 5, 0, 4},
            {ADD, 5, 5, 3},
            {RETURN, 0, 5}
    },
        34,
        __LINE__,
        {1, 2, 3, 4});
    Verify(
        {
            {CONSTANT, 4, 0, 0, address},
            {TAIL_CALL, 0, 0, 4}
    },
        30,
        __LINE__,
        {1, 2, 3, 4});
    Verify(
        {
            {LOCAL, 5},
            {PREFETCH, 0, 5},
            {STORE64, 0, 5, 0, 1},
            {LOAD64, 6, 5, 0, 1},
            {RETURN, 0, 6}
    },
        42,
        __LINE__,
        {42});
    Verify(
        {
            {LOCAL, 5},
            {STORE32, 0, 5, 0},
            {LOAD32, 6, 5},
            {LOAD_S32, 7, 5},
            {ADD, 8, 6, 7},
            {RETURN, 0, 8}
    },
        0xfffffffe,
        __LINE__,
        {0xffffffff});
    Verify(
        {
            {LOCAL, 5},
            {STORE16, 0, 5, 0},
            {LOAD16, 6, 5},
            {LOAD_S16, 7, 5},
            {ADD, 8, 6, 7},
            {RETURN, 0, 8}
    },
        65534,
        __LINE__,
        {65535});
    Verify(
        {
            {LOCAL, 5},
            {STORE8, 0, 5, 0},
            {LOAD8, 6, 5},
            {LOAD_S8, 7, 5},
            {ADD, 8, 6, 7},
            {RETURN, 0, 8}
    },
        254,
        __LINE__,
        {255});
}

/**
 * @brief Tests native memory forms, both displacement limits and byte-width truncation.
 */
void MemoryForms() {
    /*
     * Cross zero, signed byte and scaled 12-bit displacement boundaries. The last
     * cases must fall back to full address computation without losing high bits.
     */
    alignas(16) static std::uint8_t bytes[32800]{};
    for (Word offset : {0, 1, 127, 128, 4095, 4096, 32760, 32768}) {
        const Word address = reinterpret_cast<Word>(bytes);
        for (auto op : {LOAD8, LOAD_S8, LOAD16, LOAD_S16, LOAD32, LOAD_S32, LOAD64}) {
            const bool byte     = op == LOAD8 || op == LOAD_S8;
            const bool half     = op == LOAD16 || op == LOAD_S16;
            const auto store    = byte ? STORE8 : half ? STORE16 : op == LOAD64 ? STORE64 : STORE32;
            const Word expected = op == LOAD8    ? 255
                                  : op == LOAD16 ? 65535
                                  : op == LOAD32 ? 0xffffffff
                                                 : ~Word{0};
            Verify(
                {
                    {store, 0, 1, 0, offset},
                    {op, 62, 1, 0, offset},
                    {RETURN, 0, 62}
            },
                expected,
                __LINE__,
                {~Word{0}, address});
            Verify(
                {
                    {CONSTANT, 61, 0, 0, address},
                    {store, 0, 61, 0, offset},
                    {op, 61, 61, 0, offset},
                    {RETURN, 0, 61}
            },
                expected,
                __LINE__,
                {~Word{0}});
        }
    }

    /*
     * Wraparound displacements and a zero read after a branch exercise the fallback and
     * the frame's definite-initialization analysis.
     */
    Verify(
        {
            {STORE64, 0, 1, 0, ~Word{0}},
            {LOAD64, 4, 1, 0, ~Word{0}},
            {RETURN, 0, 4}
    },
        42,
        __LINE__,
        {42, reinterpret_cast<Word>(bytes + 1)});
    for (Word flag : {0, 1}) {
        Verify(
            {
                {JUMP_ZERO, 0, 0, 0, 19},
                {CONSTANT, 60, 0, 0, 42},
                {LABEL, 0, 0, 0, 19},
                {RETURN, 0, 60}
        },
            flag ? 42 : 0,
            __LINE__,
            {flag});
    }
}

/**
 * @brief Checks every atomic operation on a naturally aligned object.
 * @param start First operation for this storage width.
 */
template <typename U>
void Atomics(Opcode start) {
    /*
     * Reset the object in each program so both execution modes see identical state.
     */
    alignas(16) U storage = 0;
    const auto    index   = static_cast<unsigned>(start);
    Verify(
        {
            {static_cast<Opcode>(index + 1), 0, 0, 1},
            {FENCE},
            {static_cast<Opcode>(index + 2), 4, 0, 2},
            {static_cast<Opcode>(index + 3), 5, 0, 1},
            {ADD, 6, 1, 2},
            {static_cast<Opcode>(index + 4), 6, 0, 3},
            {start, 7, 0},
            {ADD, 7, 7, 6},
            {ADD, 7, 7, 5},
            {ADD, 7, 7, 4},
            {RETURN, 0, 7}
    },
        29,
        __LINE__,
        {reinterpret_cast<Word>(&storage), 3, 7, 9});
}

/**
 * @brief Exercises overlapping vector groups, memory transfer, masks and lane arithmetic.
 */
void Vectors() {
    /*
     * Exercise different indices in every lane, including a large invalid index.
     */
    constexpr auto                     kWords = VectorLayout(16, 4);
    std::array<std::uint32_t, 4>       values{11, 22, 33, 44}, indices{3, 0, 0x40000001, 2};
    const std::array<std::uint32_t, 4> shuffled{44, 11, 0, 33};
    const auto                         halves = std::bit_cast<std::array<Word, 2>>(shuffled);
    const auto                         x      = reinterpret_cast<Word>(values.data());
    const auto                         y      = reinterpret_cast<Word>(indices.data());
    Verify(
        {
            {V_LOAD, 4, 0, 0, kWords},
            {V_LOAD, 6, 1, 0, kWords},
            {V_SHUFFLE, 4, 4, 6, kWords},
            {XOR, 2, 4, 5},
            {RETURN, 0, 2}
    },
        halves[0] ^ halves[1],
        __LINE__,
        {x, y});
    Verify(
        {
            {V_LOAD, 4, 0, 0, kWords},
            {V_LOAD, 6, 1, 0, kWords},
            {V_SHUFFLE, 6, 4, 6, kWords},
            {RETURN, 0, 7}
    },
        halves[1],
        __LINE__,
        {x, y});

    /*
     * A scalar write to one half must preserve the other half.
     */
    Verify(
        {
            {V_COPY, 4, 0, 0, kWords},
            {MOVE, 4, 2},
            {ADD, 2, 4, 5},
            {RETURN, 0, 2}
    },
        45,
        __LINE__,
        {1, 42, 3});

    /*
     * Use all supported vector widths, including a full eight-register result.
     */
    for (unsigned size : {8, 16, 32, 64}) {
        const auto layout = VectorLayout(size, 1);
        Verify(
            {
                {LOCAL, 4},
                {V_SPLAT, 8, 0, 0, layout},
                {V_STORE, 0, 4, 8, layout},
                {V_LOAD, 16, 4, 0, layout},
                {V_COPY, 17, 16, 0, layout},
                {V_INSERT, 17, 17, 1, layout},
                {V_EXTRACT, 2, 17, 0, layout},
                {RETURN, 0, 2}
        },
            42,
            __LINE__,
            {7, 42});
        Verify(
            {
                {V_SPLAT, 8, 0, 0, layout},
                {V_SIGN, 2, 8, 0, layout},
                {RETURN, 0, 2}
        },
            ~Word{0} >> (64 - size),
            __LINE__,
            {255});
    }

    /*
     * Each result is extracted independently to prevent cancellation between operations.
     */
    constexpr auto   kLayout    = VectorLayout(16, 1);
    constexpr Opcode kInteger[] = {V_ADD, V_SUB, V_MUL, V_AND, V_OR, V_XOR, V_SHUFFLE};
    constexpr Word   kResults[] = {10, 4, 21, 3, 7, 4, 7};
    for (unsigned i = 0; i < 7; ++i) {
        Verify(
            {
                {V_SPLAT, 4, 0, 0, kLayout},
                {V_SPLAT, 6, 1, 0, kLayout},
                {kInteger[i], 8, 4, 6, kLayout},
                {V_EXTRACT, 2, 8, 0, kLayout},
                {RETURN, 0, 2}
        },
            kResults[i],
            __LINE__,
            {7, 3});
    }
    Verify(
        {
            {V_SPLAT, 8, 0, 0, kLayout},
            {V_EXTEND, 4, 8, 0, kLayout},
            {V_EXTRACT, 6, 4, 0, VectorLayout(16, 2)},
            {RETURN, 0, 6}
    },
        255,
        __LINE__,
        {255});
    Verify(
        {
            {V_SPLAT, 8, 0, 0, kLayout},
            {V_EXTEND_SIGNED, 4, 8, 0, kLayout},
            {V_EXTRACT, 6, 4, 0, VectorLayout(16, 2)},
            {RETURN, 0, 6}
    },
        65535,
        __LINE__,
        {255});
    Verify(
        {
            {V_SPLAT, 8, 0, 0, kLayout},
            {V_EXTRACT_SIGNED, 4, 8, 0, kLayout},
            {RETURN, 0, 4}
    },
        ~Word{0},
        __LINE__,
        {255});

    /*
     * Floating lane arithmetic returns the exact representation of small integers.
     */
    constexpr Opcode kFloat[]    = {V_FADD, V_FSUB, V_FMUL, V_FDIV};
    constexpr double kExpected[] = {6, 2, 8, 2};
    for (unsigned i = 0; i < 4; ++i) {
        Verify(
            {
                {kFloat[i], 4, 0, 2, VectorLayout(16, 8)},
                {RETURN, 0, 4}
        },
            std::bit_cast<Word>(kExpected[i]),
            __LINE__,
            {std::bit_cast<Word>(4.0), 0, std::bit_cast<Word>(2.0), 0});
    }
}

/**
 * @brief Requires failure before any side effects on malformed input.
 * @param program Program with a structural error.
 */
void Invalid(std::initializer_list<Instruction> program) {
    Word result = 42;
    Check(Evaluate(program, {}, result) == Status::INVALID_ARGUMENT && result == 42, __LINE__);
    for (const auto level : kLevels) {
        Check(CompileFunction(program, level).GetStatus() == Status::INVALID_ARGUMENT, __LINE__);
    }
}

}

/**
 * @brief Executes every public opcode and rejects missing cases.
 * @param argc Number of arguments, including the executable.
 * @param argv Optional argument requires the native path.
 * @return Zero if every check passed.
 */
int main(int argc, [[maybe_unused]] char** argv) {
    native = CompileFunction({{RETURN}}).GetStatus() == Status::READY;
    Check(argc == 1 || native, __LINE__);
    const unsigned rounds = argc == 2 && !std::strcmp(argv[1], "--stress") ? 100 : 1;
    for (unsigned round = 0; round < rounds; ++round) {
        Scalars();
        Control();
        MemoryForms();
        Atomics<std::uint8_t>(ATOMIC_LOAD8);
        Atomics<std::uint16_t>(ATOMIC_LOAD16);
        Atomics<std::uint32_t>(ATOMIC_LOAD32);
        Atomics<Word>(ATOMIC_LOAD64);
        Vectors();
    }
    Invalid({});
    Invalid({{NOP}});
    Invalid({{JUMP}, {RETURN}});
    Invalid({{LABEL}, {LABEL}, {RETURN}});
    Invalid({
        {LOCAL, 0, 0, 0, 256},
        {RETURN}
    });
    Invalid({
        {CALL, 0, 61},
        {RETURN}
    });
    Invalid({
        {ADD, 64},
        {RETURN}
    });
    Invalid({
        {V_ADD, 63, 0, 1, VectorLayout(64, 1)},
        {RETURN}
    });
    Invalid({
        {V_EXTRACT, 0, 1, 0, VectorLayout(16, 4, 4)},
        {RETURN}
    });
    Invalid({{static_cast<Opcode>(65535)}, {RETURN}});
    for (unsigned i = 0; i < std::size(covered); ++i) {
        if (covered[i] < rounds) {
            std::fprintf(stderr, "Missing opcode %u\n", i);
            return 2;
        }
    }
    std::printf(
        "%zu opcodes checked at all 4 levels x %u rounds (%s)\n",
        std::size(covered),
        rounds,
        native ? "native and portable" : "portable");
    return 0;
}
