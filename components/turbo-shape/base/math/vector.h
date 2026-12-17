/**
 * @file vector.h
 * @brief Vector for geometry primitives.
 */

#ifndef TS_BASE_MATH_VECTOR_H
#define TS_BASE_MATH_VECTOR_H

#include "base/require.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/mat4x4.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/intersect.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/matrix_interpolation.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/scalar_constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace XOS::TS::Math {

/**
 * @brief Tests equals for the supplied geometry data.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @return True if the supplied values satisfy the test.
 */
inline bool Equals(const glm::vec2& a, const glm::vec2& b) {
    if (&a == &b) {
        return true;
    }

    return XOS::TS::Base::Equal(a.x, b.x) && XOS::TS::Base::Equal(a.y, b.y);
}

/**
 * @brief Tests equals for the supplied geometry data.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @return True if the supplied values satisfy the test.
 */
inline bool Equals(const glm::vec3& a, const glm::vec3& b) {
    if (&a == &b) {
        return true;
    }

    /*
     * Otherwise, compare the x, y, and z values.
     */
    return XOS::TS::Base::Equal(a.x, b.x) && XOS::TS::Base::Equal(a.y, b.y) &&
           XOS::TS::Base::Equal(a.z, b.z);
}

/**
 * @brief Tests equals for the supplied geometry data.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @return True if the supplied values satisfy the test.
 */
inline bool Equals(const glm::vec4& a, const glm::vec4& b) {
    if (&a == &b) {
        return true;
    }

    /*
     * Otherwise, compare the values.
     */
    return XOS::TS::Base::Equal(a.x, b.x) && XOS::TS::Base::Equal(a.y, b.y) &&
           XOS::TS::Base::Equal(a.z, b.z) && XOS::TS::Base::Equal(a.w, b.w);
}

/**
 * @brief Computes the normal result for geometry.
 * @param dir Direction vector.
 * @return Normal.
 */
inline glm::vec3 Normal(const glm::vec3& dir) {
    auto normal = glm::vec3(0, dir.z, -dir.y);

    if (XOS::TS::Base::IsZero(glm::length(normal))) {
        normal = glm::vec3(-dir.y, dir.x, 0);
    } else if (XOS::TS::Base::IsZero(glm::length(normal))) {
        normal = glm::vec3(-dir.z, 0, dir.x);
    }

    return glm::normalize(normal);
}

/**
 * @brief Writes diagnostic values to the selected output stream.
 * @param v Vector in the active coordinate frame.
 */
inline void Print(const glm::vec2& v) {
    printf("vec2: %f %f\n", v.x, v.y);
}

/**
 * @brief Writes diagnostic values to the selected output stream.
 * @param v Vector in the active coordinate frame.
 */
inline void Print(const glm::vec3& v) {
    printf("vec3: %f %f %f\n", v.x, v.y, v.z);
}

/**
 * @brief Writes diagnostic values to the selected output stream.
 * @param v Vector in the active coordinate frame.
 */
inline void Print(const glm::vec4& v) {
    printf("vec4: %f %f %f %f\n", v.x, v.y, v.z, v.w);
}

}

#endif
