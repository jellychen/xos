/**
 * @file profile.h
 * @brief Shares a triangulated planar domain between the cap and wall builders.
 */

#ifndef XOS_FONT_PROFILE_H
#define XOS_FONT_PROFILE_H

#include "extrusion.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Font::Detail {

/**
 * @brief A planar mesh whose vertices all lie on disjoint oriented boundary cycles.
 */
struct Profile {
    /**
     * @brief Accepted opening radius in model units, zero for the original footprint.
     */
    double corner_radius_ = 0.0;

    /**
     * @brief Positive model-space deviation used to resolve automatic rim chords.
     */
    double tolerance_ = 0.0;

    /**
     * @brief Original silhouette in model units, one entry per boundary vertex.
     */
    std::vector<Point> points_;

    /**
     * @brief Successor of each vertex with the filled region to the left.
     */
    std::vector<unsigned> next_;

    /**
     * @brief Counterclockwise cap triangles addressing points_.
     */
    std::vector<std::array<unsigned, 3>> triangles_;
};

/**
 * @brief Flatten curves, resolve overlaps and verify the triangulation boundary.
 * @param outline Oriented path commands in model coordinates.
 * @param options Curve resolution and optional planar corner rounding.
 * @return Owned planar domain or no value for invalid or ambiguous contours.
 * @throws std::bad_alloc If geometry buffers cannot grow.
 * @throws std::length_error If the outline exceeds container capacity.
 */
[[nodiscard]] std::optional<Profile> BuildProfile(
    std::span<const Curve> outline,
    const Extrusion&       options);

/**
 * @brief Build a planar fill or sweep a previously validated domain.
 * @param profile Borrowed domain with simple cycles and consistent vertex fans.
 * @param options Depth, rim and output mode.
 * @return Independent surface or no value on invalid settings or collapsed geometry.
 * @throws std::bad_alloc If surface buffers cannot grow.
 * @throws std::length_error If output exceeds container capacity.
 */
[[nodiscard]] std::optional<Mesh> BuildMesh(const Profile& profile, const Extrusion& options);

/**
 * @brief Compute the oriented double area spanned by two planar vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Positive for a counterclockwise turn.
 */
[[nodiscard]] inline double Cross(Point a, Point b) noexcept {
    return a.x_ * b.y_ - a.y_ * b.x_;
}

}

#endif
