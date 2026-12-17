/**
 * @file line-oriented.h
 * @brief Line oriented for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_LINE_ORIENTED_H
#define TS_BASE_MATH_SPATIAL_LINE_ORIENTED_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Classifies a scalar relative to zero.
 */
enum class Sign {
    /**
     * @brief A value below zero.
     */
    NEGATIVE = -1,

    /**
     * @brief A value equal to zero.
     */
    ZERO = 0,

    /**
     * @brief A value above zero.
     */
    POSITIVE = 1,
};

/**
 * @brief Classifies a signed value relative to zero.
 * @param x X component.
 * @return Sign of the input relative to zero.
 */
template <class T>
inline Sign SignOf(T x) {
    return (x > 0) ? Sign::POSITIVE : ((x < 0) ? Sign::NEGATIVE : Sign::ZERO);
}

/**
 * @brief Line oriented for geometry.
 */
class LineOriented final {
public:

    /**
     * @brief Initializes the line oriented with its default state.
     */
    LineOriented();

    /**
     * @brief Initializes the line oriented from the supplied parameters.
     * @param p Vector in the active coordinate frame.
     * @param q Vector in the active coordinate frame.
     */
    LineOriented(const glm::vec3& p, const glm::vec3& q);

    /**
     * @brief Stores the supplied line oriented value.
     * @param p Vector in the active coordinate frame.
     * @param q Vector in the active coordinate frame.
     */
    void Set(const glm::vec3& p, const glm::vec3& q);

    /**
     * @brief Classifies relative orientation using the signed line product.
     * @param a First operand.
     * @param b Second operand.
     * @return Computed sign.
     */
    static Sign Side(const LineOriented& a, const LineOriented& b);

    /**
     * @brief Component PI.
     */
    std::array<Math::Scalar, 6> pi_;
};

}

#endif
