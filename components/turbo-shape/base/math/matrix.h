/**
 * @file matrix.h
 * @brief Matrix for geometry primitives.
 */

#ifndef TS_BASE_MATH_MATRIX_H
#define TS_BASE_MATH_MATRIX_H

#include "base/require.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/mat4x4.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/matrix_interpolation.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/scalar_constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>

namespace XOS::TS::Math {

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 * @param position Position in model coordinates.
 * @param pointOrVector Flag controlling point or vector.
 * @return Transform.
 */
inline glm::vec3 Transform(const glm::mat4& matrix, const glm::vec3& position, bool pointOrVector) {
    if (pointOrVector) {
        /*
         * Multiply the matrix by the position and get the result as a vector.
         */
        glm::vec4 v = matrix * glm::vec4(position, 1.0f);

        if (!XOS::TS::Base::IsZero(v.w)) {
            v = v / v.w;
        }

        return glm::vec3(v);
    } else {
        /*
         * Multiply the matrix by the position and get the result as a vec3.
         */
        return (glm::vec3)(matrix * glm::vec4(position, 0.0f));
    }
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 * @param position Position in model coordinates.
 * @param pointOrVector Flag controlling point or vector.
 * @return Transform.
 */
inline glm::vec2 Transform(const glm::mat3& matrix, const glm::vec2& position, bool pointOrVector) {
    if (pointOrVector) {
        /*
         * Multiply the matrix by the position and get the result as a vector.
         */
        glm::vec3 v = matrix * glm::vec3(position, 1.0f);

        if (!XOS::TS::Base::IsZero(v.z)) {
            v = v / v.z;
        }

        return glm::vec2(v);
    } else {
        /*
         * Multiply the matrix by the position and get the result as a vec3.
         */
        return (glm::vec2)(matrix * glm::vec3(position, 0.0f));
    }
}

/**
 * @brief Tests equals for the supplied geometry data.
 * @param a Matrix in the active coordinate frame.
 * @param b Matrix in the active coordinate frame.
 * @return True if the supplied values satisfy the test.
 */
inline bool Equals(const glm::mat4& a, const glm::mat4& b) {
    if (&a == &b) {
        return true;
    }

    auto ma = glm::value_ptr(a);
    auto mb = glm::value_ptr(b);
    assert(ma && mb);
    return XOS::TS::Base::Equal(ma[0], mb[0]) && XOS::TS::Base::Equal(ma[1], mb[1]) &&
           XOS::TS::Base::Equal(ma[2], mb[2]) && XOS::TS::Base::Equal(ma[3], mb[3]) &&
           XOS::TS::Base::Equal(ma[4], mb[4]) && XOS::TS::Base::Equal(ma[5], mb[5]) &&
           XOS::TS::Base::Equal(ma[6], mb[6]) && XOS::TS::Base::Equal(ma[7], mb[7]) &&
           XOS::TS::Base::Equal(ma[8], mb[8]) && XOS::TS::Base::Equal(ma[9], mb[9]) &&
           XOS::TS::Base::Equal(ma[10], mb[10]) && XOS::TS::Base::Equal(ma[11], mb[11]) &&
           XOS::TS::Base::Equal(ma[12], mb[12]) && XOS::TS::Base::Equal(ma[13], mb[13]) &&
           XOS::TS::Base::Equal(ma[14], mb[14]) && XOS::TS::Base::Equal(ma[15], mb[15]);
}

/**
 * @brief Tests equals for the supplied geometry data.
 * @param a Matrix in the active coordinate frame.
 * @param b Matrix in the active coordinate frame.
 * @return True if the supplied values satisfy the test.
 */
inline bool Equals(const glm::mat3& a, const glm::mat3& b) {
    if (&a == &b) {
        return true;
    }

    auto ma = glm::value_ptr(a);
    auto mb = glm::value_ptr(b);
    assert(ma && mb);
    return XOS::TS::Base::Equal(ma[0], mb[0]) && XOS::TS::Base::Equal(ma[1], mb[1]) &&
           XOS::TS::Base::Equal(ma[2], mb[2]) && XOS::TS::Base::Equal(ma[3], mb[3]) &&
           XOS::TS::Base::Equal(ma[4], mb[4]) && XOS::TS::Base::Equal(ma[5], mb[5]) &&
           XOS::TS::Base::Equal(ma[6], mb[6]) && XOS::TS::Base::Equal(ma[7], mb[7]) &&
           XOS::TS::Base::Equal(ma[8], mb[8]) && XOS::TS::Base::Equal(ma[9], mb[9]);
}

/**
 * @brief Tests whether the geometry is identity.
 * @param a Matrix in the active coordinate frame.
 * @return True when the input is identity.
 */
inline bool IsIdentity(const glm::mat4& a) {
    auto ma = glm::value_ptr(a);
    return XOS::TS::Base::Equal(ma[0], 1) && XOS::TS::Base::Equal(ma[5], 1) &&
           XOS::TS::Base::Equal(ma[10], 1) && XOS::TS::Base::Equal(ma[15], 1) &&

           XOS::TS::Base::Equal(ma[1], 0) && XOS::TS::Base::Equal(ma[2], 0) &&
           XOS::TS::Base::Equal(ma[3], 0) && XOS::TS::Base::Equal(ma[4], 0) &&
           XOS::TS::Base::Equal(ma[6], 0) && XOS::TS::Base::Equal(ma[7], 0) &&
           XOS::TS::Base::Equal(ma[8], 0) && XOS::TS::Base::Equal(ma[9], 0) &&
           XOS::TS::Base::Equal(ma[11], 0) && XOS::TS::Base::Equal(ma[12], 0) &&
           XOS::TS::Base::Equal(ma[13], 0) && XOS::TS::Base::Equal(ma[14], 0);
}

/**
 * @brief Tests whether the geometry is identity.
 * @param a Matrix in the active coordinate frame.
 * @return True when the input is identity.
 */
inline bool IsIdentity(const glm::mat3& a) {
    auto ma = glm::value_ptr(a);
    return XOS::TS::Base::Equal(ma[0], 1) && XOS::TS::Base::Equal(ma[4], 1) &&
           XOS::TS::Base::Equal(ma[8], 1) &&

           XOS::TS::Base::Equal(ma[1], 0) && XOS::TS::Base::Equal(ma[2], 0) &&
           XOS::TS::Base::Equal(ma[3], 0) && XOS::TS::Base::Equal(ma[5], 0) &&
           XOS::TS::Base::Equal(ma[6], 0) && XOS::TS::Base::Equal(ma[7], 0);
}

}

#endif
