/**
 * @file bound.h
 * @brief Encloses boundary events and their ordering predicates.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_BOUND_H
#define TS_SOLID_SKETCH_HATCH_BOUND_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Finite parameter enclosure recording unattainable endpoints separately.
 */
struct Bound {
    /**
     * @brief Lower and upper endpoints in increasing order.
     */
    double lo_, hi_;

    /**
     * @brief Open ends allow a strictly positive or negative sign at a zero endpoint.
     */
    bool low_open_ = false, high_open_ = false;

    /**
     * @brief Compares values and endpoint inclusion for repeated vertex events.
     * @param other Another enclosure.
     * @return True when both limits and both openness flags agree.
     */
    bool operator==(const Bound& other) const noexcept = default;

    /**
     * @brief Encloses an exact sum using its rounding residual.
     * @param a First addend.
     * @param b Second addend.
     * @return Enclosure of a plus b.
     * @throws Refusal On overflow.
     */
    [[nodiscard]] static Bound Sum(double a, double b);

    /**
     * @brief Encloses a product with an explicit fused residual.
     * @param a First factor.
     * @param b Second factor.
     * @return Enclosure of a times b.
     * @throws Refusal On overflow.
     */
    [[nodiscard]] static Bound Product(double a, double b);

    /**
     * @brief Adds enclosures in endpoint order.
     * @param rhs Other enclosure.
     * @return Sum including endpoint flags.
     * @throws Refusal On overflow.
     */
    [[nodiscard]] Bound Add(Bound rhs) const;

    /**
     * @brief Reverses an interval and both endpoint flags.
     * @return Enclosure of the negated quantity.
     */
    [[nodiscard]] Bound Negated() const noexcept {
        return {-hi_, -lo_, high_open_, low_open_};
    }

    /**
     * @brief Subtracts an enclosure.
     * @param rhs Subtrahend.
     * @return Difference enclosure.
     * @throws Refusal On overflow.
     */
    [[nodiscard]] Bound Sub(Bound rhs) const {
        return Add(rhs.Negated());
    }

    /**
     * @brief Multiplies two enclosures.
     * @param rhs Second factor.
     * @return Enclosing product.
     * @throws Refusal On overflow.
     */
    [[nodiscard]] Bound Mul(Bound rhs) const;

    /**
     * @brief Divides by an enclosure strictly away from zero.
     * @param rhs Divisor.
     * @return Enclosing quotient.
     * @throws Refusal On a zero crossing or overflow.
     */
    [[nodiscard]] Bound Div(Bound rhs) const;

    /**
     * @brief Decides the sign without a geometric epsilon.
     * @return Negative one, zero or positive one.
     * @throws Refusal If both signs remain possible.
     */
    [[nodiscard]] int Sign() const;

    /**
     * @brief Finds the representative used to emit a boundary contact.
     * @return Midpoint of the enclosure.
     * @throws Refusal On a nonfinite or out-of-range result.
     */
    [[nodiscard]] double Middle() const;
};

/**
 * @brief Computes an orientation from enclosures of the original coordinate differences.
 * @param a First point.
 * @param b Second point.
 * @param p Query point.
 * @return Sign of the planar determinant.
 * @throws Refusal If unresolved.
 */
[[nodiscard]] int Orient(glm::dvec2 a, glm::dvec2 b, glm::dvec2 p);

}

#endif
