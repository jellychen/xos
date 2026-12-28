/**
 * @file warp-arguments.h
 * @brief Retain compile-time arguments for typed Warp calls.
 */

#ifndef PARALLIX_CORE_NODES_WARP_ARGUMENTS_H
#define PARALLIX_CORE_NODES_WARP_ARGUMENTS_H

#include "element.h"
#include "warp.h"

#include <cstdint>
#include <functional>
#include <variant>

namespace XOS::Parallix::Warp {

/**
 * @brief Pack shape, axis or offset constants for a named operation.
 * @param dimensions Integers copied into the current builder.
 * @return Opaque argument scoped to the current recording.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Dimensions(const ArrayShape& dimensions);

/**
 * @brief Specify the element type for a named allocation or conversion.
 * @param type Target element representation.
 * @return Opaque argument scoped to the current recording.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value DType(ScalarType type);

/**
 * @brief A host expression producing a scalar literal during kernel recording.
 */
using ConstantExpression = std::function<std::variant<float, std::uint32_t>()>;

/**
 * @brief Wrap a static scalar expression for evaluation by the named static operation.
 * @param expression Host-only callable. Captures must remain valid until the named call returns.
 * @return Recording-local handle, never retained by compiled programs.
 * @throws std::logic_error Outside a recording or for an empty function.
 */
[[nodiscard]] Value Expression(const ConstantExpression& expression);

}  // namespace XOS::Parallix::Warp

#endif
