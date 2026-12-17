/**
 * @file types.h
 * @brief Types for halfedge mesh.
 */

#ifndef TS_SURFACE_TYPES_H
#define TS_SURFACE_TYPES_H

#include "base/require.h"
#include "base/math/vector.h"
#include "mat-vec.h"

#include <cstdint>
#include <limits>

namespace XOS::TS::Surface {

/**
 * @brief Coordinate precision shared by the surface and its attribute columns.
 */
#ifdef TS_SCALAR_TYPE_64
using Scalar = double;
#else
using Scalar = float;
#endif

using Point = Vector<Scalar, 3>;

using Normal = Vector<Scalar, 3>;

using Color = Vector<Scalar, 3>;

using DIR = Vector<Scalar, 3>;

using TexCoord = Vector<Scalar, 2>;

/**
 * @brief Unsigned handle width shared by all translation units in the surface build.
 */
#ifdef TS_INDEX_TYPE_64
using IndexType = std::uint_least64_t;
#else
using IndexType = std::uint_least32_t;
#endif

/**
 * @brief All-ones sentinel for invalid connectivity at the configured handle width.
 */
inline constexpr IndexType kMaxIndex = std::numeric_limits<IndexType>::max();

/**
 * @brief Converts the input to glm.
 * @param v Vector in the active coordinate frame.
 * @return Computed vec2.
 */
inline glm::vec2 ToGLM(const Vector<Scalar, 2>& v) {
    return glm::vec2(v[0], v[1]);
}

/**
 * @brief Converts the input to glm.
 * @param v Vector in the active coordinate frame.
 * @return Computed vec3.
 */
inline glm::vec3 ToGLM(const Vector<Scalar, 3>& v) {
    return glm::vec3(v[0], v[1], v[2]);
}

/**
 * @brief Computes the mix result for halfedge connectivity.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param offset Displacement or starting offset.
 * @return Computed value.
 */
inline Vector<Scalar, 3> Mix(const Vector<Scalar, 3>& a, const Vector<Scalar, 3>& b, float offset) {
    return a * (1.0 - offset) + b * offset;
}

/**
 * @brief Computes the mix result for halfedge connectivity.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param offset Displacement or starting offset.
 * @return Computed value.
 */
inline Vector<Scalar, 2> Mix(const Vector<Scalar, 2>& a, const Vector<Scalar, 2>& b, float offset) {
    return a * (1.0 - offset) + b * offset;
}

}

#endif
