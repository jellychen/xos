/**
 * @file array.h
 * @brief Allocate fixed per-thread arrays or create bounded aliases of device storage.
 */

#ifndef PARALLIX_CORE_NODES_ARRAY_H
#define PARALLIX_CORE_NODES_ARRAY_H

#include "element.h"
#include "index.h"

#include <optional>

namespace XOS::Parallix {

/**
 * @brief Reinterpret a single word without a numerical conversion.
 * @param value Source f32, i32 or u32 scalar.
 * @param type Target encoding.
 * @return A scalar with the same 32 bits.
 * @throws std::logic_error For invalid operands or unsupported types.
 */
[[nodiscard]] Value Cast(Value value, ScalarType type);

/**
 * @brief Allocate an uninitialized array in each thread.
 * @param shape One to four static, positive dimensions in row-major order.
 * @param type Element encoding.
 * @return Mutable handle valid in the declaring scope. Write each element before reading it.
 * @throws std::logic_error For invalid dimensions, type or recording.
 */
[[nodiscard]] Value Empty(const ArrayShape& shape, ScalarType type = ScalarType::F32);

/**
 * @brief Allocate and zero a thread-private array on each execution of the declaration.
 * @param shape One to four static, positive dimensions in row-major order.
 * @param type Element encoding.
 * @return Mutable handle valid in the declaring scope.
 * @throws std::logic_error For invalid dimensions, type or recording.
 */
[[nodiscard]] Value Zeros(const ArrayShape& shape, ScalarType type = ScalarType::F32);

/**
 * @brief Alias a fixed array, input, word table or atomic binding without copying data.
 * @param pointer Recording-local storage capability. Raw host addresses are not accepted.
 * @param shape One to four positive, static dimensions in row-major order.
 * @param type One slot per narrow scalar or two low-first slots per 64-bit scalar.
 * @param offset Optional unsigned offset in words from the start of the binding.
 * @return A scoped view. Private and atomic arrays allow writes. Inputs and tables are read-only.
 * @throws std::logic_error For invalid shapes, bindings or offsets.
 */
[[nodiscard]] Value Array(
    Value                pointer,
    const ArrayShape&    shape,
    ScalarType           type   = ScalarType::F32,
    std::optional<Value> offset = std::nullopt);

/**
 * @brief Write one row-major element, ignoring out-of-range coordinates.
 * @param array Mutable private array or atomic view.
 * @param coordinates Unsigned index per axis.
 * @param value Scalar matching the declared format. Each wide destination needs one writer.
 * @throws std::logic_error For invalid handles, rank, index or value types.
 */
void SetAt(Value array, std::initializer_list<Value> coordinates, Value value);

}  // namespace XOS::Parallix

#endif
