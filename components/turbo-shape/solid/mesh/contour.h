/**
 * @file contour.h
 * @brief Recovers exact circular spans in bounded extrusion profiles.
 * @details C++20 adaptation of SolidCore mesh reconstruction. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_CONTOUR_H
#define TS_SOLID_MESH_CONTOUR_H

#include "solid/curve/segment.h"

#include <span>
#include <vector>

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Fits the longest certified runs between original profile vertices.
 * @param points Simplified loop without a duplicate endpoint.
 * @param tolerance Maximum permitted chord deviation in mm.
 * @param epsilon Reconstruction weld scale in mm.
 * @return Ordered lines and arcs, or an empty buffer to retain the polygon.
 */
[[nodiscard]] std::vector<SketchSegment>
FitContour(std::span<const glm::dvec2> points, double tolerance, double epsilon);

}

#endif
