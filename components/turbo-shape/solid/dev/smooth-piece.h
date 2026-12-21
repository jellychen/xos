/**
 * @file smooth-piece.h
 * @brief Bounds smooth pieces of analytic and spline curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_SMOOTH_PIECE_H
#define TS_SOLID_DEV_SMOOTH_PIECE_H

#include "hermite.h"

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Represents an angular circle or ellipse by two scaled radius vectors.
 */
struct AngularConic {
    glm::dvec3 center_, x_, y_;
};

/**
 * @brief Accepts a line, angular conic, indexed polyline or spline for smooth decomposition.
 */
using SmoothSource = std::variant<
    SpatialLine,
    AngularConic,
    std::span<const glm::dvec3>,
    std::reference_wrapper<const Curve>>;

/**
 * @brief Owns the local data for one smooth parameter interval.
 */
class SmoothPiece {
public:

    /**
     * @brief Returns the supported parameter interval.
     * @return Inclusive native limits.
     */
    [[nodiscard]] glm::dvec2 Span() const noexcept {
        return span_;
    }

    /**
     * @brief Returns bounds for derivative orders one through four.
     * @return Derivative norm bounds.
     */
    [[nodiscard]] const DerivativeRates& Rates() const noexcept {
        return rates_;
    }

    /**
     * @brief Reports the positional allowance for extraction and evaluation.
     * @return Absolute distance in model units.
     */
    [[nodiscard]] double Slack() const noexcept {
        return slack_;
    }

    /**
     * @brief Evaluates the point and native first derivative on this piece.
     * @param t Parameter within the interval.
     * @return Position and derivative or no value on invalid input.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> At(double t) const noexcept;

private:

    /**
     * @brief Allows the decomposition routine to set the bounds and local controls.
     * @param source Input curve.
     * @param span Requested subinterval.
     */
    friend std::optional<std::vector<SmoothPiece>> SmoothPieces(
        const SmoothSource& source,
        glm::dvec2          span);

    /**
     * @brief Creates storage for a validated piece.
     */
    SmoothPiece() = default;

    glm::dvec2                                                       span_{};
    DerivativeRates                                                  rates_{};
    double                                                           slack_ = 0., origin_ = 0.;
    std::variant<SpatialLine, AngularConic, std::vector<glm::dvec4>> local_;
};

/**
 * @brief Decomposes a curve into owned smooth pieces with derivative bounds.
 * @param source Line, conic, indexed chain or spline.
 * @param span Increasing native limits.
 * @return Contiguous pieces or no value when coverage or bounds are unavailable.
 */
[[nodiscard]] std::optional<std::vector<SmoothPiece>> SmoothPieces(
    const SmoothSource& source,
    glm::dvec2          span);

}

#endif
