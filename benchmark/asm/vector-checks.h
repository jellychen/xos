/**
 * @file vector-checks.h
 * @brief Exercises vector aliasing, unaligned addresses and untouched memory on each native ABI.
 */

#ifndef XOS_BENCHMARK_ASM_VECTOR_CHECKS_H
#define XOS_BENCHMARK_ASM_VECTOR_CHECKS_H

#include "asm/compiler.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace XOS::ASM::Benchmark {

/**
 * @brief Checks all output lanes with an independently computed scalar result.
 * @param op Binary operation under test, including indexed shuffle.
 * @param dest First result slot, possibly overlapping either input.
 * @param level Compilation policy applied to the unchanged source program.
 */
inline void CheckVectorAliases(Opcode op, std::uint8_t dest, Optimization level) {
    using enum Opcode;

    /*
     * Read back both halves in reverse order. Slot five overlaps the end of
     * the first input and the start of the second when used as the destination.
     */
    constexpr Word kLayout = VectorLayout(16, 4);
    const auto     next    = static_cast<std::uint8_t>(dest + 1);
    const auto     code    = CompileFunction(
        {
            {V_LOAD, 4, 0, 0, kLayout},
            {V_LOAD, 6, 1, 0, kLayout},
            {op, dest, 4, 6, kLayout},
            {V_STORE, 0, 2, dest, kLayout},
            {SUB, 3, next, dest},
            {RETURN, 0, 3}
    },
        level);
    const auto entry = code.Entry<NativeFunction>();
    if (!entry) {
        std::fprintf(
            stderr,
            "Vector alias compilation failed for opcode %u at level %u\n",
            unsigned(op),
            unsigned(level));
        std::exit(1);
    }

    /*
     * Slide both sources and the destination through every alignment. Use
     * finite nonzero floating operands and invalid full-width shuffle indices.
     */
    using Lanes = std::array<std::uint32_t, 4>;
    for (unsigned offset = 0; offset < 16; ++offset) {
        Lanes x{}, y{}, expected{};
        for (unsigned i = 0; i < 4; ++i) {
            x[i] = (0xfee18003u + i * 0x25745113u) ^ (offset * 0x1934747u);
            y[i] = 0xacab8505u + i * 0x1234567u - offset;
            if (op == V_SHUFFLE) {
                constexpr Lanes kIndices{3, 0, 0xffffffffu, 0x40000002u};
                y[i] = kIndices[(i + offset) % 4];
            } else if (op >= V_FADD) {
                x[i] = std::bit_cast<std::uint32_t>(float(5 + i + offset));
                y[i] = std::bit_cast<std::uint32_t>(float(2 + i));
            }
        }

        /*
         * All shuffle elements must see the original snapshot, even when the
         * result shares the index register. Arithmetic wraps in 32 bits.
         */
        for (unsigned i = 0; i < 4; ++i) {
            const auto a = x[i], b = y[i];
            switch (op) {
            case V_ADD:     expected[i] = a + b; break;
            case V_SUB:     expected[i] = a - b; break;
            case V_MUL:     expected[i] = a * b; break;
            case V_AND:     expected[i] = a & b; break;
            case V_OR:      expected[i] = a | b; break;
            case V_XOR:     expected[i] = a ^ b; break;
            case V_SHUFFLE: expected[i] = b < 4 ? x[b] : 0; break;
            default:        {
                const auto p = std::bit_cast<float>(a), q = std::bit_cast<float>(b);
                expected[i] = std::bit_cast<std::uint32_t>(
                    op == V_FADD   ? p + q
                    : op == V_FSUB ? p - q
                    : op == V_FMUL ? p * q
                                   : p / q);
            }
            }
        }

        /*
         * Distinct canary bytes on each side detect stores outside the requested
         * range. Bit casting preserves the guest's native word order.
         */
        alignas(16) std::array<unsigned char, 48> left{}, right{}, actual{};
        actual.fill(0xa5);
        auto wanted = actual;
        std::memcpy(left.data() + offset, x.data(), 16);
        std::memcpy(right.data() + 15 - offset, y.data(), 16);
        std::memcpy(wanted.data() + 16 + offset, expected.data(), 16);
        const auto halves = std::bit_cast<std::array<Word, 2>>(expected);
        const auto value  = entry(
            reinterpret_cast<Word>(left.data() + offset),
            reinterpret_cast<Word>(right.data() + 15 - offset),
            reinterpret_cast<Word>(actual.data() + 16 + offset),
            0);
        if (value != halves[1] - halves[0] || actual != wanted) {
            std::fprintf(
                stderr,
                "Vector alias mismatch opcode=%u level=%u slot=%u offset=%u\n",
                unsigned(op),
                unsigned(level),
                unsigned(dest),
                offset);
            std::exit(1);
        }
    }
}

/**
 * @brief Checks every lane with an overlapping insert, extraction and in-place extension.
 * @param level Optimization policy shared by the compiled test entries.
 */
inline void CheckVectorConversions(Optimization level) {
    using enum Opcode;

    /*
     * The first pair covers both sides of the signed boundary. Keep the
     * upper half of the replacement nonzero to detect a wrong endian offset.
     */
    using Lanes                  = std::array<std::uint32_t, 4>;
    constexpr Word  kLayout      = VectorLayout(16, 4);
    constexpr Word  kReplacement = 0x12345678f1234567ULL;
    constexpr Lanes kInput{0x80000001, 0x7ffffffe, 0xaaaaaaaa, 0x55555555};
    for (bool sign : {false, true}) {
        /*
         * Writing r5 overlaps the high half of the input. Extracting to r6
         * then overwrites the second word of the new group after the store.
         */
        for (unsigned lane = 0; lane < 4; ++lane) {
            const auto layout = VectorLayout(16, 4, lane);
            const auto code   = CompileFunction(
                {
                    {V_LOAD, 4, 0, 0, kLayout},
                    {V_INSERT, 5, 4, 1, layout},
                    {V_STORE, 0, 2, 5, kLayout},
                    {sign ? V_EXTRACT_SIGNED : V_EXTRACT, 6, 5, 0, layout},
                    {RETURN, 0, 6}
            },
                level);
            const auto entry = code.Entry<NativeFunction>();
            Lanes      actual{}, expected = kInput;
            expected[lane]    = static_cast<std::uint32_t>(kReplacement);
            const Word result = sign ? 0xfffffffff1234567ULL : 0xf1234567ULL;
            if (!entry ||
                entry(
                    reinterpret_cast<Word>(kInput.data()),
                    kReplacement,
                    reinterpret_cast<Word>(actual.data()),
                    0) != result ||
                actual != expected) {
                std::fprintf(
                    stderr,
                    "Vector conversion mismatch level=%u lane=%u signed=%d\n",
                    unsigned(level),
                    lane,
                    sign);
                std::exit(1);
            }
        }

        /*
         * In-place widening must consume both words before the first write.
         * A subsequent sign-mask calculation reads the result in memory order.
         */
        const auto code = CompileFunction(
            {
                {V_LOAD, 4, 0, 0, kLayout},
                {sign ? V_EXTEND_SIGNED : V_EXTEND, 4, 4, 0, kLayout},
                {V_STORE, 0, 1, 4, kLayout},
                {V_SIGN, 4, 4, 0, kLayout},
                {RETURN, 0, 4}
        },
            level);
        const auto                entry = code.Entry<NativeFunction>();
        const std::array<Word, 2> expected{
            sign ? 0xffffffff80000001ULL : 0x80000001ULL, 0x7ffffffeULL};
        std::array<Word, 2> actual{};
        const Word          mask = sign ? 3 : std::endian::native == std::endian::big ? 2 : 1;
        if (!entry ||
            entry(
                reinterpret_cast<Word>(kInput.data()),
                reinterpret_cast<Word>(actual.data()),
                0,
                0) != mask ||
            actual != expected) {
            std::fprintf(
                stderr, "Vector widening mismatch level=%u signed=%d\n", unsigned(level), sign);
            std::exit(1);
        }
    }
}

/**
 * @brief Checks a store at a control-flow join after two different packed results.
 * @param level Optimization policy under test.
 */
inline void CheckVectorJoin(Optimization level) {
    using enum Opcode;

    /*
     * The last emitted vector is not necessarily the last one executed.
     * The alternate path deliberately leaves an unrelated value in the
     * volatile vector register while preserving the value in r4 and r5.
     */
    constexpr Word kLayout = VectorLayout(16, 4);
    const auto     code    = CompileFunction(
        {
            {V_SPLAT, 4, 1, 0, kLayout},
            {V_LOAD, 6, 2, 0, kLayout},
            {JUMP_ZERO, 0, 0, 0, 7},
            {V_SPLAT, 4, 3, 0, kLayout},
            {LABEL, 0, 0, 0, 7},
            {V_STORE, 0, 2, 4, kLayout},
            {RETURN, 0, 6}
    },
        level);
    const auto entry = code.Entry<NativeFunction>();
    for (unsigned path = 0; path < 2; ++path) {
        std::array<Word, 2> data{71, 73};
        const Word          expected = path ? 0x0000000b0000000bULL : 0x0000000500000005ULL;
        if (!entry || entry(path, 5, reinterpret_cast<Word>(data.data()), 11) != 71 ||
            data[0] != expected || data[1] != expected) {
            std::fprintf(stderr, "Vector join mismatch level=%u path=%u\n", unsigned(level), path);
            std::exit(1);
        }
    }
}

/**
 * @brief Requires in-place, overlapping and independent outputs at every optimization level.
 */
inline void CheckVectorLayouts() {
    using enum Opcode;

    /*
     * Full and partial aliases stress source lifetimes. Independent outputs
     * additionally exercise register reuse when both inputs die together.
     */
    constexpr Opcode kOperations[] = {
        V_ADD, V_SUB, V_MUL, V_AND, V_OR, V_XOR, V_SHUFFLE, V_FADD, V_FSUB, V_FMUL, V_FDIV};
    constexpr std::uint8_t kDestinations[] = {4, 5, 6, 8};
    constexpr Optimization kLevels[]       = {
        Optimization::NONE, Optimization::FAST, Optimization::BALANCED, Optimization::AGGRESSIVE};
    for (const auto level : kLevels) {
        CheckVectorConversions(level);
        CheckVectorJoin(level);
        for (const auto op : kOperations) {
            for (const auto dest : kDestinations) {
                CheckVectorAliases(op, dest, level);
            }
        }
    }
}

}

#endif
