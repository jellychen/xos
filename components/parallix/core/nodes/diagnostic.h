/**
 * @file diagnostic.h
 * @brief Emit formatted output and numeric checks from a device graph.
 */

#ifndef PARALLIX_CORE_NODES_DIAGNOSTIC_H
#define PARALLIX_CORE_NODES_DIAGNOSTIC_H

#include "vector.h"

#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>

namespace XOS::Parallix {

/**
 * @brief Trigger a debugger breakpoint when the current lane reaches this instruction.
 * @warning Executing the instruction without a debugger may terminate the process.
 * @throws std::logic_error Outside a recording. Unsupported devices reject compilation.
 */
void Breakpoint();

/**
 * @brief Emit a scalar, floating aggregate or recorded text literal with a newline.
 * @param value Floating scalar, vector, matrix, quaternion, unsigned, boolean or text value.
 * @throws std::logic_error For invalid arguments or recording scopes.
 */
void Print(Value value);

/**
 * @brief Emit a vector in component order.
 * @param value Three floating components.
 * @throws std::logic_error For invalid operands or recording scopes.
 */
void Print(const Vector3& value);

/**
 * @brief Emit literal text followed by a newline.
 * @param text Text copied into this graph.
 * @throws std::logic_error Outside a recording.
 */
void Print(std::string_view text);

/**
 * @brief Format scalar operands when the device batch returns.
 * @param format Checked C-style numeric conversions and literal text.
 * @param arguments Matching floating or unsigned values in format order.
 * @throws std::logic_error For unsupported or mismatched conversions.
 */
void Printf(std::string_view format, std::span<const Value> arguments);

/**
 * @brief Record a formatted message with an inline list of arguments.
 * @param format Checked C-style numeric conversions and literal text.
 * @param arguments Matching scalar values.
 * @throws std::logic_error For unsupported or mismatched conversions.
 */
void Printf(std::string_view format, std::initializer_list<Value> arguments = {});

/**
 * @brief Compare two matching floating scalars or shapes using absolute error.
 * @param actual Observed scalar, vector, matrix or quaternion.
 * @param expected Reference with identical shape and precision.
 * @param tolerance Optional scalar of the component type, defaulting to 1e-6.
 * @throws std::logic_error For incompatible operands, unsupported types or invalid scopes.
 */
void ExpectNear(Value actual, Value expected, std::optional<Value> tolerance = {});

/**
 * @brief Compare three components using the maximum absolute difference.
 * @param actual Observed vector.
 * @param expected Expected vector.
 * @param tolerance Optional f32 absolute tolerance, defaulting to 1e-6.
 * @throws std::logic_error For invalid operands or recording scopes.
 */
void ExpectNear(
    const Vector3&       actual,
    const Vector3&       expected,
    std::optional<Value> tolerance = {});

namespace Warp {

/**
 * @brief Copy a static string into the current recording for a named call.
 * @param value Literal message or format string.
 * @return Scoped nonarithmetic text handle.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Text(std::string_view value);

}  // namespace Warp
}  // namespace XOS::Parallix

#endif
