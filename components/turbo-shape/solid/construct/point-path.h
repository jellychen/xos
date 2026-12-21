/**
 * @file point-path.h
 * @brief Converts ordered spatial sketch pieces into clamped path curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_POINT_PATH_H
#define TS_SOLID_CONSTRUCT_POINT_PATH_H

#include "solid/curve/curve.h"

namespace XOS::TS::Solid {

/**
 * @brief One borrowed path piece. Supply either fit points or explicit spans.
 */
struct PointPiece {
    /**
     * @brief Points in drawing order, joined by lines or a centripetal interpolant.
     */
    std::span<const glm::dvec3> points_{};

    /**
     * @brief Explicit lines, arcs and positive-weight splines in native parameters.
     */
    std::span<const Curve> spans_{};

    /**
     * @brief Fit a cubic through points and optionally traverse the whole piece backwards.
     */
    bool spline_ = false, reversed_ = false;
};

/**
 * @brief Builds a connected path without altering the source data.
 * @param path Ordered pieces, with a shared endpoint between successive pieces.
 * @return One curve per segment or supplied span, empty on invalid or disconnected data.
 */
[[nodiscard]] std::vector<Curve> PathCurves(std::span<const PointPiece> path);

}

#endif
