/**
 * @file basis.h
 * @brief Defines one immutable B-spline parameter direction and its local derivatives.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BASIS_H
#define TS_SOLID_NURBS_BASIS_H

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

namespace Detail {
class BezierStack;
}

/**
 * @brief Local coefficients through fourth order, indexed by order and control offset.
 */
struct BasisValues {
    /**
     * @brief Index of the first active control and its at most 17 consecutive coefficients.
     */
    std::size_t                           first_ = 0;
    std::array<std::array<double, 17>, 5> rows_{};
};

/**
 * @brief Owns a nondecreasing knot vector. Evaluation continues the end polynomials.
 */
class Basis {
public:

    /**
     * @brief Reports the degree bound supported by the local evaluators.
     * @return Highest degree accepted by basis construction.
     */
    [[nodiscard]] static constexpr unsigned MaxDegree() noexcept {
        return 16;
    }

    /**
     * @brief Reports the per-axis knot budget, counting all repetitions.
     * @return Maximum number of stored knot values.
     */
    [[nodiscard]] static constexpr std::size_t MaxKnots() noexcept {
        return 1u << 18;
    }

    /**
     * @brief Checks the active interval, multiplicities and knot budget before copying.
     * @param degree Polynomial degree from one to sixteen.
     * @param knots Full sequence including end knots.
     * @return An owned basis or no value on invalid input.
     */
    [[nodiscard]] static std::optional<Basis> Create(
        unsigned                degree,
        std::span<const double> knots);

    /**
     * @brief Validates and adopts an already owned full knot sequence.
     * @param degree Polynomial degree from one to sixteen.
     * @param knots Full sequence transferred on success.
     * @return A basis retaining the original allocation, or no value.
     */
    [[nodiscard]] static std::optional<Basis> Adopt(unsigned degree, std::vector<double>&& knots);

    /**
     * @brief Creates a unit-domain clamped basis with uniformly spaced internal knots.
     * @param degree Polynomial degree.
     * @param count Control count, or zero for a single Bezier span.
     * @return The requested space or no value on invalid dimensions.
     */
    [[nodiscard]] static std::optional<Basis> Uniform(unsigned degree, std::size_t count = 0);

    /**
     * @brief Reads the degree shared by all spans.
     * @return Polynomial degree.
     */
    [[nodiscard]] unsigned Degree() const noexcept {
        return degree_;
    }

    /**
     * @brief Reads the control count implied by the knots.
     * @return Number of controls.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return knots_.size() - degree_ - 1;
    }

    /**
     * @brief Borrows the ordered full knot vector.
     * @return A view valid for the lifetime of this unmodified value.
     */
    [[nodiscard]] std::span<const double> Knots() const noexcept {
        return knots_;
    }

    /**
     * @brief Reads the active interval.
     * @return First and last parameters including both endpoints.
     */
    [[nodiscard]] glm::dvec2 Range() const noexcept {
        return {knots_[degree_], knots_[Count()]};
    }

    /**
     * @brief Checks for interpolating boundaries, ignoring the two inactive exterior knots.
     * @return True when endpoint controls represent both limits.
     */
    [[nodiscard]] bool IsClamped() const noexcept;

    /**
     * @brief Selects the N_BasisFindSpan interval, skipping tiny end spans at the domain limits.
     * @param t Curve parameter, extended outside the active interval.
     * @param left Select the preceding span exactly at an interior knot.
     * @return Index of the left knot of the span.
     */
    [[nodiscard]] std::size_t Span(double t, bool left = false) const noexcept;

    /**
     * @brief Evaluates a local basis and derivatives at a parameter.
     * @param t Finite parameter in native units.
     * @param order Largest derivative, at most four.
     * @param left Select the left limit at knots.
     * @return Coefficients or no value on an invalid request or overflow.
     */
    [[nodiscard]] std::optional<BasisValues>
    Evaluate(double t, unsigned order = 2, bool left = false) const noexcept;

    /**
     * @brief Compares exact spline spaces before combining homogeneous control nets.
     * @param other Second space to compare.
     * @return True for identical degrees and knots.
     */
    [[nodiscard]] bool operator==(const Basis& other) const noexcept = default;

private:

    friend class Detail::BezierStack;

    /**
     * @brief Takes ownership of an already validated knot vector.
     * @param degree Degree of this space.
     * @param knots Expanded knots transferred by the factory.
     */
    Basis(unsigned degree, std::vector<double>&& knots) noexcept;

    /**
     * @brief Fixed degree and full knot vector with repeated knots preserved.
     */
    unsigned            degree_;
    std::vector<double> knots_;
};

}

#endif
