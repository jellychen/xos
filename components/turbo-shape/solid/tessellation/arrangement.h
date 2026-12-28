/**
 * @file arrangement.h
 * @brief Shares planar cap triangulation with multi-region display fills.
 * @details Adapted from SolidCore solidcore-tess. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_ARRANGEMENT_H
#define TS_SOLID_TESSELLATION_ARRANGEMENT_H

#include "solid/construct/section.h"

#include <functional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds one constrained triangulation and classifies each connected cell once.
 * @param section Unique arrangement points and output triangles.
 * @param segments Constraints split at crossings and at existing vertices.
 * @param inside Synchronous predicate for a sample in a connected cell.
 * @return True on successful recovery of the constraints and a consistently oriented fill.
 */
[[nodiscard]] bool FillArrangement(
    Section&                               section,
    std::span<const glm::uvec2>            segments,
    const std::function<bool(glm::dvec2)>& inside);

}

#endif
