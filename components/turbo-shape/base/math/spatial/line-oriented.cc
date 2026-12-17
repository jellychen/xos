/**
 * @file line-oriented.cc
 * @brief Line oriented for geometry primitives.
 */

#include "line-oriented.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the line oriented with its default state.
 */
LineOriented::LineOriented() {
    pi_[0] = 0;
    pi_[1] = 0;
    pi_[2] = 0;
    pi_[3] = 0;
    pi_[4] = 0;
    pi_[5] = 0;
}

/**
 * @brief Initializes the line oriented from the supplied parameters.
 * @param p Vector in the active coordinate frame.
 * @param q Vector in the active coordinate frame.
 */
LineOriented::LineOriented(const glm::vec3& p, const glm::vec3& q) {
    Set(p, q);
}

/**
 * @brief Stores the supplied line oriented value.
 * @param p Vector in the active coordinate frame.
 * @param q Vector in the active coordinate frame.
 */
void LineOriented::Set(const glm::vec3& p, const glm::vec3& q) {
    pi_[0] = p.x * q.y - p.y * q.x;
    pi_[1] = p.x * q.z - p.z * q.x;
    pi_[2] = p.x - q.x;
    pi_[3] = p.y * q.z - p.z * q.y;
    pi_[4] = p.z - q.z;
    pi_[5] = q.y - p.y;
}

/**
 * @brief Classifies relative orientation using the signed line product.
 * @param a First operand.
 * @param b Second operand.
 * @return Computed sign.
 */
Sign LineOriented::Side(const LineOriented& a, const LineOriented& b) {
    auto crossProduct = a.pi_[0] * b.pi_[4] + a.pi_[1] * b.pi_[5] + a.pi_[2] * b.pi_[3] +
                        a.pi_[4] * b.pi_[0] + a.pi_[5] * b.pi_[1] + a.pi_[3] * b.pi_[2];
    return SignOf(crossProduct);
}

}
