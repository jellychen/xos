/**
 * @file extrusion.h
 * @brief Converts reusable font contours into indexed solids.
 */

#ifndef XOS_FONT_EXTRUSION_H
#define XOS_FONT_EXTRUSION_H

#include "mesh.h"
#include "outline.h"

#include <optional>
#include <span>

namespace XOS::Font {

/**
 * @brief Maximum number of chords contributed by one quadratic or cubic.
 */
inline constexpr unsigned kMaxCurveSegments = 16;

/**
 * @brief Sets independent sampling densities for planar curves and rounded rims.
 */
struct Extrusion {
    /**
     * @brief Positive finite total thickness in model units, including both rims.
     */
    double depth_ = 1.0;

    /**
     * @brief Maximum inward radius in model units, zero for square edges.
     * Limited by half the depth and reduced locally to preserve narrow features.
     */
    double radius_ = 0.0;

    /**
     * @brief Requested chords per Bézier, capped at 16. Zero selects adaptive subdivision.
     */
    unsigned curve_segments_ = 0;

    /**
     * @brief Hard limit per quadratic or cubic, 1 to 16. Lines are never sampled.
     */
    unsigned max_curve_segments_ = kMaxCurveSegments;

    /**
     * @brief Positive tangent-turn limit in radians for adaptive subdivision.
     * Zero selects automatic chord error. A fixed curve count takes precedence.
     */
    double curvature_threshold_ = 0.0;

    /**
     * @brief Chords per quarter circle, zero for automatic or 1 (a chamfer) to 256.
     */
    unsigned bevel_segments_ = 0;

    /**
     * @brief False requests an open planar fill at Z = 0 and ignores depth and rim settings.
     */
    bool extrude_ = true;

    /**
     * @brief Optional planar corner radius for inward then outward round offsets.
     * Zero preserves the original silhouette.
     */
    double corner_radius_ = 0.0;

    /**
     * @brief Preferred automatic chord error in model units. Zero derives it from height.
     */
    double tolerance_ = 0.0;
};

/**
 * @brief Union nonzero-filled contours and extrude them along Z.
 * @param outline Borrowed absolute curves starting with MOVE, in model units.
 * @param options Thickness and sampling settings borrowed for this call.
 * @return Owned closed solid or planar fill or no value for invalid, empty or unresolved geometry.
 * @throws std::bad_alloc If the contour or mesh buffers cannot be allocated.
 * @throws std::length_error If a buffer exceeds container capacity.
 */
[[nodiscard]] std::optional<Mesh> Extrude(
    std::span<const Curve> outline,
    const Extrusion&       options = {});

}

#endif
