/**
 * @file random-program.cc
 * @brief Combines reachable opcodes with randomized arithmetic, control flow and memory effects.
 */

#include "random-program.h"

#include "asm/opt/effects.h"

#include <bit>
#include <cstring>

namespace XOS::ASM::Benchmark {
namespace {

using enum Opcode;

/**
 * @brief Mixes a case identifier using reversible operations on unsigned words.
 * @param value Unique input word.
 * @return Mixed word used both in live code and to seed subsequent choices.
 */
[[nodiscard]] Word Mix(Word value) noexcept {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/**
 * @brief Supplies finite, exactly representable floating operands of either sign.
 * @param value Random bits used to choose the magnitude and sign.
 * @param wide True for binary64.
 * @param positive True to keep square roots in domain.
 * @return Register bits for the selected operand.
 */
[[nodiscard]] Word Real(Word value, bool wide, bool positive = false) noexcept {
    const auto x = float(1 + value % 65535) / ((positive || (value & 1)) ? 128.0f : -128.0f);
    return wide ? std::bit_cast<Word>(double(x)) : std::bit_cast<std::uint32_t>(x);
}

/**
 * @brief Identifies the operations with an immediate funnel shift distance.
 * @param op Integer opcode.
 * @return True when the immediate is consumed as a shift count.
 */
[[nodiscard]] bool Funnel(Opcode op) noexcept {
    return op == FUNNEL_LEFT || op == FUNNEL_RIGHT || op == FUNNEL_LEFT32 || op == FUNNEL_RIGHT32;
}

}

/**
 * @brief Advances a SplitMix64 stream that belongs to one program only.
 * @return Next pseudo-random word.
 */
Word RandomProgram::Next() noexcept {
    state_ += 0x9e3779b97f4a7c15ULL;
    return Mix(state_);
}

/**
 * @brief Carries a running value through random operations and read-modify-write destinations.
 * @param length Number of steps in this chain.
 */
void RandomProgram::Chain(unsigned length) noexcept {
    /*
     * Registers two and three always contain pointers. Keep them out of
     * arithmetic and reserve register 63 for the implicit carry chain.
     */
    constexpr std::uint8_t kTemps[] = {4, 4, 5, 7, 8, 9, 57, 60, 61, 62};
    constexpr Opcode       kExtra[] = {
        MUL_ADD,
        MUL_ADD32,
        MUL_HIGH,
        SMUL_HIGH,
        SELECT,
        ADD_OVERFLOW,
        SUB_OVERFLOW32,
        MUL_OVERFLOW,
        SEXT16,
        ZEXT32};
    for (unsigned i = 0; i < length; ++i) {
        const Word bits = Next();
        const auto op =
            bits & 7
                ? Opcode(
                      unsigned(ADD) + (bits >> 8) % (unsigned(FUNNEL_RIGHT32) - unsigned(ADD) + 1))
                : kExtra[(bits >> 8) % std::size(kExtra)];
        const auto         dest  = kTemps[(bits >> 24) % std::size(kTemps)];
        const std::uint8_t other = (bits >> 32) % 3 == 0 ? 1 : (bits & 16) ? 5 : 0;
        const bool swap = (bits & 32) && (Detail::Reads({op, dest, 4, other}) & Detail::Bit(other));
        code_.Emit(
            {op,
             dest,
             swap ? other : std::uint8_t{4},
             swap ? std::uint8_t{4} : other,
             Funnel(op) ? Next() : 0});
        if (dest != 4) {
            code_.Emit({XOR, 4, 4, dest});
        }
        if (Detail::UsesCarry(op)) {
            code_.Emit({ADD, 4, 4, 63});
        }
    }
}

/**
 * @brief Mixes patterns that trigger distinct rewrite rules into the generated instruction stream.
 * @param atomic True to exclude byte accesses through the atomic argument.
 */
void RandomProgram::Pattern(bool atomic) noexcept {
    const auto choice = Next() % 12;
    if (choice == 0 && !atomic) {
        /*
         * Four loads per input all precede the stores. Sometimes leave
         * one scalar result live to test rejection of an unsafe pack.
         */
        constexpr Opcode kOps[] = {ADD32, SUB32, MUL32, AND32, OR32, XOR32};
        const auto       op     = kOps[Next() % std::size(kOps)];
        const auto       out    = static_cast<std::uint8_t>(2 + Next() % 2);
        for (unsigned i = 0; i < 4; ++i) {
            code_.Emit({LOAD32, 14, 2, 0, 4 * i})
                .Emit({LOAD32, 15, 3, 0, 4 * i})
                .Emit({op, static_cast<std::uint8_t>(16 + i), 14, 15});
        }
        for (unsigned i = 0; i < 4; ++i) {
            code_.Emit({STORE32, 0, out, static_cast<std::uint8_t>(16 + i), 4 * i});
        }
        if (Next() % 4 == 0) {
            code_.Emit({ADD, 4, 4, 17});
        }
    } else if (choice == 1) {
        Control();
    } else if (choice == 2) {
        code_.Emit({ADD, 7, 4, 1}).Emit({SUB, 4, 7, 1});
    } else if (choice == 3) {
        code_.Emit({XOR, 7, 4, 1}).Emit({XOR, 8, 1, 4}).Emit({ADD, 4, 7, 8});
    } else if (choice == 4) {
        code_.Emit({CONSTANT, 7, 0, 0, 2}).Emit({MUL, 4, 4, 7});
    } else if (choice == 5) {
        code_.Emit({CONSTANT, 7, 0, 0, Word{1} << (Next() & 63)})
            .Emit({Next() & 1 ? UREM : UDIV, 4, 4, 7});
    } else if (choice == 6) {
        code_.Emit({LOCAL, 12, 0, 0, 8 * (Next() % 32)})
            .Emit({STORE64, 0, 12, 4})
            .Emit({LOAD64, 4, 12});
    } else if (choice == 7) {
        /*
         * A different address register can still point into the first
         * store. Its write must block forwarding from the older access.
         */
        const Word offset = Next() % 16;
        code_.Emit({STORE32, 0, 2, 4, offset});
        if (!atomic && (Next() & 1)) {
            code_.Emit({STORE16, 0, 3, 1, offset});
        }
        code_.Emit({LOAD_S32, 4, 2, 0, offset});
    } else if (choice == 8) {
        code_.Emit({MOVE, 7, 4}).Emit({ADD, 4, 7, 1});
    } else if (choice == 9) {
        code_.Emit({XOR, 7, 0, 0})
            .Emit({JUMP_ZERO, 0, 7, 0, 91})
            .Emit({STORE64, 0, 2, 4})
            .Emit({LABEL, 0, 0, 0, 91});
    } else if (choice == 10) {
        code_.Emit({CONSTANT, 7, 0, 0, Next() & 1})
            .Emit({JUMP_ZERO, 0, 7, 0, 92})
            .Emit({ADD, 4, 4, 1})
            .Emit({LABEL, 0, 0, 0, 92});
    }
}

/**
 * @brief Emits one bounded back edge or a diamond with a live join.
 */
void RandomProgram::Control() noexcept {
    if (Next() & 1) {
        /*
         * Keep the induction register private. The invariant consumes
         * two runtime inputs, so constant folding cannot remove it.
         */
        code_.Emit({CONSTANT, 50, 0, 0, 2 + Next() % 4})
            .Emit({CONSTANT, 51, 0, 0, 1})
            .Emit({LABEL, 0, 0, 0, 90})
            .Emit({ADD, 52, 0, 1})
            .Emit({XOR, 4, 4, 52})
            .Emit({SUB, 50, 50, 51})
            .Emit({JUMP_NONZERO, 0, 50, 0, 90});
    } else {
        code_.Emit({JUMP_ZERO, 0, 1, 0, 90})
            .Emit({ADD, 4, 4, 0})
            .Emit({JUMP, 0, 0, 0, 91})
            .Emit({LABEL, 0, 0, 0, 90})
            .Emit({SUB, 4, 4, 0})
            .Emit({LABEL, 0, 0, 0, 91});
    }
}

/**
 * @brief Supplies floating inputs without introducing unconstrained NaN payload comparisons.
 * @param op Scalar arithmetic, comparison or conversion opcode.
 */
void RandomProgram::Floating(Opcode op) noexcept {
    const bool wide = (op >= F64_ADD && op <= F64_TO_U64) || op == F64_TO_F32;
    const bool integer =
        (op >= F32_FROM_S64 && op <= F32_FROM_U32) || (op >= F64_FROM_S64 && op <= F64_FROM_U32);
    if (integer) {
        code_.Emit({MOVE, 8, 4});
    } else {
        code_.Emit({CONSTANT, 8, 0, 0, Real(Next(), wide, op == F32_SQRT || op == F64_SQRT)});
    }
    code_.Emit({CONSTANT, 9, 0, 0, Real(Next(), wide)});
    const auto d = static_cast<std::uint8_t>(8 + Next() % 3);
    if (d == 10 && (op == F32_FMA || op == F64_FMA)) {
        code_.Emit({CONSTANT, d, 0, 0, Real(Next(), wide)});
    }
    code_.Emit({op, d, 8, 9}).Emit({XOR, 4, 4, d});
}

/**
 * @brief Combines memory, vector operations and a scalar use of the resulting group.
 * @param op Vector opcode to execute.
 */
void RandomProgram::Vector(Opcode op) noexcept {
    /*
     * Bias toward the native four-lane path but include every valid
     * width, partial group overlap and lane at the end of the input.
     */
    const bool             common     = Next() & 1;
    const unsigned         bytes      = common ? 16 : 8u << (Next() % 4);
    const bool             extend     = op == V_EXTEND || op == V_EXTEND_SIGNED;
    const unsigned         width      = common         ? 4
                                        : op >= V_FADD ? 4u << (Next() % 2)
                                                       : 1u << (Next() % (extend ? 3 : 4));
    const auto             layout     = VectorLayout(bytes, width);
    const auto             lane       = VectorLayout(bytes, width, Next() % (bytes / width));
    constexpr std::uint8_t kResults[] = {20, 21, 30, 40};
    const auto             d          = kResults[Next() % std::size(kResults)];
    if (op >= V_FADD) {
        /*
         * Use two nonzero splats to keep division finite for both widths.
         */
        code_.Emit({CONSTANT, 10, 0, 0, Real(Next(), width == 8)})
            .Emit({CONSTANT, 11, 0, 0, Real(Next(), width == 8)})
            .Emit({V_SPLAT, 20, 10, 0, layout})
            .Emit({V_SPLAT, 30, 11, 0, layout});
    } else if (op != V_LOAD && op != V_SPLAT) {
        code_.Emit({V_LOAD, 20, 2, 0, layout});
        if (Detail::VectorRight(op) && op != V_STORE) {
            code_.Emit({V_LOAD, 30, 3, 0, layout});
        }
    }
    switch (op) {
    case V_STORE:          code_.Emit({V_STORE, 0, 3, 20, layout}).Emit({LOAD64, 4, 3}); return;
    case V_EXTRACT:
    case V_EXTRACT_SIGNED:
    case V_SIGN:           code_.Emit({op, 7, 20, 0, lane}).Emit({XOR, 4, 4, 7}); return;
    case V_LOAD:           code_.Emit({V_LOAD, d, 2, 0, layout}); break;
    case V_SPLAT:          code_.Emit({op, d, 4, 0, layout}); break;
    case V_INSERT:         code_.Emit({op, d, 20, 4, lane}); break;
    default:               code_.Emit({op, d, 20, 30, layout}); break;
    }
    code_.Emit({V_STORE, 0, 3, d, layout}).Emit({V_EXTRACT, 7, d, 0, lane}).Emit({XOR, 4, 4, 7});
}

/**
 * @brief Keeps the designated operation on every path and makes its result observable.
 * @param op Selected public operation.
 */
void RandomProgram::Anchor(Opcode op) noexcept {
    if (op >= V_COPY) {
        Vector(op);
    } else if (op >= ATOMIC_LOAD8) {
        /*
         * Vary success and failure of strong compare exchange. The memory
         * object is initialized with the first input for every width.
         */
        const auto kind = Detail::AtomicKind(op);
        code_.Emit({MOVE, 8, static_cast<std::uint8_t>(Next() & 1 ? 0 : 4)}).Emit({op, 8, 3, 4});
        if (kind != 1) {
            code_.Emit({XOR, 4, 4, 8});
        }
    } else if (op >= F32_ADD && op <= F64_TO_F32) {
        Floating(op);
    } else if (op == CALL || op == TAIL_CALL) {
        code_.Emit({MOVE, 40, 4})
            .Emit({MOVE, 41, 0})
            .Emit({MOVE, 42, 1})
            .Emit({MOVE, 43, 5})
            .Emit({CONSTANT, 44, 0, 0, reinterpret_cast<Word>(&RecordCall)});
        if (op == CALL) {
            code_.Emit({CALL, 40, 40, 44}).Emit({CALL, 4, 40, 44});
        } else {
            code_.Emit({TAIL_CALL, 0, 40, 44});
        }
    } else if (op == LOCAL) {
        const Word offset = 8 * (Next() % 32);
        code_.Emit({LOCAL, 10, 0, 0, offset})
            .Emit({LOCAL, 11})
            .Emit({STORE64, 0, 10, 4})
            .Emit({LOAD64, 4, 11, 0, offset});
    } else if (op == JUMP || op == JUMP_ZERO || op == JUMP_NONZERO) {
        code_.Emit({op, 0, 1, 0, 93}).Emit({XOR, 4, 4, 0}).Emit({LABEL, 0, 0, 0, 93});
    } else if (op == LABEL || op == NOP || op == FENCE) {
        code_.Emit({op});
    } else if (op == RETURN) {
        code_.Emit({RETURN, 0, 4});
    } else if (op == PREFETCH) {
        code_.Emit({op, 0, 2, 0, Next() % 4});
    } else if (op == STORE8 || op == STORE16 || op == STORE32 || op == STORE64) {
        code_.Emit({op, 0, 2, 4, Next() % 32});
    } else if (
        (op >= LOAD8 && op <= LOAD_S8) || (op >= LOAD16 && op <= LOAD_S16) ||
        (op >= LOAD32 && op <= LOAD_S32) || op == LOAD64) {
        code_.Emit({op, 9, 2, 0, Next() % 32}).Emit({XOR, 4, 4, 9});
    } else if (op == CONSTANT) {
        code_.Emit({op, 4, 0, 0, Next()});
    } else {
        code_.Emit({op, 4, 4, 1, Funnel(op) ? Next() : 0});
        if (Detail::UsesCarry(op)) {
            code_.Emit({XOR, 4, 4, 63});
        }
    }
}

/**
 * @brief Creates independent instructions and data from a stable global index.
 * @param index Program identifier used for reproduction.
 * @param memory Live effects storage shared only by sequential replays of this case.
 * @param args Incoming scalar words and addresses.
 * @return Borrowed instruction view valid for the rest of the builder's lifetime.
 */
std::span<const Instruction>
RandomProgram::Generate(Word index, Effects& memory, std::array<Word, 4>& args) noexcept {
    /*
     * Interleave all public operations. A reversible seed in the first
     * instruction keeps distinct case IDs distinct even with repeated operands.
     */
    const auto op     = Opcode(index % kOperations);
    const bool atomic = op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64;
    state_            = Mix(index + 0x6a09e667f3bcc909ULL);
    code_.Emit({CONSTANT, 5, 0, 0, state_}).Emit({XOR, 4, 0, 5});
    memory = {};
    for (std::size_t i = 0; i < memory.bytes_.size(); i += sizeof(Word)) {
        const auto value = Next();
        std::memcpy(memory.bytes_.data() + i, &value, sizeof(value));
    }
    constexpr Word kEdges[] = {0, 1, 2, 31, 32, 63, 64, ~Word{0}, Word{1} << 63, 0x100000000};
    args[0]                 = Next();
    args[1]                 = (Next() & 1) ? Next() : kEdges[Next() % std::size(kEdges)];
    args[2]                 = reinterpret_cast<Word>(memory.bytes_.data() + 16 + Next() % 16);
    args[3]                 = reinterpret_cast<Word>(memory.bytes_.data() + 16 + Next() % 96);
    if (atomic) {
        memory.byte_           = static_cast<std::uint8_t>(args[0]);
        memory.half_           = static_cast<std::uint16_t>(args[0]);
        memory.word_           = static_cast<std::uint32_t>(args[0]);
        memory.full_           = args[0];
        const Word addresses[] = {
            reinterpret_cast<Word>(&memory.byte_),
            reinterpret_cast<Word>(&memory.half_),
            reinterpret_cast<Word>(&memory.word_),
            reinterpret_cast<Word>(&memory.full_)};
        args[3] = addresses[(unsigned(op) - unsigned(ATOMIC_LOAD8)) / 5];
    }
    Chain(2 + Next() % 7);
    Pattern(atomic);
    Anchor(op);
    if (op != TAIL_CALL) {
        Chain(Next() % 4);
        code_.Emit({ADD, 4, 4, 5}).Emit({RETURN, 0, 4});
    }
    return code_.Instructions();
}

}
