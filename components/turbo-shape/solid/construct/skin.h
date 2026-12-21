/**
 * @file skin.h
 * @brief Interpolates projective section rows in a single banded solve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SKIN_H
#define TS_SOLID_CONSTRUCT_SKIN_H

#include "solid/nurbs/basis.h"

#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Fits the section direction of a skin using averaged column chord parameters.
 * @param rows Section-major homogeneous coordinates, replaced by spline controls on success.
 * @param count Number of sections with the same nonzero row width.
 * @param degree Requested degree, one through three, lowered for short sequences.
 * @param parameters Strictly increasing parameters from zero to one, empty for chord lengths.
 * @return Interpolating basis or no value when the row system cannot be certified.
 */
[[nodiscard]] std::optional<Basis> FitSkin(
    std::span<glm::dvec4>   rows,
    unsigned                count,
    unsigned                degree,
    std::span<const double> parameters = {});

}

#endif
