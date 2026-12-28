/**
 * @file llvm-opcodes.cc
 * @brief Differential and timing tests for every public opcode using independent Clang functions.
 */

#include "packing.h"
#include "trace-emission.h"
#include "vector-checks.h"
#include "asm/compiler.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

namespace {
using namespace XOS::ASM;
using enum Opcode;
using U32                    = std::uint32_t;
using S32                    = std::int32_t;
using S64                    = std::int64_t;
using Lanes                  = std::array<U32, 4>;
constexpr unsigned kCount    = static_cast<unsigned>(V_FDIV) + 1;
constexpr Word     kConstant = 0xb93460268ULL;
constexpr Word     kLayout   = VectorLayout(16, 4);
constexpr Word     kLane     = VectorLayout(16, 4, 2);

/**
 * @brief Converts an opcode into its zero-based table index.
 * @param op Validated operation code.
 * @return Index in declaration order.
 */
constexpr unsigned Index(Opcode op) {
    return static_cast<unsigned>(op);
}

/**
 * @brief Typed atomic storage avoids treating byte buffers as live atomic objects.
 */
struct Memory {
    /**
     * @brief Four packed lanes shared by scalar and vector memory probes.
     */
    alignas(16) Lanes lanes_;

    /**
     * @brief Separate objects for naturally aligned atomic accesses at each width.
     */
    std::uint8_t  byte_;
    std::uint16_t half_;
    U32           word_;
    Word          double_word_;

    /**
     * @brief Compares all observable fields while ignoring structure padding.
     * @param other Storage from the matching reference call.
     * @return True when all lane and atomic values match.
     */
    [[nodiscard]] bool operator==(const Memory& other) const = default;

    /**
     * @brief Selects properly typed storage for an atomic access or a full vector.
     * @param op Validated operation code.
     * @return Borrowed address valid while this storage remains in place.
     */
    Word Address(Opcode op) {
        if (op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64) {
            switch ((Index(op) - Index(ATOMIC_LOAD8)) / 5) {
            case 0:  return reinterpret_cast<Word>(&byte_);
            case 1:  return reinterpret_cast<Word>(&half_);
            case 2:  return reinterpret_cast<Word>(&word_);
            default: return reinterpret_cast<Word>(&double_word_);
            }
        }
        return reinterpret_cast<Word>(&lanes_);
    }
};

/**
 * @brief Exercises indirect calls with three observable argument words.
 * @param a First input word.
 * @param b Second input word.
 * @param c Third ABI word, unused for vector operations.
 * @param d Address of the vector storage, unused by the scalar callback.
 * @return Mixed argument bits.
 */
[[gnu::noinline]] Word Callback(Word a, Word b, Word c, [[maybe_unused]] Word d) {
    return (a ^ c) + b;
}

/**
 * @brief Reads a scalar without imposing alignment or type-punning requirements.
 * @param address Valid byte address of the requested scalar type.
 * @return Loaded bits extended according to the scalar type.
 */
template <class T>
Word Read(Word address) {
    T v;
    std::memcpy(&v, reinterpret_cast<void*>(address), sizeof(v));
    return static_cast<Word>(v);
}

/**
 * @brief Stores the low bits of a scalar without requiring an aligned destination.
 * @param address Valid byte address of the requested scalar type.
 * @param value Input word truncated to the selected storage width.
 * @return Original input word before truncation.
 */
template <class T>
Word Write(Word address, Word value) {
    T v = static_cast<T>(value);
    std::memcpy(reinterpret_cast<void*>(address), &v, sizeof(v));
    return value;
}

template <class F>
using Bits = std::conditional_t<sizeof(F) == 4, U32, Word>;

/**
 * @brief Decodes the low bits of an argument as a floating-point value.
 * @param w Word containing the floating representation.
 * @return Decoded floating value.
 */
template <class F>
F Real(Word w) {
    return std::bit_cast<F>(static_cast<Bits<F>>(w));
}

/**
 * @brief Preserves the complete floating representation in an unsigned word.
 * @param f Floating-point value to encode.
 * @return Zero-extended floating bits.
 */
template <class F>
Word Encode(F f) {
    return std::bit_cast<Bits<F>>(f);
}

/*
 * Produce a separate function for each operation. Dispatch is outside timed calls.
 */
#define PARAMETERS                                                             \
    [[maybe_unused]] Word a, [[maybe_unused]] Word b, [[maybe_unused]] Word c, \
        [[maybe_unused]] Word d
#define REF(name, ...) \
    case name: return +[](PARAMETERS) -> Word { return (__VA_ARGS__); }
#define INT(name, ...)                             \
    case name:                                     \
        return +[](PARAMETERS) -> Word {           \
            [[maybe_unused]] const U x = a, y = b; \
            [[maybe_unused]] const S l = x, r = y; \
            return static_cast<U>(__VA_ARGS__);    \
        }

/**
 * @brief Selects the reference function for a normalized integer operation.
 * @param op Validated operation code.
 * @return Static function address or null for an unsupported operation.
 */
template <class U>
NativeFunction* Integer(Opcode op) {
    using S                   = std::make_signed_t<U>;
    constexpr unsigned kWidth = 8 * sizeof(U);
    switch (op) {
        INT(ADD, x + y);
        INT(SUB, x - y);
        INT(MUL, x * y);
        INT(UDIV, y ? x / y : 0);
        INT(UREM, y ? x % y : x);
        INT(SDIV, !r ? 0 : r == -1 ? U(0) - x : static_cast<U>(l / r));
        INT(SREM, !r ? x : r == -1 ? U(0) : static_cast<U>(l % r));
        INT(NEG, -x);
        INT(AND, x & y);
        INT(OR, x | y);
        INT(XOR, x ^ y);
        INT(NOT, ~x);
        INT(SHL, x << (y % kWidth));
        INT(LSHR, x >> (y % kWidth));
        INT(ASHR, l >> (y % kWidth));
        INT(ROTL, std::rotl(x, static_cast<int>(y % kWidth)));
        INT(ROTR, std::rotr(x, static_cast<int>(y % kWidth)));
        INT(CLZ, std::countl_zero(x));
        INT(CTZ, std::countr_zero(x));
        INT(POPCOUNT, std::popcount(x));
        INT(REVERSE, kWidth == 64 ? __builtin_bswap64(x) : __builtin_bswap32(x));
        INT(EQ, x == y);
        INT(NE, x != y);
        INT(ULT, x < y);
        INT(ULE, x <= y);
        INT(SLT, l < r);
        INT(SLE, l <= r);
        INT(MIN, std::min(l, r));
        INT(MAX, std::max(l, r));
        INT(FUNNEL_LEFT, (x << 13) | (y >> (kWidth - 13)));
        INT(FUNNEL_RIGHT, (x >> 13) | (y << (kWidth - 13)));
    case ADC:
    case SBB: {
        /*
         * Also check the implicit r63 output via an observable write.
         */
        if (op == ADC) {
            return +[](PARAMETERS) -> Word {
                U    p, v;
                bool carry = __builtin_add_overflow(U(a), U(b), &p);
                carry |= __builtin_add_overflow(p, U(c & 1), &v);
                Write<Word>(d, carry);
                return v;
            };
        }
        return +[](PARAMETERS) -> Word {
            U    p, v;
            bool borrow = __builtin_sub_overflow(U(a), U(b), &p);
            borrow |= __builtin_sub_overflow(p, U(c & 1), &v);
            Write<Word>(d, borrow);
            return v;
        };
    }
    default: return nullptr;
    }
}

#define FP(name, ...)                                                \
    case F32_##name:                                                 \
        return +[](PARAMETERS) -> Word {                             \
            [[maybe_unused]] const F x = Real<F>(a), y = Real<F>(b); \
            return (__VA_ARGS__);                                    \
        }

/**
 * @brief Selects a floating reference using the single-precision opcode numbering.
 * @param normalized Operation mapped to its F32 counterpart.
 * @return Static function address or null for an unknown operation.
 */
template <class F>
NativeFunction* Floating(Opcode normalized) {
    switch (normalized) {
        FP(ADD, Encode(x + y));
        FP(SUB, Encode(x - y));
        FP(MUL, Encode(x * y));
        FP(DIV, Encode(x / y));
        FP(NEG, Encode(-x));
        FP(ABS, Encode(std::abs(x)));
        FP(SQRT, Encode(std::sqrt(x)));
        FP(MIN, Encode(std::fmin(x, y)));
        FP(MAX, Encode(std::fmax(x, y)));
        FP(COPYSIGN, Encode(std::copysign(x, y)));
        FP(FMA, Encode(std::fma(x, y, Real<F>(c))));
        FP(FROM_S64, Encode(F(S64(a))));
        FP(FROM_U64, Encode(F(a)));
        FP(FROM_S32, Encode(F(S32(a))));
        FP(FROM_U32, Encode(F(U32(a))));
        FP(EQ, x == y);
        FP(NE, x != y);
        FP(LT, x < y);
        FP(LE, x <= y);
        FP(GT, x > y);
        FP(GE, x >= y);
        FP(ORDERED, !std::isunordered(x, y));
        FP(UNORDERED, std::isunordered(x, y));
        FP(TO_S32, U32(S32(x)));
        FP(TO_U32, U32(x));
        FP(TO_S64, S64(x));
        FP(TO_U64, Word(x));
    default: return nullptr;
    }
}

/**
 * @brief Selects a sequentially consistent reference for the chosen atomic width.
 * @param kind Atomic operation index within its width group.
 * @return Static function address or null for an unknown atomic kind.
 */
template <class U>
NativeFunction* Atomic(unsigned kind) {
    switch (kind) {
        REF(0, std::atomic_ref<U>(*reinterpret_cast<U*>(d)).load());
    case 1:
        return +[](PARAMETERS) -> Word {
            std::atomic_ref<U>(*reinterpret_cast<U*>(d)).store(U(a));
            return a;
        };
        REF(2, std::atomic_ref<U>(*reinterpret_cast<U*>(d)).exchange(U(a)));
        REF(3, std::atomic_ref<U>(*reinterpret_cast<U*>(d)).fetch_add(U(a)));
    case 4:
        return +[](PARAMETERS) -> Word {
            U expected = c;
            std::atomic_ref<U>(*reinterpret_cast<U*>(d)).compare_exchange_strong(expected, U(a));
            return expected;
        };
    default: return nullptr;
    }
}

/**
 * @brief Computes a vector reference from a snapshot so overlapping writes are observable.
 * @param a First input word.
 * @param b Second input word.
 * @param c Third ABI word, unused for vector operations.
 * @param d Address of the vector storage, unused by the scalar callback.
 * @return Scalar result or the first output word after any required writes.
 */
template <Opcode op>
Word Vector(Word a, Word b, [[maybe_unused]] Word c, Word d) {
    auto&       v        = *reinterpret_cast<Lanes*>(d);
    const Lanes original = v;
    const U32   y        = a;
    if constexpr (op == V_LOAD) {
        return Read<Word>(d) ^ Read<Word>(d + 8);
    } else if constexpr (op == V_STORE) {
        Write<Word>(d, a);
        Write<Word>(d + 8, b);
        return a;
    } else if constexpr (op == V_EXTRACT) {
        return v[2];
    } else if constexpr (op == V_EXTRACT_SIGNED) {
        return S32(v[2]);
    } else if constexpr (op == V_SIGN) {
        Word mask = 0;
        for (unsigned i = 0; i < 4; ++i) {
            mask |= Word(v[i] >> 31) << i;
        }
        return mask;
    } else if constexpr (op == V_EXTEND || op == V_EXTEND_SIGNED) {
        for (unsigned i = 0; i < 2; ++i) {
            Word extended = op == V_EXTEND ? Word(original[i]) : Word(S32(original[i]));
            Write<Word>(d + 8 * i, extended);
        }
    } else {
        for (unsigned i = 0; i < 4; ++i) {
            const U32 x = original[i];
            if constexpr (op == V_COPY) {
                v[i] = std::bit_cast<Lanes>(std::array<Word, 2>{a, b})[i];
            }
            if constexpr (op == V_SPLAT) {
                v[i] = y;
            }
            if constexpr (op == V_INSERT) {
                v[i] = i == 2 ? y : x;
            }
            if constexpr (op == V_SHUFFLE) {
                v[i] = y < 4 ? original[y] : 0;
            }
            if constexpr (op == V_ADD) {
                v[i] = x + y;
            }
            if constexpr (op == V_SUB) {
                v[i] = x - y;
            }
            if constexpr (op == V_MUL) {
                v[i] = x * y;
            }
            if constexpr (op == V_AND) {
                v[i] = x & y;
            }
            if constexpr (op == V_OR) {
                v[i] = x | y;
            }
            if constexpr (op == V_XOR) {
                v[i] = x ^ y;
            }
            if constexpr (op == V_FADD) {
                v[i] = Encode(Real<float>(x) + Real<float>(y));
            }
            if constexpr (op == V_FSUB) {
                v[i] = Encode(Real<float>(x) - Real<float>(y));
            }
            if constexpr (op == V_FMUL) {
                v[i] = Encode(Real<float>(x) * Real<float>(y));
            }
            if constexpr (op == V_FDIV) {
                v[i] = Encode(Real<float>(x) / Real<float>(y));
            }
        }
    }
    return Read<Word>(d);
}

/**
 * @brief Computes the high half of a double-width integer product.
 * @param a First input word.
 * @param b Second input word.
 * @return Upper 64 bits of the exact product.
 */
template <class U>
Word High(Word a, Word b) {
#if defined(__SIZEOF_INT128__)
    using Wide = std::conditional_t<std::is_signed_v<U>, __int128, unsigned __int128>;
    return static_cast<Word>((Wide(U(a)) * Wide(U(b))) >> 64);
#else
    /*
     * Base 2^16 schoolbook multiplication on targets without 128-bit integers.
     */
    Word product[8]{};
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            product[i + j] += ((a >> (16 * i)) & 65535) * ((b >> (16 * j)) & 65535);
        }
    }
    Word high = 0;
    for (unsigned i = 0; i < 7; ++i) {
        product[i + 1] += product[i] >> 16;
    }
    for (unsigned i = 8; i-- > 4;) {
        high = (high << 16) | (product[i] & 65535);
    }
    if constexpr (std::is_signed_v<U>) {
        high -= (S64(a) < 0 ? b : 0) + (S64(b) < 0 ? a : 0);
    }
    return high;
#endif
}

#define REF_OVERFLOW(name, type, operation)                                  \
    case name:                                                               \
        return +[](PARAMETERS) -> Word {                                     \
            type out;                                                        \
            return __builtin_##operation##_overflow(type(a), type(b), &out); \
        }

/**
 * @brief Resolves a separate native reference function before timing begins.
 * @param op Validated operation code.
 * @return Static reference address or null when the fixture is missing.
 */
NativeFunction* Reference(Opcode op) {
    if (op >= ADD && op <= FUNNEL_RIGHT) {
        return Integer<Word>(op);
    }
    if (op >= ADD32 && op <= FUNNEL_RIGHT32) {
        return Integer<U32>(Opcode(Index(op) - Index(ADD32) + Index(ADD)));
    }
    if (op >= F32_ADD && op <= F32_TO_U64) {
        return Floating<float>(op);
    }
    if (op >= F64_ADD && op <= F64_TO_U64) {
        return Floating<double>(Opcode(Index(op) - Index(F64_ADD) + Index(F32_ADD)));
    }
    if (op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64) {
        const unsigned n = Index(op) - Index(ATOMIC_LOAD8);
        switch (n / 5) {
        case 0: return Atomic<std::uint8_t>(n % 5);
        case 1: return Atomic<std::uint16_t>(n % 5);
        case 2: return Atomic<U32>(n % 5);
        case 3: return Atomic<Word>(n % 5);
        }
    }
    switch (op) {
    case NOP:
    case LABEL:
    case JUMP:
    case MOVE:
        REF(RETURN, a);
        REF(JUMP_ZERO, a == 0 ? b : c);
        REF(JUMP_NONZERO, a != 0 ? b : c);
        REF(CONSTANT, kConstant);
        REF(SELECT, c ? a : b);
        REF(LOCAL, a);
    case CALL:
        REF(TAIL_CALL, Callback(a, b, c, d));
        REF(ZEXT8, std::uint8_t(a));
        REF(ZEXT16, std::uint16_t(a));
        REF(ZEXT32, U32(a));
        REF(SEXT8, std::int8_t(a));
        REF(SEXT16, std::int16_t(a));
        REF(SEXT32, S32(a));
        REF(LOAD8, Read<std::uint8_t>(d));
        REF(LOAD16, Read<std::uint16_t>(d));
        REF(LOAD32, Read<U32>(d));
        REF(LOAD64, Read<Word>(d));
        REF(LOAD_S8, Read<std::int8_t>(d));
        REF(LOAD_S16, Read<std::int16_t>(d));
        REF(LOAD_S32, Read<S32>(d));
        REF(STORE8, Write<std::uint8_t>(d, a));
        REF(STORE16, Write<std::uint16_t>(d, a));
        REF(STORE32, Write<U32>(d, a));
        REF(STORE64, Write<Word>(d, a));
        REF(F32_TO_F64, Encode(double(Real<float>(a))));
        REF(F64_TO_F32, Encode(float(Real<double>(a))));
        REF(MUL_HIGH, High<Word>(a, b));
        REF(SMUL_HIGH, High<S64>(a, b));
        REF(SWAP16, __builtin_bswap16(a));
        REF(MUL_ADD, c + a * b);
        REF(MUL_ADD32, U32(c + a * b));
        REF_OVERFLOW(ADD_OVERFLOW, S64, add);
        REF_OVERFLOW(SUB_OVERFLOW, S64, sub);
        REF_OVERFLOW(MUL_OVERFLOW, S64, mul);
        REF_OVERFLOW(ADD_OVERFLOW32, S32, add);
        REF_OVERFLOW(SUB_OVERFLOW32, S32, sub);
        REF_OVERFLOW(MUL_OVERFLOW32, S32, mul);
    case PREFETCH:
        return +[](PARAMETERS) -> Word {
            __builtin_prefetch(reinterpret_cast<void*>(d), 0, 0);
            return a;
        };
    case FENCE:
        return +[](PARAMETERS) -> Word {
            std::atomic_thread_fence(std::memory_order_seq_cst);
            return a;
        };
#define VEC(name) \
    case name: return Vector<name>
        VEC(V_COPY);
        VEC(V_LOAD);
        VEC(V_STORE);
        VEC(V_SPLAT);
        VEC(V_EXTRACT);
        VEC(V_INSERT);
        VEC(V_SHUFFLE);
        VEC(V_SIGN);
        VEC(V_ADD);
        VEC(V_SUB);
        VEC(V_MUL);
        VEC(V_AND);
        VEC(V_OR);
        VEC(V_XOR);
        VEC(V_EXTEND);
        VEC(V_EXTEND_SIGNED);
        VEC(V_EXTRACT_SIGNED);
        VEC(V_FADD);
        VEC(V_FSUB);
        VEC(V_FMUL);
        VEC(V_FDIV);
    default: return nullptr;
    }
}

#undef VEC
#undef REF_OVERFLOW
#undef FP
#undef INT
#undef REF
#undef PARAMETERS

/**
 * @brief Each fixture reaches its designated opcode on every invocation.
 * @param op Validated operation code.
 * @return Owned instructions that execute the designated opcode on every call.
 */
std::vector<Instruction> Program(Opcode op) {
    switch (op) {
    case NOP:
    case LABEL:  return {{op}, {RETURN}};
    case RETURN: return {{RETURN}};
    case JUMP:
        return {
            {JUMP},
            {RETURN, 0, 1},
            {LABEL},
            {RETURN}
        };
    case JUMP_ZERO:
    case JUMP_NONZERO:
        return {
            {op},
            {RETURN, 0, 2},
            {LABEL},
            {RETURN, 0, 1}
        };
    case CONSTANT:
        return {
            {CONSTANT, 2, 0, 0, kConstant},
            {RETURN, 0, 2}
        };
    case LOCAL:
        return {
            {LOCAL, 4},
            {STORE64, 0, 4, 0},
            {LOAD64, 5, 4},
            {RETURN, 0, 5}
        };
    case TAIL_CALL:
    case CALL:      {
        std::vector<Instruction> result = {
            {CONSTANT, 4, 0, 0, reinterpret_cast<Word>(Callback)},
            {op, 5, 0, 4}
        };
        if (op == CALL) {
            result.push_back({RETURN, 0, 5});
        }
        return result;
    }
    case ADC:
    case SBB:
    case ADC32:
    case SBB32:
        return {
            {MOVE, 63, 2},
            {op, 2, 0, 1},
            {STORE64, 0, 3, 63},
            {RETURN, 0, 2}
        };
    case FUNNEL_LEFT:
    case FUNNEL_RIGHT:
    case FUNNEL_LEFT32:
    case FUNNEL_RIGHT32:
        return {
            {op, 2, 0, 1, 13},
            {RETURN, 0, 2}
        };
    case LOAD8:
    case LOAD_S8:
    case LOAD16:
    case LOAD_S16:
    case LOAD32:
    case LOAD_S32:
    case LOAD64:
        return {
            {    op, 2, 3},
            {RETURN, 0, 2}
        };
    case STORE8:
    case STORE16:
    case STORE32:
    case STORE64:
    case PREFETCH:
    case FENCE:
        return {
            {op, 0, 3, 0},
            {RETURN}
        };
    case V_COPY:
        return {
            {op, 8, 0, 0, kLayout},
            {V_STORE, 0, 3, 8, kLayout},
            {RETURN, 0, 8}
        };
    case V_LOAD:
        return {
            {op, 4, 3, 0, kLayout},
            {XOR, 2, 4, 5},
            {RETURN, 0, 2}
        };
    case V_STORE:
        return {
            {op, 0, 3, 0, kLayout},
            {RETURN}
        };
    case V_SIGN:
    case V_EXTRACT:
    case V_EXTRACT_SIGNED:
        return {
            {V_LOAD, 4, 3, 0, kLayout},
            {op, 2, 4, 0, op == V_SIGN ? kLayout : kLane},
            {RETURN, 0, 2}
        };
    default: break;
    }
    if (op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64) {
        const bool store = (Index(op) - Index(ATOMIC_LOAD8)) % 5 == 1;
        return {
            {op, 2, 3, 0},
            {RETURN, 0, static_cast<std::uint8_t>(store ? 0 : 2)}
        };
    }
    if (op >= V_COPY) {
        std::vector<Instruction> p;
        if (op == V_SPLAT) {
            p.push_back({op, 8, 0, 0, kLayout});
        } else {
            p.push_back({V_LOAD, 4, 3, 0, kLayout});
            if (op == V_INSERT) {
                p.push_back({op, 8, 4, 0, kLane});
            } else if (op == V_EXTEND || op == V_EXTEND_SIGNED) {
                p.push_back({op, 8, 4, 0, kLayout});
            } else {
                p.push_back({V_SPLAT, 6, 0, 0, kLayout});
                p.push_back({op, 8, 4, 6, kLayout});
            }
        }
        p.push_back({V_STORE, 0, 3, 8, kLayout});
        p.push_back({RETURN, 0, 8});
        return p;
    }
    return {
        {op, 2, 0, 1},
        {RETURN, 0, 2}
    };
}

/**
 * @brief Owns one generated sample and the storage used by its fourth argument.
 */
class Input {
public:

    /**
     * @brief Initial argument words, including the accumulator for ternary operations.
     */
    Word a_, b_, c_;

    /**
     * @brief Private copy so that native writes cannot change the reference values.
     */
    Memory memory_;
};

/**
 * @brief Advances the reproducible input generator.
 * @param state Nonzero generator state updated in place.
 * @return Next pseudorandom word.
 */
Word Next(Word& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

/**
 * @brief Keep conversion and square root inputs in domain for the C++ oracle.
 * @param in Sample borrowed for the duration of this call.
 * @param op Validated operation code.
 */
template <class F>
void FloatInput(Input& in, Opcode op) {
    const Word flags = in.a_;
    const F    x     = F(1 + in.a_ % 1000000) / F(128);
    const F    y     = F(1 + in.b_ % 1000000) / F(64);
    if (op < F32_FROM_S64 || op > F32_FROM_U32) {
        in.a_ = Encode(op == F32_SQRT || op >= F32_TO_S32 || (in.a_ & 1) ? x : -x);
    }
    in.b_ = Encode(in.b_ & 1 ? y : -y);
    in.c_ = Encode(F(in.c_ % 32768) / F(32));
    if (op >= F32_EQ && op <= F32_UNORDERED) {
        if ((in.c_ >> 4) % 5 == 0) {
            in.b_ = in.a_;
        }
        if ((flags & 7) == 1) {
            in.b_ = Encode(std::numeric_limits<F>::quiet_NaN());
        }
    }
}

/**
 * @brief Combines deterministic boundary pairs and pseudorandom operands.
 * @param op Validated operation code.
 * @param index Zero-based sample number.
 * @param state Nonzero generator state updated in place.
 * @return Owned sample with fresh initial storage.
 */
Input Generate(Opcode op, unsigned index, Word& state) {
    constexpr Word kEdges[] = {
        0,
        1,
        ~Word{0},
        2,
        31,
        32,
        63,
        64,
        0xffffffff,
        0x80000000,
        Word{1} << 63,
        (Word{1} << 63) - 1};
    Input v{Next(state), Next(state), Next(state), {}};
    if (index < std::size(kEdges) * std::size(kEdges)) {
        v.a_ = kEdges[index / std::size(kEdges)];
        v.b_ = kEdges[index % std::size(kEdges)];
    }
    if (op == JUMP_ZERO || op == JUMP_NONZERO) {
        if (index & 1) {
            v.a_ = 0;
        }
    }
    if (op == SELECT && (index & 1)) {
        v.c_ = 0;
    }
    if (op >= F32_ADD && op <= F32_TO_U64) {
        FloatInput<float>(v, op);
    }
    if (op >= F64_ADD && op <= F64_TO_U64) {
        FloatInput<double>(v, Opcode(Index(op) - Index(F64_ADD) + Index(F32_ADD)));
    }
    if (op == F32_TO_F64) {
        FloatInput<float>(v, F32_ADD);
    }
    if (op == F64_TO_F32) {
        FloatInput<double>(v, F32_ADD);
    }
    if (op == V_SHUFFLE) {
        v.a_ %= 6;
    }
    if (op >= V_FADD) {
        v.a_ = Encode(float(1 + v.a_ % 4096) / 16);
    }
    for (auto& x : v.memory_.lanes_) {
        x = Next(state);
        if (op >= V_FADD) {
            x = Encode(float(S32(x)) / 256);
        }
    }
    const Word value       = index & 1 ? v.c_ : Next(state);
    v.memory_.byte_        = value;
    v.memory_.half_        = value;
    v.memory_.word_        = value;
    v.memory_.double_word_ = value;
    return v;
}

/**
 * @brief Four ABI arguments with the final word pointing into the live input.
 */
using Prepared = std::array<Word, 4>;

/**
 * @brief Binds the final ABI argument to the storage owned by this sample.
 * @param in Sample borrowed for the duration of this call.
 * @param op Validated operation code.
 * @return Argument words borrowing the sample until the call completes.
 */
Prepared Prepare(Input& in, Opcode op) {
    return {in.a_, in.b_, in.c_, in.memory_.Address(op)};
}

/**
 * @brief Calls either implementation through the same four-word ABI.
 * @param fn Callable native function valid during the test.
 * @param in Prepared arguments with live backing storage.
 * @return Complete 64-bit function result.
 */
Word Invoke(NativeFunction* fn, const Prepared& in) {
    return fn(in[0], in[1], in[2], in[3]);
}

/**
 * @brief Reports the first reproducible mismatch and terminates the test.
 * @param op Validated operation code.
 * @param level Optimization policy under test.
 * @param sample Zero-based input or timing round.
 * @param kind Description of the failed comparison.
 * @param got Observed result bits.
 * @param want Expected result bits.
 */
[[noreturn]] void
Fail(Opcode op, unsigned level, unsigned sample, const char* kind, Word got, Word want) {
    std::fprintf(
        stderr,
        "opcode=%u level=%u input=%u %s got=%016llx expected=%016llx\n",
        Index(op),
        level,
        sample,
        kind,
        (unsigned long long)got,
        (unsigned long long)want);
    std::exit(1);
}

/**
 * @brief Compare all four levels against Clang, including unused lanes and bytes.
 * @param op Validated operation code.
 * @param checks Number of generated input samples.
 * @param measure Whether to time the most aggressive policy after verification.
 */
void Test(Opcode op, unsigned checks, bool measure) {
    auto       reference = Reference(op);
    const auto program   = Program(op);
    if (!reference || std::none_of(program.begin(), program.end(), [&](auto& ins) {
            return ins.opcode_ == op;
        })) {
        Fail(op, 0, 0, "missing fixture", 0, 1);
    }
    constexpr Optimization kLevels[] = {
        Optimization::NONE, Optimization::FAST, Optimization::BALANCED, Optimization::AGGRESSIVE};
    Code            codes[4];
    NativeFunction* functions[4];
    for (unsigned i = 0; i < 4; ++i) {
        codes[i]     = CompileFunction(program, kLevels[i]);
        functions[i] = codes[i].Entry<NativeFunction>();
        if (!functions[i]) {
            Fail(
                op,
                i,
                0,
                "compile status",
                unsigned(codes[i].GetStatus()),
                unsigned(Status::READY));
        }
    }
    Word seed = 0x683fea31c3c06053ULL + Index(op);
    for (unsigned i = 0; i < checks; ++i) {
        Input      original = Generate(op, i, seed);
        auto       oracle   = original;
        const Word expected = Invoke(reference, Prepare(oracle, op));
        for (unsigned j = 0; j < 4; ++j) {
            auto       actual = original;
            const Word result = Invoke(functions[j], Prepare(actual, op));
            if (result != expected) {
                Fail(op, j, i, "return", result, expected);
            }
            if (!(oracle.memory_ == actual.memory_)) {
                Fail(op, j, i, "memory mismatch", result, expected);
            }
        }
    }
    if (!measure) {
        return;
    }
    using Clock                = std::chrono::steady_clock;
    constexpr unsigned kRounds = 7, kBatch = 256;
#if defined(XOS_ASM_GUEST_OPCODES)
    constexpr unsigned kCountPerRound = 1024;
#else
    constexpr unsigned kCountPerRound = 32768;
#endif
    Input    original[kBatch], live[kBatch];
    Prepared args[kBatch];
    for (unsigned i = 0; i < kBatch; ++i) {
        original[i] = Generate(op, i + 256, seed);
        live[i]     = original[i];
        args[i]     = Prepare(live[i], op);
    }
    NativeFunction* volatile entries[] = {functions[3], reference};
    std::array<double, kRounds> times[2]{};
    Word                        expected = 0;
    for (unsigned round = 0; round <= kRounds; ++round) {
        for (unsigned idx = 0; idx < 2; ++idx) {
            const unsigned side = (round + idx) % 2;
            auto           fn   = entries[side];
            std::copy_n(original, kBatch, live);
            Word       digest = 0;
            const auto start  = Clock::now();
            for (unsigned i = 0; i < kCountPerRound; ++i) {
                digest = std::rotl(digest, 7) + Invoke(fn, args[i % kBatch]);
            }
            const auto finish = Clock::now();
            if (!round && !idx) {
                expected = digest;
            }
            if (digest != expected) {
                Fail(op, 3, round, "timed digest", digest, expected);
            }
            if (round) {
                times[side][round - 1] =
                    std::chrono::duration<double, std::nano>(finish - start).count() /
                    kCountPerRound;
            }
        }
    }
    for (auto& t : times) {
        std::sort(t.begin(), t.end());
    }
    const auto jit = times[0][kRounds / 2], llvm = times[1][kRounds / 2];
    if (!(llvm > 0 && jit > 0)) {
        Fail(op, 3, 0, "invalid timer", 0, 1);
    }

    /*
     * The dry run is outside the timer. Including its result in the same
     * row prevents accidental association with a different instruction.
     */
    const auto helpers = XOS::ASM::Benchmark::CountHelpers(program, codes[3].GetSize());
    std::printf(
        "%u,%zu,%.4f,%.4f,%.4f,%u\n",
        Index(op),
        codes[3].GetSize(),
        jit,
        llvm,
        jit / llvm,
        helpers);
}
}

/**
 * @brief Runs the selected correctness and timing probes.
 * @param argc Argument count including the executable name.
 * @param argv Borrowed command-line arguments selecting the test mode.
 * @return Zero on success or a nonzero test failure status.
 */
int main(int argc, char** argv) {
    /*
     * Keep the public opcode IDs in the SIMD subset so that the same seed
     * and CSV keys apply when comparing with the complete run.
     */
    XOS::ASM::Benchmark::CheckPacking();
    XOS::ASM::Benchmark::CheckVectorLayouts();
#if defined(XOS_ASM_SIMD_ONLY)
    const unsigned first = Index(V_COPY);
#else
    const unsigned first = argc == 2 && !std::strcmp(argv[1], "--simd") ? Index(V_COPY) : 0;
#endif
    const bool     checkOnly = argc == 2 && !std::strcmp(argv[1], "--check");
    const unsigned checks    = checkOnly ? 128 : 12800;
    if (!checkOnly) {
        std::puts("opcode,bytes,asm_ns,llvm_ns,ratio,helper_calls");
    }
    for (unsigned i = first; i < kCount; ++i) {
        Test(Opcode(i), checks, !checkOnly);
    }
    std::fflush(stdout);
    std::fprintf(
        stderr,
        "%u/%u opcodes x %u inputs x 4 levels, %u comparisons passed\n",
        kCount - first,
        kCount - first,
        checks,
        (kCount - first) * checks * 4);
}
