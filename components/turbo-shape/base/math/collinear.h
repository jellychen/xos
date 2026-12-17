/**
 * @file collinear.h
 * @brief Collinear for geometry primitives.
 */

#ifndef TS_BASE_MATH_COLLINEAR_H
#define TS_BASE_MATH_COLLINEAR_H

#include "base/require.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Collinear for geometry.
 */
class Collinear final {
public:

    /**
     * @brief Initializes the collinear with its default state.
     */
    Collinear() = default;

    /**
     * @brief Initializes the collinear from the supplied parameters.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     */
    Collinear(const glm::vec2& a, const glm::vec2& b);

private:

    /**
     * @brief First component.
     */
    glm::vec2 a_;

    /**
     * @brief Second component.
     */
    glm::vec2 b_;

public:

    /**
     * @brief Stores the supplied collinear value.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     */
    void Set(const glm::vec2& a, const glm::vec2& b);

    /**
     * @brief Tests whether the collinear is on line.
     * @param v Vector in the active coordinate frame.
     * @return True when the collinear is on line.
     */
    bool IsOnLine(const glm::vec2& v) const;
};

}

#endif
