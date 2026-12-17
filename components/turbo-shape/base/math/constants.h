/**
 * @file constants.h
 * @brief Constants for geometry primitives.
 */

#ifndef TS_BASE_MATH_CONSTANTS_H
#define TS_BASE_MATH_CONSTANTS_H

namespace XOS::TS::Math {

/**
 * @brief Single-precision value of pi.
 */
constexpr float kPiFloat = 3.141592653589793;

/**
 * @brief One full turn in radians at single precision.
 */
constexpr float kTwoPiFloat = 2.0f * kPiFloat;

/**
 * @brief Double-precision value of pi.
 */
constexpr double kPiDouble = 3.141592653589793;

/**
 * @brief One full turn in radians at double precision.
 */
constexpr double kTwoPiDouble = 2.0f * kPiDouble;

}

#endif
