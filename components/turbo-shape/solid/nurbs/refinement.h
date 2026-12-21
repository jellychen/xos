/**
 * @file refinement.h
 * @brief Precomputes local Boehm factors shared by all rows of a tensor edit.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_REFINEMENT_H
#define TS_SOLID_NURBS_REFINEMENT_H

#include "basis.h"

#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Restricts or refines a homogeneous polygon without allocating per row.
 * @details Prepare once in one direction, then apply to independent strided polygons.
 */
class Refinement {
public:

    /**
     * @brief Prepares one insertion without increasing multiplicity beyond the degree.
     * @param space Parameter direction to refine.
     * @param t Native knot value.
     * @return Refined basis on success.
     */
    [[nodiscard]] std::optional<Basis> Insert(const Basis& space, double t);

    /**
     * @brief Prepares an exact restriction, retaining only active support.
     * @param space Parameter direction to restrict.
     * @param start First parameter to retain.
     * @param end Last parameter to retain.
     * @return Basis clamped at both ends on success.
     */
    [[nodiscard]] std::optional<Basis> Segment(const Basis& space, double start, double end);

    /**
     * @brief Applies the prepared factors to a single row or column.
     * @param source First control of the original polygon.
     * @param target First control of the distinct result polygon.
     * @param stride Positive spacing between controls along either polygon.
     */
    void Apply(const glm::dvec4* source, glm::dvec4* target, std::size_t stride = 1) const noexcept;

private:

    /**
     * @brief Stores one row of interpolation weights before the knot sequence changes.
     * @param knots Current local knot sequence.
     * @param span Index of the last control affected by this insertion.
     * @param t Inserted parameter value.
     * @param row Index in the fixed work table.
     */
    void Prepare(std::span<const double> knots, std::size_t span, double t, unsigned row) noexcept;

    /**
     * @brief Control interval, optional insertion span and blend counts at the two ends.
     */
    std::size_t first_ = 0, count_ = 0, insertion_ = 0;
    unsigned    degree_ = 0, left_ = 0, right_ = 0;

    /**
     * @brief Only the active degree entries of each prepared row are read.
     */
    std::array<std::array<glm::dvec2, 16>, 32> factors_;
};
}

}

#endif
