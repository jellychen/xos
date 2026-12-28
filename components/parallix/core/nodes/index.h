/**
 * @file index.h
 * @brief Record unsigned operations, logical coordinates and packed read-only data.
 */

#ifndef PARALLIX_CORE_NODES_INDEX_H
#define PARALLIX_CORE_NODES_INDEX_H

#include "math.h"

#include <array>
#include <functional>
#include <initializer_list>
#include <span>
#include <string_view>

namespace XOS::Parallix {

/**
 * @brief Record the width of a thread block, including a partial final block.
 * @return Explicit width, one for independent Warp lanes or 64 for implicit tile groups.
 * @throws std::logic_error Outside an active recording.
 */
[[nodiscard]] Value BlockDim();

/**
 * @brief Record a 32-bit word without a floating conversion.
 * @param value Exact literal bits.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value UInt(std::uint32_t value);

/**
 * @brief Truncate an f32 to u32, saturating overflow and mapping negatives and NaN to zero.
 * @param value Floating source.
 * @return Unsigned result.
 * @throws std::logic_error For an invalid recording or input type.
 */
[[nodiscard]] Value ToUInt(Value value);

/**
 * @brief Read the logical element count independently of the launch size.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @return Unsigned element count.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
[[nodiscard]] Value Size(Value array);

/**
 * @brief Read the number of logical dimensions.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @return Unsigned rank from one through four.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
[[nodiscard]] Value Rank(Value array);

/**
 * @brief Read a logical array dimension.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @param axis Zero-based axis that must exist at launch.
 * @return Unsigned length of the requested axis.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
[[nodiscard]] Value Extent(Value array, std::uint32_t axis);

/**
 * @brief Gather from an input or fixed array using one coordinate per axis.
 * @param array Read-only input, private array or pointer view.
 * @param coordinates One to four unsigned indices in logical axis order.
 * @return The typed element or zero outside the array.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
[[nodiscard]] Value At(Value array, std::initializer_list<Value> coordinates);

/**
 * @brief Record a dynamic half-open loop from zero to an unsigned bound.
 * @param end Exclusive u32 upper bound evaluated before the loop.
 * @param body Synchronous builder receiving the scoped u32 counter.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void ForRange(Value end, const std::function<void(Value)>& body);

/**
 * @brief Read a launch dimension.
 * @param axis Zero-based logical dimension, at most three.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value Extent(std::uint32_t axis);

/**
 * @brief Unflatten a row-major coordinate with the last axis varying fastest.
 * @param axis Zero-based logical dimension, at most three.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value Tid(std::uint32_t axis);

/**
 * @brief Unpack the requested prefix of the launch coordinates.
 * @param axes One through four output slots, bounded by the launch rank.
 * @throws std::logic_error For an invalid count or recording scope.
 */
void ThreadCoordinates(std::span<Value> axes);

/**
 * @brief Unpack Warp-style leading coordinates for a structured binding.
 * @tparam Rank Number of leading axes, one through four.
 * @return Row-major logical coordinates. Tid() without a template argument stays linear.
 * @throws std::logic_error Outside a recording or if the launch has too few axes.
 */
template <std::size_t Rank>
    requires(Rank >= 1 && Rank <= 4)
[[nodiscard]] std::array<Value, Rank> Tid() {
    std::array<Value, Rank> axes{};
    ThreadCoordinates(axes);
    return axes;
}

/**
 * @brief Bind an immutable word table of arbitrary length.
 * @param name Unique root binding copied during recording.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value Table(std::string_view name);

/**
 * @brief Read the word count of a packed table.
 * @param table Immutable table or atomic word buffer.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value WordCount(Value table);

/**
 * @brief Read a table word, using zero outside its bounds.
 * @param table Immutable table or atomic word buffer.
 * @param index Unsigned zero-based offset.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value ReadWord(Value table, Value index);

/**
 * @brief Interpret a word as an IEEE f32 bit pattern.
 * @param bits Unsigned source word.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value AsFloat(Value bits);

/**
 * @brief Compute unsigned bitwise AND.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator&(Value left, Value right);

/**
 * @brief Compute unsigned bitwise OR.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator|(Value left, Value right);

/**
 * @brief Compute unsigned bitwise XOR.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator^(Value left, Value right);

/**
 * @brief Compute unsigned left shift modulo 32.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator<<(Value left, Value right);

/**
 * @brief Compute unsigned logical right shift modulo 32.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator>>(Value left, Value right);

/**
 * @brief Compute integer or floating remainder with truncation toward zero.
 * @param left Dividend.
 * @param right Divisor of matching precision. Integer zero divisors return zero.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
[[nodiscard]] Value operator%(Value left, Value right);

/**
 * @brief Search an ascending subrange using Warp endpoint semantics.
 * @param array Sorted rank-one typed array or binary32 input.
 * @param begin Inclusive nonnegative i32 or u32 start.
 * @param end Exclusive end of the same type, at most the array size.
 * @param value Lookup key matching the element type.
 * @return First qualifying index, clamped to the last entry, or begin for an empty range.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
[[nodiscard]] Value LowerBound(Value array, Value begin, Value end, Value value);

/**
 * @brief Search a sorted input using Warp endpoint semantics.
 * @param array Sorted rank-one typed array or binary32 input.
 * @param value Lookup key matching the element type.
 * @return First qualifying index, clamped to the last entry, or zero for an empty array.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
[[nodiscard]] Value LowerBound(Value array, Value value);

/**
 * @brief Preserve the IEEE bits of an f32 as an unsigned integer.
 * @param value Source f32.
 * @return A u32 word.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AsUInt(Value value);

/**
 * @brief Count set bits within the source integer width.
 * @param value Integer scalar.
 * @return Native unsigned count from zero to 64.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value BitCount(Value value);

}  // namespace XOS::Parallix

#endif
