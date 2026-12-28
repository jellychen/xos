/**
 * @file operation.cc
 * @brief Implements defined arithmetic, memory, floating point and vector semantics.
 */

#include "operation.h"

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

namespace XOS::ASM::Detail {
namespace {

/**
 * @brief Handles the two exceptional cases before using signed division.
 * @param a Dividend.
 * @param b Divisor.
 * @param remainder Select remainder instead of quotient.
 * @return Wrapped quotient or remainder. Division by zero produces zero and preserves the dividend
 * as remainder.
 */
template <typename S>
S SignedDivide(S a, S b, bool remainder) noexcept {
    if (!b) {
        return remainder ? a : 0;
    }
    if (a == std::numeric_limits<S>::min() && b == -1) {
        return remainder ? 0 : a;
    }
    return remainder ? a % b : a / b;
}

/**
 * @brief Propagates one bit through a multiword operation.
 * @param x Left limb.
 * @param y Right limb.
 * @param flag Carry or borrow input and output.
 * @param subtract Select subtraction.
 * @return Low limb of the result.
 */
template <typename U>
U Carry(U x, U y, Word& flag, bool subtract) noexcept {
    /*
     * Carry can arise from either the original operands or the extra input bit.
     */
    const U input   = flag & 1;
    const U partial = subtract ? x - y : x + y;
    flag = subtract ? (x < y || partial < input) : (partial < x || partial + input < partial);
    return subtract ? partial - input : partial + input;
}

/**
 * @brief Computes the upper product without requiring a compiler-specific wide type.
 * @param a First factor.
 * @param b Second factor.
 * @return High 64 bits.
 */
Word HighProduct(Word a, Word b) noexcept {
    /*
     * Split the factors into limbs and accumulate the carry before the high product.
     */
    constexpr Word kMask = 0xffffffff;
    const Word     low   = (a & kMask) * (b & kMask);
    const Word     mid   = (a >> 32) * (b & kMask) + (low >> 32);
    const Word     carry = (mid & kMask) + (a & kMask) * (b >> 32);
    return (a >> 32) * (b >> 32) + (mid >> 32) + (carry >> 32);
}

/**
 * @brief Reverses an unsigned integer in byte units.
 * @param value Input bits.
 * @return Byte-swapped value.
 */
template <typename U>
U Reverse(U value) noexcept {
    /*
     * Consume exactly one input byte per iteration, including leading zero bytes.
     */
    U result = 0;
    for (unsigned i = 0; i < sizeof(U); ++i) {
        result = static_cast<U>((result << 8) | (value & 255));
        value >>= 8;
    }
    return result;
}

/**
 * @brief Copies a potentially unaligned value from trusted memory.
 * @param address Readable address for the entire value.
 * @return Loaded value in host byte order.
 */
template <typename T>
T Load(Word address) noexcept {
    /*
     * Copy through bytes to avoid aliasing and alignment requirements.
     */
    T result;
    std::memcpy(&result, reinterpret_cast<const void*>(address), sizeof(T));
    return result;
}

/**
 * @brief Copies a value to trusted storage without imposing alignment.
 * @param address Writable destination.
 * @param value Value to store.
 */
template <typename T>
void Store(Word address, T value) noexcept {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T));
}

/**
 * @brief Converts a floating representation into register bits.
 * @param value Float or double to preserve.
 * @return Zero-extended representation.
 */
template <typename F>
Word Bits(F value) noexcept {
    if constexpr (sizeof(F) == 4) {
        return std::bit_cast<std::uint32_t>(value);
    } else {
        return std::bit_cast<Word>(value);
    }
}

/**
 * @brief Reads floating bits from the low part of a register.
 * @param bits Raw register value.
 * @return Float or double of the requested width.
 */
template <typename F>
F Float(Word bits) noexcept {
    if constexpr (sizeof(F) == 4) {
        return std::bit_cast<float>(static_cast<std::uint32_t>(bits));
    } else {
        return std::bit_cast<double>(bits);
    }
}

/**
 * @brief Avoids undefined out-of-range floating conversions.
 * @param value Floating operand.
 * @return Saturated integer or zero for NaN.
 */
template <typename T, typename F>
T Truncate(F value) noexcept {
    if (std::isnan(value)) {
        return 0;
    }
    if (value >= static_cast<F>(std::numeric_limits<T>::max())) {
        return std::numeric_limits<T>::max();
    }
    if (value <= static_cast<F>(std::numeric_limits<T>::lowest())) {
        return std::numeric_limits<T>::lowest();
    }
    return static_cast<T>(value);
}

/**
 * @brief Performs a strong sequentially consistent compare and exchange.
 * @param memory Aligned atomic reference.
 * @param expected Required old value.
 * @param desired Replacement value.
 * @return Observed value before the operation.
 */
template <typename T>
T CompareExchange(std::atomic_ref<T> memory, Word expected, T desired) noexcept {
    /*
     * On failure the standard operation updates the comparison operand.
     */
    T observed = static_cast<T>(expected);
    memory.compare_exchange_strong(observed, desired);
    return observed;
}

/**
 * @brief Executes lane operations using snapshots to allow overlapping register groups.
 * @tparam op Operation selected once during compilation.
 * @tparam fixed Fixed byte length for common layouts, zero for the general path.
 * @param out First destination register.
 * @param left First input or address register.
 * @param right Second input or address register.
 * @param layout Validated vector size, element size and index.
 */
template <Opcode op, typename U, unsigned fixed = 0>
void Vector(Word* out, const Word* left, const Word* right, Word layout) noexcept {
    /*
     * Memory operands are single addresses. Only vector operands span multiple registers.
     */
    const auto size  = fixed ? fixed : layout & 255;
    const auto count = size / sizeof(U);
    const auto lane  = layout >> 16;
    if constexpr (op == Opcode::V_COPY) {
        std::memmove(out, left, size);
        return;
    }
    if constexpr (op == Opcode::V_LOAD) {
        std::memmove(out, reinterpret_cast<const void*>(*left), size);
        return;
    }
    if constexpr (op == Opcode::V_STORE) {
        std::memmove(reinterpret_cast<void*>(*left), right, size);
        return;
    }

    /*
     * Stage both sources before modifying the destination, including partial overlaps.
     */
    constexpr unsigned                   kCapacity = fixed ? fixed : 64;
    std::array<U, kCapacity / sizeof(U)> a, b, result;
    constexpr bool                       kBinary = op == Opcode::V_SHUFFLE ||
                             (op >= Opcode::V_ADD && op <= Opcode::V_XOR) || op >= Opcode::V_FADD;
    if constexpr (op != Opcode::V_SPLAT) {
        std::memcpy(a.data(), left, size);
    }
    if constexpr (kBinary) {
        std::memcpy(b.data(), right, size);
    }
    if (op == Opcode::V_EXTEND || op == Opcode::V_EXTEND_SIGNED) {
        /*
         * The wider result has half as many lanes. Stage source bytes before writing.
         */
        if constexpr (sizeof(U) < 8) {
            using Wide = std::conditional_t<
                sizeof(U) == 1,
                std::uint16_t,
                std::conditional_t<sizeof(U) == 2, std::uint32_t, Word>>;
            for (unsigned i = 0; i < count / 2; ++i) {
                const Wide extended =
                    op == Opcode::V_EXTEND
                        ? a[i]
                        : static_cast<Wide>(static_cast<std::make_signed_t<U>>(a[i]));
                std::memcpy(
                    reinterpret_cast<std::uint8_t*>(out) + i * sizeof(Wide),
                    &extended,
                    sizeof(Wide));
            }
        }
        return;
    }
    if (op == Opcode::V_EXTRACT_SIGNED) {
        *out = static_cast<std::make_signed_t<U>>(a[lane]);
        return;
    }
    if (op == Opcode::V_EXTRACT) {
        *out = a[lane];
        return;
    }
    if (op == Opcode::V_INSERT) {
        a[lane] = static_cast<U>(*right);
    }

    /*
     * Work in unsigned words for modular arithmetic, including narrow lane products.
     */
    Word mask = 0;
    for (unsigned i = 0; i < count; ++i) {
        const Word x = op == Opcode::V_SPLAT ? 0 : a[i];
        const Word y = kBinary ? b[i] : 0;
        switch (op) {
        case Opcode::V_SPLAT:   result[i] = static_cast<U>(*left); break;
        case Opcode::V_SHUFFLE: result[i] = y < count ? a[y] : 0; break;
        case Opcode::V_SIGN:    mask |= (x >> (sizeof(U) * 8 - 1)) << i; break;
        case Opcode::V_ADD:     result[i] = static_cast<U>(x + y); break;
        case Opcode::V_SUB:     result[i] = static_cast<U>(x - y); break;
        case Opcode::V_MUL:     result[i] = static_cast<U>(x * y); break;
        case Opcode::V_AND:     result[i] = x & y; break;
        case Opcode::V_OR:      result[i] = x | y; break;
        case Opcode::V_XOR:     result[i] = x ^ y; break;
        case Opcode::V_INSERT:  result[i] = a[i]; break;
        default:                {
            /*
             * Validation accepts only 32-bit or 64-bit lanes for floating arithmetic.
             */
            using F      = std::conditional_t<sizeof(U) == 4, float, double>;
            const auto p = Float<F>(x);
            const auto q = Float<F>(y);
            result[i]    = static_cast<U>(Bits(
                op == Opcode::V_FADD   ? p + q
                : op == Opcode::V_FSUB ? p - q
                : op == Opcode::V_FMUL ? p * q
                                       : p / q));
            break;
        }
        }
    }
    if (op == Opcode::V_SIGN) {
        *out = mask;
    } else {
        std::memcpy(out, result.data(), size);
    }
}

/**
 * @brief Specializes the operation before publication so generated calls have fixed targets.
 * @param r Frame of 64 registers followed by 256 local bytes.
 * @param indices Packed destination, left and right register numbers.
 * @param v Instruction immediate.
 */
template <Opcode op>
void Apply(Word* r, unsigned indices, Word v) noexcept {
    /*
     * Snapshot scalar operands before writing any overlapping result.
     * Vector operations read their own groups and may leave unused scalar
     * slots uninitialized. Moves and constants also omit unused operands.
     */
    const unsigned d = indices & 255;
    const unsigned l = (indices >> 8) & 255;
    const unsigned h = indices >> 16;
    const Word     a = op >= Opcode::V_COPY || op == Opcode::CONSTANT ? 0 : r[l];
    const Word     b = op >= Opcode::V_COPY || op <= Opcode::MOVE ? 0 : r[h];
    if constexpr (op == Opcode::CONSTANT) {
        r[d] = v;
    }
    if constexpr (op == Opcode::MOVE) {
        r[d] = a;
    }
    if constexpr (op == Opcode::SELECT) {
        r[d] = r[d] ? a : b;
    }
    if constexpr (op == Opcode::LOCAL) {
        r[d] = reinterpret_cast<Word>(r + 64) + v;
    }
    if constexpr (op == Opcode::CALL) {
        r[d] = reinterpret_cast<NativeFunction*>(b)(r[l], r[l + 1], r[l + 2], r[l + 3]);
    }
    if constexpr (op >= Opcode::ADD && op <= Opcode::FUNNEL_RIGHT32) {
        /*
         * Operand width determines wrapping, shift masking and sign extension.
         */
        using U                   = std::conditional_t<(op >= Opcode::ADD32), std::uint32_t, Word>;
        using S                   = std::make_signed_t<U>;
        constexpr unsigned kWidth = sizeof(U) * 8;
        const U            x      = static_cast<U>(a);
        const U            y      = static_cast<U>(b);
        const S            s      = static_cast<S>(x);
        const S            t      = static_cast<S>(y);
        const int          count  = static_cast<int>(b & (kWidth - 1));
        if constexpr (op == Opcode::ADD || op == Opcode::ADD32) {
            r[d] = static_cast<U>(x + y);
        }
        if constexpr (op == Opcode::SUB || op == Opcode::SUB32) {
            r[d] = static_cast<U>(x - y);
        }
        if constexpr (op == Opcode::MUL || op == Opcode::MUL32) {
            r[d] = static_cast<U>(x * y);
        }
        if constexpr (op == Opcode::UDIV || op == Opcode::UDIV32) {
            r[d] = static_cast<U>(y ? x / y : 0);
        }
        if constexpr (op == Opcode::UREM || op == Opcode::UREM32) {
            r[d] = static_cast<U>(y ? x % y : x);
        }
        if constexpr (op == Opcode::SDIV || op == Opcode::SDIV32) {
            r[d] = static_cast<U>(SignedDivide(s, t, false));
        }
        if constexpr (op == Opcode::SREM || op == Opcode::SREM32) {
            r[d] = static_cast<U>(SignedDivide(s, t, true));
        }
        if constexpr (op == Opcode::NEG || op == Opcode::NEG32) {
            r[d] = static_cast<U>(0 - x);
        }
        if constexpr (op == Opcode::AND || op == Opcode::AND32) {
            r[d] = static_cast<U>(x & y);
        }
        if constexpr (op == Opcode::OR || op == Opcode::OR32) {
            r[d] = static_cast<U>(x | y);
        }
        if constexpr (op == Opcode::XOR || op == Opcode::XOR32) {
            r[d] = static_cast<U>(x ^ y);
        }
        if constexpr (op == Opcode::NOT || op == Opcode::NOT32) {
            r[d] = static_cast<U>(~x);
        }
        if constexpr (op == Opcode::SHL || op == Opcode::SHL32) {
            r[d] = static_cast<U>(x << count);
        }
        if constexpr (op == Opcode::LSHR || op == Opcode::LSHR32) {
            r[d] = static_cast<U>(x >> count);
        }
        if constexpr (op == Opcode::ASHR || op == Opcode::ASHR32) {
            r[d] = static_cast<U>(s >> count);
        }
        if constexpr (op == Opcode::ROTL || op == Opcode::ROTL32) {
            r[d] = static_cast<U>(std::rotl(x, count));
        }
        if constexpr (op == Opcode::ROTR || op == Opcode::ROTR32) {
            r[d] = static_cast<U>(std::rotr(x, count));
        }
        if constexpr (op == Opcode::CLZ || op == Opcode::CLZ32) {
            r[d] = static_cast<U>(std::countl_zero(x));
        }
        if constexpr (op == Opcode::CTZ || op == Opcode::CTZ32) {
            r[d] = static_cast<U>(std::countr_zero(x));
        }
        if constexpr (op == Opcode::POPCOUNT || op == Opcode::POPCOUNT32) {
            r[d] = static_cast<U>(std::popcount(x));
        }
        if constexpr (op == Opcode::REVERSE || op == Opcode::REVERSE32) {
            r[d] = static_cast<U>(Reverse(x));
        }
        if constexpr (op == Opcode::EQ || op == Opcode::EQ32) {
            r[d] = static_cast<U>(x == y);
        }
        if constexpr (op == Opcode::NE || op == Opcode::NE32) {
            r[d] = static_cast<U>(x != y);
        }
        if constexpr (op == Opcode::ULT || op == Opcode::ULT32) {
            r[d] = static_cast<U>(x < y);
        }
        if constexpr (op == Opcode::ULE || op == Opcode::ULE32) {
            r[d] = static_cast<U>(x <= y);
        }
        if constexpr (op == Opcode::SLT || op == Opcode::SLT32) {
            r[d] = static_cast<U>(s < t);
        }
        if constexpr (op == Opcode::SLE || op == Opcode::SLE32) {
            r[d] = static_cast<U>(s <= t);
        }
        if constexpr (op == Opcode::MIN || op == Opcode::MIN32) {
            r[d] = static_cast<U>(s < t ? s : t);
        }
        if constexpr (op == Opcode::MAX || op == Opcode::MAX32) {
            r[d] = static_cast<U>(s > t ? s : t);
        }
        if constexpr (op == Opcode::ADC || op == Opcode::ADC32) {
            r[d] = static_cast<U>(Carry(x, y, r[63], false));
        }
        if constexpr (op == Opcode::SBB || op == Opcode::SBB32) {
            r[d] = static_cast<U>(Carry(x, y, r[63], true));
        }
        if constexpr (op == Opcode::FUNNEL_LEFT || op == Opcode::FUNNEL_LEFT32) {
            r[d] =
                static_cast<U>(v % kWidth ? (x << (v % kWidth)) | (y >> (kWidth - v % kWidth)) : x);
        }
        if constexpr (op == Opcode::FUNNEL_RIGHT || op == Opcode::FUNNEL_RIGHT32) {
            r[d] =
                static_cast<U>(v % kWidth ? (x >> (v % kWidth)) | (y << (kWidth - v % kWidth)) : x);
        }
    }
    if constexpr (op == Opcode::ZEXT8) {
        r[d] = static_cast<std::uint8_t>(a);
    }
    if constexpr (op == Opcode::SEXT8) {
        r[d] = static_cast<std::int8_t>(a);
    }
    if constexpr (op == Opcode::LOAD8) {
        r[d] = Load<std::uint8_t>(a + v);
    }
    if constexpr (op == Opcode::LOAD_S8) {
        r[d] = Load<std::int8_t>(a + v);
    }
    if constexpr (op == Opcode::STORE8) {
        Store<std::uint8_t>(a + v, static_cast<std::uint8_t>(b));
    }
    if constexpr (op == Opcode::ZEXT16) {
        r[d] = static_cast<std::uint16_t>(a);
    }
    if constexpr (op == Opcode::SEXT16) {
        r[d] = static_cast<std::int16_t>(a);
    }
    if constexpr (op == Opcode::LOAD16) {
        r[d] = Load<std::uint16_t>(a + v);
    }
    if constexpr (op == Opcode::LOAD_S16) {
        r[d] = Load<std::int16_t>(a + v);
    }
    if constexpr (op == Opcode::STORE16) {
        Store<std::uint16_t>(a + v, static_cast<std::uint16_t>(b));
    }
    if constexpr (op == Opcode::ZEXT32) {
        r[d] = static_cast<std::uint32_t>(a);
    }
    if constexpr (op == Opcode::SEXT32) {
        r[d] = static_cast<std::int32_t>(a);
    }
    if constexpr (op == Opcode::LOAD32) {
        r[d] = Load<std::uint32_t>(a + v);
    }
    if constexpr (op == Opcode::LOAD_S32) {
        r[d] = Load<std::int32_t>(a + v);
    }
    if constexpr (op == Opcode::STORE32) {
        Store<std::uint32_t>(a + v, static_cast<std::uint32_t>(b));
    }
    if constexpr (op == Opcode::LOAD64) {
        r[d] = Load<std::uint64_t>(a + v);
    }
    if constexpr (op == Opcode::STORE64) {
        Store<std::uint64_t>(a + v, static_cast<std::uint64_t>(b));
    }
    if constexpr (op >= Opcode::F32_ADD && op <= Opcode::F64_TO_U64) {
        /*
         * Floating operations use register bit patterns and round in the selected format.
         */
        using F   = std::conditional_t<(op >= Opcode::F64_ADD), double, float>;
        const F p = Float<F>(a);
        const F q = Float<F>(b);
        if constexpr (op == Opcode::F32_ADD || op == Opcode::F64_ADD) {
            r[d] = Bits(p + q);
        }
        if constexpr (op == Opcode::F32_SUB || op == Opcode::F64_SUB) {
            r[d] = Bits(p - q);
        }
        if constexpr (op == Opcode::F32_MUL || op == Opcode::F64_MUL) {
            r[d] = Bits(p * q);
        }
        if constexpr (op == Opcode::F32_DIV || op == Opcode::F64_DIV) {
            r[d] = Bits(p / q);
        }
        if constexpr (op == Opcode::F32_NEG || op == Opcode::F64_NEG) {
            r[d] = Bits(-p);
        }
        if constexpr (op == Opcode::F32_ABS || op == Opcode::F64_ABS) {
            r[d] = Bits(std::fabs(p));
        }
        if constexpr (op == Opcode::F32_SQRT || op == Opcode::F64_SQRT) {
            r[d] = Bits(std::sqrt(p));
        }
        if constexpr (op == Opcode::F32_MIN || op == Opcode::F64_MIN) {
            r[d] = Bits(std::fmin(p, q));
        }
        if constexpr (op == Opcode::F32_MAX || op == Opcode::F64_MAX) {
            r[d] = Bits(std::fmax(p, q));
        }
        if constexpr (op == Opcode::F32_COPYSIGN || op == Opcode::F64_COPYSIGN) {
            r[d] = Bits(std::copysign(p, q));
        }
        if constexpr (op == Opcode::F32_FMA || op == Opcode::F64_FMA) {
            r[d] = Bits(std::fma(p, q, Float<F>(r[d])));
        }
        if constexpr (op == Opcode::F32_FROM_S64 || op == Opcode::F64_FROM_S64) {
            r[d] = Bits(static_cast<F>(static_cast<std::int64_t>(a)));
        }
        if constexpr (op == Opcode::F32_FROM_U64 || op == Opcode::F64_FROM_U64) {
            r[d] = Bits(static_cast<F>(a));
        }
        if constexpr (op == Opcode::F32_FROM_S32 || op == Opcode::F64_FROM_S32) {
            r[d] = Bits(static_cast<F>(static_cast<std::int32_t>(a)));
        }
        if constexpr (op == Opcode::F32_FROM_U32 || op == Opcode::F64_FROM_U32) {
            r[d] = Bits(static_cast<F>(static_cast<std::uint32_t>(a)));
        }
        if constexpr (op == Opcode::F32_EQ || op == Opcode::F64_EQ) {
            r[d] = p == q;
        }
        if constexpr (op == Opcode::F32_NE || op == Opcode::F64_NE) {
            r[d] = p != q;
        }
        if constexpr (op == Opcode::F32_LT || op == Opcode::F64_LT) {
            r[d] = p < q;
        }
        if constexpr (op == Opcode::F32_LE || op == Opcode::F64_LE) {
            r[d] = p <= q;
        }
        if constexpr (op == Opcode::F32_GT || op == Opcode::F64_GT) {
            r[d] = p > q;
        }
        if constexpr (op == Opcode::F32_GE || op == Opcode::F64_GE) {
            r[d] = p >= q;
        }
        if constexpr (op == Opcode::F32_ORDERED || op == Opcode::F64_ORDERED) {
            r[d] = !std::isunordered(p, q);
        }
        if constexpr (op == Opcode::F32_UNORDERED || op == Opcode::F64_UNORDERED) {
            r[d] = std::isunordered(p, q);
        }
        if constexpr (op == Opcode::F32_TO_S32 || op == Opcode::F64_TO_S32) {
            r[d] = static_cast<std::uint32_t>(Truncate<std::int32_t>(p));
        }
        if constexpr (op == Opcode::F32_TO_U32 || op == Opcode::F64_TO_U32) {
            r[d] = static_cast<std::uint32_t>(Truncate<std::uint32_t>(p));
        }
        if constexpr (op == Opcode::F32_TO_S64 || op == Opcode::F64_TO_S64) {
            r[d] = static_cast<std::uint64_t>(Truncate<std::int64_t>(p));
        }
        if constexpr (op == Opcode::F32_TO_U64 || op == Opcode::F64_TO_U64) {
            r[d] = static_cast<std::uint64_t>(Truncate<std::uint64_t>(p));
        }
    }
    if constexpr (op == Opcode::F32_TO_F64) {
        r[d] = Bits(static_cast<double>(Float<float>(a)));
    }
    if constexpr (op == Opcode::F64_TO_F32) {
        r[d] = Bits(static_cast<float>(Float<double>(a)));
    }
    if constexpr (op == Opcode::MUL_HIGH) {
        r[d] = HighProduct(a, b);
    }
    if constexpr (op == Opcode::SMUL_HIGH) {
        r[d] = HighProduct(a, b) - (a >> 63 ? b : 0) - (b >> 63 ? a : 0);
    }
    if constexpr (op == Opcode::SWAP16) {
        r[d] = Reverse(static_cast<std::uint16_t>(a));
    }
    if constexpr (op == Opcode::MUL_ADD) {
        r[d] += a * b;
    }
    if constexpr (op == Opcode::MUL_ADD32) {
        r[d] = static_cast<std::uint32_t>(r[d] + a * b);
    }
    if constexpr (op == Opcode::ADD_OVERFLOW) {
        r[d] = (~(a ^ b) & (a ^ (a + b))) >> 63;
    }
    if constexpr (op == Opcode::SUB_OVERFLOW) {
        r[d] = ((a ^ b) & (a ^ (a - b))) >> 63;
    }
    if constexpr (op == Opcode::ADD_OVERFLOW32) {
        r[d] = ((~(a ^ b) & (a ^ (a + b))) >> 31) & 1;
    }
    if constexpr (op == Opcode::SUB_OVERFLOW32) {
        r[d] = (((a ^ b) & (a ^ (a - b))) >> 31) & 1;
    }
    if constexpr (op == Opcode::MUL_OVERFLOW) {
        /*
         * A signed product fits when its upper half repeats the low half sign bit.
         */
        const Word high = HighProduct(a, b) - (a >> 63 ? b : 0) - (b >> 63 ? a : 0);
        r[d]            = high != (Word{0} - ((a * b) >> 63));
    }
    if constexpr (op == Opcode::MUL_OVERFLOW32) {
        /*
         * The full product of two signed 32-bit factors fits in 64 bits.
         */
        const auto product =
            static_cast<std::int64_t>(static_cast<std::int32_t>(a)) * static_cast<std::int32_t>(b);
        r[d] = product != static_cast<std::int32_t>(product);
    }
    if constexpr (op == Opcode::PREFETCH) {
#if defined(__GNUC__) || defined(__clang__)
        switch (v) {
        case 0:  __builtin_prefetch(reinterpret_cast<const void*>(a), 0, 0); break;
        case 1:  __builtin_prefetch(reinterpret_cast<const void*>(a), 0, 1); break;
        case 2:  __builtin_prefetch(reinterpret_cast<const void*>(a), 0, 2); break;
        default: __builtin_prefetch(reinterpret_cast<const void*>(a), 0, 3); break;
        }
#endif
    }
    if constexpr (op == Opcode::FENCE) {
        std::atomic_thread_fence(std::memory_order_seq_cst);
    }
    if constexpr (op >= Opcode::ATOMIC_LOAD8 && op <= Opcode::ATOMIC_CAS64) {
        /*
         * Each group has the same five operations with a different storage width.
         */
        using U = std::conditional_t<
            (op <= Opcode::ATOMIC_CAS8),
            std::uint8_t,
            std::conditional_t<
                (op <= Opcode::ATOMIC_CAS16),
                std::uint16_t,
                std::conditional_t<(op <= Opcode::ATOMIC_CAS32), std::uint32_t, Word>>>;
        std::atomic_ref<U> memory(*reinterpret_cast<U*>(a));
        const auto         desired = static_cast<U>(b);
        constexpr auto     kKind =
            (static_cast<unsigned>(op) - static_cast<unsigned>(Opcode::ATOMIC_LOAD8)) % 5;
        if constexpr (kKind == 0) {
            r[d] = memory.load();
        }
        if constexpr (kKind == 1) {
            memory.store(desired);
        }
        if constexpr (kKind == 2) {
            r[d] = memory.exchange(desired);
        }
        if constexpr (kKind == 3) {
            r[d] = memory.fetch_add(desired);
        }
        if constexpr (kKind == 4) {
            r[d] = CompareExchange(memory, r[d], desired);
        }
    }
    if constexpr (op >= Opcode::V_COPY) {
        /*
         * A constant lane count lets the host compiler unroll and vectorize
         * the most common layout without allocating 64-byte staging arrays.
         */
        if ((v & 65535) == VectorLayout(16, 4)) {
            Vector<op, std::uint32_t, 16>(r + d, r + l, r + h, v);
            return;
        }
        switch ((v >> 8) & 255) {
        case 1: Vector<op, std::uint8_t>(r + d, r + l, r + h, v); break;
        case 2: Vector<op, std::uint16_t>(r + d, r + l, r + h, v); break;
        case 4: Vector<op, std::uint32_t>(r + d, r + l, r + h, v); break;
        case 8: Vector<op, Word>(r + d, r + l, r + h, v); break;
        }
    }
}

/**
 * @brief Constructs the address table once at compile time.
 * @param indices One index per opcode.
 * @return Ordered helper addresses.
 */
template <std::size_t... Index>
constexpr auto MakeTable([[maybe_unused]] std::index_sequence<Index...> indices) noexcept {
    return std::array<Operation*, sizeof...(Index)>{&Apply<static_cast<Opcode>(Index)>...};
}

}

/**
 * @brief Looks up a validated operation.
 * @param opcode Operation in the contiguous public range.
 * @return Corresponding specialized helper.
 */
Operation* Resolve(Opcode opcode) noexcept {
    /*
     * Control flow is handled by the caller and never dispatched through this table.
     */
    static constexpr auto kTable =
        MakeTable(std::make_index_sequence<static_cast<unsigned>(Opcode::V_FDIV) + 1>{});
    return kTable[static_cast<unsigned>(opcode)];
}

}
