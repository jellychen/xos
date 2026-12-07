/**
 * @file type.h
 * @brief Identifies the exact type of a module transfer value.
 */

#ifndef COMPONENTS_VAL_TYPE_H
#define COMPONENTS_VAL_TYPE_H

#include <cstdint>

namespace XOS::Val {

/**
 * @brief Exact runtime type, independent of the requested conversion.
 */
enum class Type : std::uint8_t {
    /** @brief Explicit absence of a value. */
    NULL_VALUE,
    /** @brief True or false. */
    BOOL,
    /** @brief Signed 64-bit integer. */
    INT64,
    /** @brief Unsigned 64-bit integer. */
    UINT64,
    /** @brief Finite double-precision number. */
    DOUBLE,
    /** @brief Owned byte string. */
    STRING,
    /** @brief Contiguous sequence of values. */
    ARRAY,
    /** @brief Mapping with unique, case-sensitive keys. */
    OBJECT,
    /** @brief Owned binary memory with an explicit byte length. */
    BUFFER,
};

}  // namespace XOS::Val

#endif  // COMPONENTS_VAL_TYPE_H
