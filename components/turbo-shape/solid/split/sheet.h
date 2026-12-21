/**
 * @file sheet.h
 * @brief Shares planar projection for bounded cuts and trims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SHEET_H
#define TS_SOLID_SPLIT_SHEET_H

#include "solid/construct/section.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Projects an oriented face into a supplied orthonormal drawing frame.
 * @param points Shared position table.
 * @param face Oriented rings on the drawing plane.
 * @param frame Coordinates retained by the caller.
 * @return Independent planar loops ready for profile validation.
 */
[[nodiscard]] Region
ProjectFace(std::span<const glm::dvec3> points, const PlanarFace& face, const PlaneForm& frame);

}

#endif
