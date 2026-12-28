/**
 * @file warp-arguments.cc
 * @brief Retain compile-time arguments for typed Warp calls.
 */

#include "warp-arguments.h"

#include "index.h"
#include "../ir/recording.h"

namespace XOS::Parallix::Warp {

/**
 * @brief Pack shape, axis or offset constants for a named operation.
 * @param dimensions Integers copied into the current builder.
 * @return Opaque argument scoped to the current recording.
 * @throws std::logic_error Outside a recording.
 */
Value Dimensions(const ArrayShape& dimensions) {
    return XOS::Parallix::Detail::Recording::Current().Keep(dimensions, UInt(0));
}

/**
 * @brief Specify the element type for a named allocation or conversion.
 * @param type Target element representation.
 * @return Opaque argument scoped to the current recording.
 * @throws std::logic_error Outside a recording.
 */
Value DType(ScalarType type) {
    return XOS::Parallix::Detail::Recording::Current().Keep(type, UInt(0));
}

/**
 * @brief Wrap a static scalar expression for evaluation by the named static operation.
 * @param expression Host-only callable. Captures must remain valid until the named call returns.
 * @return Recording-local handle, never retained by compiled programs.
 * @throws std::logic_error Outside a recording or for an empty function.
 */
Value Expression(const ConstantExpression& expression) {
    if (!expression) {
        throw std::invalid_argument("Expected a static expression");
    }
    return XOS::Parallix::Detail::Recording::Current().Keep(expression, UInt(0));
}

}  // namespace XOS::Parallix::Warp
