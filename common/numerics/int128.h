/**
 * @file int128.h
 * @brief Provides the upstream Abseil int128 API.
 */

#ifndef COMMON_NUMERICS_INT128_H
#define COMMON_NUMERICS_INT128_H

#include <absl/numeric/int128.h>

namespace XOS::Common {

/**
 * @brief Represents a signed 128-bit integer.
 */
using Int128 = absl::int128;

/**
 * @brief Represents an unsigned 128-bit integer.
 */
using UInt128 = absl::uint128;

/**
 * @brief Constructs a signed integer from its high and low halves.
 */
using absl::MakeInt128;

/**
 * @brief Constructs an unsigned integer from its high and low halves.
 */
using absl::MakeUint128;

/**
 * @brief Returns the signed high half.
 */
using absl::Int128High64;

/**
 * @brief Returns the low half of a signed integer.
 */
using absl::Int128Low64;

/**
 * @brief Returns the high half of an unsigned integer.
 */
using absl::Uint128High64;

/**
 * @brief Returns the low half of an unsigned integer.
 */
using absl::Uint128Low64;

}  // namespace XOS::Common

#endif  // COMMON_NUMERICS_INT128_H
