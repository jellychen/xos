/**
 * @file atomic.h
 * @brief Declare portable scalar atomic operations and shaped views.
 */

#ifndef PARALLIX_CORE_NODES_ATOMIC_H
#define PARALLIX_CORE_NODES_ATOMIC_H

#include "array.h"

#include <span>

namespace XOS::Parallix {

/**
 * @brief Identify a device-scope relaxed read-modify-write operation.
 */
enum class AtomicOp {
    /**
     * @brief Add with wrapping.
     */
    ADD,

    /**
     * @brief Subtract with wrapping.
     */
    SUB,

    /**
     * @brief Store the minimum.
     */
    MIN,

    /**
     * @brief Store the maximum.
     */
    MAX,

    /**
     * @brief Apply bitwise AND.
     */
    AND,

    /**
     * @brief Apply bitwise OR.
     */
    OR,

    /**
     * @brief Apply bitwise XOR.
     */
    XOR,

    /**
     * @brief Replace the current word.
     */
    EXCHANGE,

    /**
     * @brief Replace only when the old word equals the expected value.
     */
    CAS,
};

/**
 * @brief Declare an unsigned array used only by atomic operations.
 * @param name Unique root binding name.
 * @param count Positive number of words independent of the launch size.
 * @return A handle for atomic calls.
 * @throws std::logic_error For an empty extent or invalid scope.
 */
[[nodiscard]] Value AtomicBuffer(std::string_view name, std::uint32_t count);

/**
 * @brief Allocate an atomic array with a checked element representation.
 * @param name Unique root binding name.
 * @param shape One to four positive row-major dimensions.
 * @param type Element type up to 32 bits. Narrow updates preserve unused high bits.
 * @return A mutable array sharing its allocation with atomic calls.
 * @throws std::logic_error For invalid dimensions, type or scope.
 */
[[nodiscard]] Value
AtomicBuffer(std::string_view name, const ArrayShape& shape, ScalarType type = ScalarType::U32);

/**
 * @brief Allocate a typed rank-one atomic array.
 * @param name Unique root binding name.
 * @param count Positive element count.
 * @param type Arithmetic representation up to 32 bits.
 * @return Mutable array with one word per element.
 * @throws std::logic_error For an invalid count, type or scope.
 */
[[nodiscard]] Value AtomicBuffer(std::string_view name, int count, ScalarType type);

/**
 * @brief Redirect one logical axis through a table of physical indices.
 * @param target Atomic allocation or an existing indexed atomic view.
 * @param table Read-only table of zero-based word indices. Its length defines the logical extent.
 * @param axis Zero-based dimension to redirect, once per axis.
 * @return An alias for atomic loads and updates. The underlying data stays on device.
 * @throws std::logic_error For a private allocation, invalid table, rank or scope.
 */
[[nodiscard]] Value IndexedAtomic(Value target, Value table, unsigned axis = 0);

/**
 * @brief Read a typed element using the same address checks as an atomic update.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer coordinate per axis.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value AtomicLoad(Value target, std::span<const Value> indices);

/**
 * @brief Read a typed atomic snapshot at an inline coordinate tuple.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer per axis, all with the same type.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value AtomicLoad(Value target, std::initializer_list<Value> indices);

/**
 * @brief Read one element of a rank-one atomic array.
 * @param target Mutable array, indexed view or raw binding.
 * @param index Integer coordinate.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value AtomicLoad(Value target, Value index);

/**
 * @brief Update a scalar element at a tuple of integer coordinates.
 * @param op Operation applied at the destination.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer per axis, all with the same type.
 * @param value New value or arithmetic operand matching the array type.
 * @param expected Required old bits for CAS only.
 * @return Original scalar, or zero with no write outside the logical or physical bounds.
 * @throws std::logic_error For invalid operation, operands or scope.
 */
[[nodiscard]] Value AtomicUpdate(
    AtomicOp               op,
    Value                  target,
    std::span<const Value> indices,
    Value                  value,
    std::optional<Value>   expected = std::nullopt);

/**
 * @brief Add with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicAdd(Value target, Value index, Value value);

/**
 * @brief Add with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicAdd(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Subtract with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicSub(Value target, Value index, Value value);

/**
 * @brief Subtract with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicSub(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Store the minimum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicMin(Value target, Value index, Value value);

/**
 * @brief Store the minimum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicMin(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Store the maximum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicMax(Value target, Value index, Value value);

/**
 * @brief Store the maximum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicMax(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Apply bitwise AND as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicAnd(Value target, Value index, Value value);

/**
 * @brief Apply bitwise AND as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicAnd(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Apply bitwise OR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicOr(Value target, Value index, Value value);

/**
 * @brief Apply bitwise OR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicOr(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Apply bitwise XOR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicXor(Value target, Value index, Value value);

/**
 * @brief Apply bitwise XOR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicXor(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Replace the current word as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicExchange(Value target, Value index, Value value);

/**
 * @brief Replace the current word as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicExchange(Value target, std::initializer_list<Value> indices, Value value);

/**
 * @brief Replace only when the old word equals the expected value as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param expected Required old bit pattern.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value AtomicCas(Value target, Value index, Value expected, Value value);

/**
 * @brief Replace only when the old word equals the expected value as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param expected Required old bit pattern.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
[[nodiscard]] Value
AtomicCas(Value target, std::initializer_list<Value> indices, Value expected, Value value);

/**
 * @brief Add a floating-point value atomically to an IEEE f32 word.
 * @param target AtomicBuffer storing f32 bit patterns.
 * @param index Unsigned destination index.
 * @param value Floating addend.
 * @return Previous float or zero for an out-of-range index.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value AtomicAddF(Value target, Value index, Value value);

/**
 * @brief Return the contribution gradient of a completed floating atomic reduction.
 * @param op ADD, SUB, MIN or MAX from the forward launch.
 * @param target F32 or BF16 array. F16 arrays and F32 views support ADD and SUB only.
 * @param indices One same-type integer coordinate per axis, as in the forward update.
 * @param value Original same-format contribution, recomputed or loaded by the reverse task.
 * @param seed Upstream same-format derivative at the destination element.
 * @return Derivative with respect to value, or positive zero for a missing destination.
 * @throws std::logic_error For unsupported operations, storage, values or index types.
 * @details For shared arrays, execute after all contributions finish. Tied winners
 * receive the full seed. The returned old word has no weight. For private F32 arrays,
 * ADD and SUB use the destination seed. MIN and MAX require Zeros or an alias and
 * compare the operand with replayed zero, including both signs of zero.
 * For indexed and Fabric views, Warp 1.20.1's explicit ADD and SUB adjoints leave
 * the operand adjoint unchanged, so their contribution is zero even for a live seed.
 */
[[nodiscard]] Value
AtomicGrad(AtomicOp op, Value target, std::span<const Value> indices, Value value, Value seed);

/**
 * @brief Differentiate a completed floating reduction at an inline coordinate tuple.
 * @param op Forward reduction operation.
 * @param target Shared F32 or BF16 array, private F32 array (Zeros for extrema),
 * or F16 array or F32 view for ADD and SUB.
 * @param indices Original coordinates, one integer per axis.
 * @param value Original operand matching the destination.
 * @param seed Same-format derivative of the destination element.
 * @return Contribution gradient with ties included, or zero for supported views.
 * @throws std::logic_error For invalid storage, operation, rank or type.
 */
[[nodiscard]] Value AtomicGrad(
    AtomicOp                     op,
    Value                        target,
    std::initializer_list<Value> indices,
    Value                        value,
    Value                        seed);

/**
 * @brief Differentiate a completed rank-one floating atomic reduction.
 * @param op Forward reduction operation.
 * @param target Shared F32 or BF16 array, private F32 array (Zeros for extrema),
 * or F16 array or F32 view for ADD and SUB.
 * @param index Original destination coordinate.
 * @param value Original operand matching the destination.
 * @param seed Same-format derivative of the destination element.
 * @return Contribution gradient with ties included, or zero for supported views.
 * @throws std::logic_error For invalid storage, operation, rank or type.
 */
[[nodiscard]] Value AtomicGrad(AtomicOp op, Value target, Value index, Value value, Value seed);

}  // namespace XOS::Parallix

#endif
