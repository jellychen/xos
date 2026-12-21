/**
 * @file sweep.h
 * @brief Sweeps placed sections along paths or through affine stations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SWEEP_H
#define TS_SOLID_CONSTRUCT_SWEEP_H

#include "solid/topo/body.h"

#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Frame used to move a profile drawn at the start of its path.
 */
enum class SweepFrame {
    /**
     * @brief Transport the section without roll along tangent lines and circular arcs.
     */
    FOLLOW,

    /**
     * @brief Translate the profile without rotating it.
     */
    TRANSLATE,

    /**
     * @brief Keep the projected reference direction fixed when using SweepPoints.
     */
    DIRECTION
};

/**
 * @brief Carries the profile along a path without changing its orientation.
 * @param profile Clamped U curve at the path start.
 * @param path Clamped V path with positive weights.
 * @return Exact translation surface or an empty handle for invalid inputs.
 */
[[nodiscard]] Surface SweepSurface(const Curve& profile, const Curve& path);

/**
 * @brief Sweeps closed curve loops including holes along a placed path.
 * @param profile Exterior followed by complete hole loops at the first station.
 * @param path Ordered path in world coordinates. Follow requires tangent line and arc joins.
 * @param frame Transport mode. A closed path must return the section to its start.
 * @return Validated solid with shared station boundaries or failure.
 */
[[nodiscard]] Body Sweep(
    std::span<const Curve> profile,
    std::span<const Curve> path,
    SweepFrame             frame = SweepFrame::FOLLOW);

/**
 * @brief Sweeps a polygonal region drawn at the path start.
 * @param profile Borrowed planar sketch.
 * @param path Connected spatial curves.
 * @param frame Section transport along the path.
 * @return Closed oriented shell or failure.
 */
[[nodiscard]] Body
Sweep(const Region& profile, std::span<const Curve> path, SweepFrame frame = SweepFrame::FOLLOW);

/**
 * @brief Uses exact affine images of a section as interpolating loft stations.
 * @param profile Closed source curves in model space.
 * @param stations Two to 4096 regular affine matrices for column vectors.
 * @return Capped solid or failure on a singular map or invalid skin.
 */
[[nodiscard]] Body SweepStations(
    std::span<const Curve>      profile,
    std::span<const glm::dmat4> stations);

}

#endif
