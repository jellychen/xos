/**
 * @file collinear.cc
 * @brief Collinear for geometry primitives.
 */

#include "collinear.h"

namespace XOS::TS::Math {

/**
 * @brief Initializes the collinear from the supplied parameters.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 */
Collinear::Collinear(const glm::vec2& a, const glm::vec2& b) {
    Set(a, b);
}

/**
 * @brief Stores the supplied collinear value.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 */
void Collinear::Set(const glm::vec2& a, const glm::vec2& b) {
    a_ = a;
    b_ = b;
}

/**
 * @brief Tests whether the collinear is on line.
 * @param v Vector in the active coordinate frame.
 * @return True when the collinear is on line.
 */
bool Collinear::IsOnLine(const glm::vec2& v) const {
    if (Equals(a_, v) || Equals(b_, v)) {
        return true;
    }
    auto ab = b_ - a_;
    auto av = v - a_;
    return XOS::TS::Base::IsZero(ab.x * av.y - ab.y * av.x);
}

}
