/**
 * @file sp-constant-value.h
 * @brief Reads immediate constant payloads without folding or allocating.
 */

#ifndef GLSL_SP_CONSTANT_VALUE_H
#define GLSL_SP_CONSTANT_VALUE_H

#include "../ast/ir-constant-union.h"
#include <cstdint>
#include <limits>
#include <type_traits>

namespace GLSL {

/**
 * @brief Interprets the low bits of a value at the requested GLSL integer width.
 * @tparam Integer Exact signed or unsigned payload type.
 * @param bits Integer modulo 2^64.
 * @return Constant with the requested width and signedness.
 */
template <class Integer>
IrConstant SpIntegerConstant(std::uint64_t bits) noexcept {
    using U             = std::make_unsigned_t<Integer>;
    const auto narrowed = static_cast<U>(bits);
    if constexpr (std::is_signed_v<Integer>) {
        if (narrowed > static_cast<U>(std::numeric_limits<Integer>::max())) {
            const auto complement = static_cast<Integer>(static_cast<U>(~narrowed));
            return IrConstant(static_cast<Integer>(-1 - complement));
        }
    }
    return IrConstant(static_cast<Integer>(narrowed));
}

/**
 * @brief Extracts a nonnegative integer from a scalar payload.
 * @param component Scalar payload to read.
 * @param value Output updated only for a nonnegative integer that fits unsigned.
 * @return Whether the numeric payload was available immediately.
 */
inline bool SpUnsignedComponent(const IrConstant& component, unsigned& value) noexcept {
    return std::visit(
        [&](auto raw) {
            using T = decltype(raw);
            if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
                const auto integer = static_cast<unsigned long long>(raw);
                if (integer <= std::numeric_limits<unsigned>::max()) {
                    value = static_cast<unsigned>(integer);
                    return true;
                }
            }
            return false;
        },
        component.GetValue());
}

/**
 * @brief Extracts an unsigned size or index from a scalar integer payload.
 * @param values Scalar payload to read.
 * @param value Output updated only for a nonnegative integer that fits unsigned.
 * @return Whether the numeric payload was available immediately.
 */
inline bool SpUnsignedValue(const IrConstantArray& values, unsigned& value) noexcept {
    return values.Size() == 1 && SpUnsignedComponent(values[0], value);
}

/**
 * @brief Extracts a directly known unsigned size or index from a source literal.
 * @param node Optional expression whose type and shape remain unchanged.
 * @param value Output updated only for a nonnegative integer that fits unsigned.
 * @return Whether the numeric payload was available immediately.
 */
inline bool SpUnsignedLiteral(const IrTyped* node, unsigned& value) noexcept {
    const auto* literal = node == nullptr ? nullptr : node->As<IrConstantUnion>();
    return literal != nullptr && SpUnsignedValue(literal->const_array_, value);
}

}

#endif
