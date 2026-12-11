/**
 * @file affine.h
 * @brief Affine transformations of points and reusable paths.
 */

#ifndef XOS_PICASSO_GEOMETRY_AFFINE_H
#define XOS_PICASSO_GEOMETRY_AFFINE_H

#include "path.h"

#include <optional>

namespace XOS::Picasso {

/**
 * @brief A 2D affine transform stored as two basis columns and a translation.
 */
struct Affine {
    /**
     * @brief Horizontal component of the mapped x basis vector.
     */
    double xx_ = 1.0;

    /**
     * @brief Vertical component of the mapped x basis vector.
     */
    double yx_ = 0.0;

    /**
     * @brief Horizontal component of the mapped y basis vector.
     */
    double xy_ = 0.0;

    /**
     * @brief Vertical component of the mapped y basis vector.
     */
    double yy_ = 1.0;

    /**
     * @brief Horizontal coordinate of the mapped origin.
     */
    double tx_ = 0.0;

    /**
     * @brief Vertical coordinate of the mapped origin.
     */
    double ty_ = 0.0;

    /**
     * @brief Maps a point into the destination coordinate system.
     * @param point Position in the source coordinate system.
     * @return Position after applying the linear component and translation.
     */
    [[nodiscard]] Point Map(Point point) const noexcept;

    /**
     * @brief Computes the composition in application order.
     * @param next Transformation applied after this transformation.
     * @return Transformation equivalent to the two maps in sequence.
     */
    [[nodiscard]] Affine FollowedBy(const Affine& next) const noexcept;

    /**
     * @brief Checks whether the transform leaves coordinates unchanged.
     * @return Whether every component equals the corresponding identity component.
     */
    [[nodiscard]] bool IsIdentity() const noexcept;

    /**
     * @brief Inverts the linear map and translation.
     * @return The inverse when finite and nonsingular, otherwise no value.
     */
    [[nodiscard]] std::optional<Affine> Inverse() const noexcept;
};

/**
 * @brief Maps an entire path without flattening its curves.
 * @param path Geometry in the transform's input coordinates.
 * @param matrix Transformation to apply.
 * @return A new path with all endpoints and controls mapped.
 * @throws std::invalid_argument If a mapped coordinate is outside the path domain.
 */
[[nodiscard]] Path TransformPath(const Path& path, const Affine& matrix);

}

#endif
