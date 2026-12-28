/**
 * @file validation.h
 * @brief Declares geometric and topological checks specific to layered text meshes.
 */

#ifndef XOS_FONT_VALIDATION_H
#define XOS_FONT_VALIDATION_H

#include "profile.h"

namespace XOS::Font::Detail {

/**
 * @brief Check that the projected domain is simple and has one incident fan per rim vertex.
 * @param profile Indexed domain with no interior vertices.
 * @return True for a nonintersecting triangulated fill with the specified boundary.
 * @throws std::bad_alloc If sweep or link storage cannot grow.
 * @throws std::length_error If the domain exceeds container capacity.
 */
[[nodiscard]] bool IsValidProfile(const Profile& profile);

/**
 * @brief Check the actual triangle projections and areas after forming the solid.
 * @param mesh Indexed layers and caps constructed from a verified profile.
 * @param wall Half the straight wall height, zero when the two rims meet.
 * @return True when both halves tile the original footprint without folds.
 */
[[nodiscard]] bool IsValidSolid(const Mesh& mesh, double wall) noexcept;

}

#endif
