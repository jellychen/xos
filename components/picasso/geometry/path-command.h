/**
 * @file path-command.h
 * @brief Storage shared by path consumers.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_COMMAND_H
#define XOS_PICASSO_GEOMETRY_PATH_COMMAND_H

#include "point.h"

#include <array>
#include <cstddef>
#include <cmath>

namespace XOS::Picasso {

/**
 * @brief Identifies the points carried by a path command.
 */
enum class PathVerb {
    /**
     * @brief Start a contour at point zero.
     */
    MOVE,

    /**
     * @brief Continue a contour to point zero.
     */
    LINE,

    /**
     * @brief Use two cubic control points followed by an endpoint.
     */
    CUBIC,

    /**
     * @brief Return to the contour origin.
     */
    CLOSE,

    /**
     * @brief Use a single quadratic control followed by the endpoint.
     */
    QUADRATIC,
};

/**
 * @brief One absolute path command in traversal order.
 */
struct PathCommand {
    /**
     * @brief Operation describing how to interpret the command coordinates.
     */
    PathVerb verb_;

    /**
     * @brief Endpoint and control points in the order defined by the verb.
     */
    std::array<Point, 3> points_{};

    /**
     * @brief Test whether a command has Bézier controls.
     * @return True for either supported curve degree.
     */
    [[nodiscard]] bool IsCurve() const noexcept {
        return verb_ == PathVerb::CUBIC || verb_ == PathVerb::QUADRATIC;
    }

    /**
     * @brief Count meaningful entries, excluding unused command storage.
     * @return Number of explicit coordinates.
     */
    [[nodiscard]] std::size_t PointCount() const noexcept {
        switch (verb_) {
        case PathVerb::CLOSE:     return 0;
        case PathVerb::QUADRATIC: return 2;
        case PathVerb::CUBIC:     return 3;
        default:                  return 1;
        }
    }

    /**
     * @brief Elevate a quadratic exactly for consumers using cubic arithmetic.
     * @param start Current point immediately before this command.
     * @return Cubic controls and endpoint, or the original data for other commands.
     */
    [[nodiscard]] std::array<Point, 3> CubicPoints(Point start) const noexcept {
        if (verb_ != PathVerb::QUADRATIC) {
            return points_;
        }
        const auto handle = [&](Point p) {
            return Point{
                std::lerp(p.x_, points_[0].x_, 2.0 / 3.0),
                std::lerp(p.y_, points_[0].y_, 2.0 / 3.0)};
        };
        return {handle(start), handle(points_[1]), points_[1]};
    }

    /**
     * @brief Compares the verb and absolute coordinates of two commands.
     * @param other Command to compare.
     * @return Whether both commands describe the same geometry.
     */
    [[nodiscard]] bool operator==(const PathCommand& other) const noexcept {
        if (verb_ != other.verb_) {
            return false;
        }
        for (std::size_t i = 0; i < points_.size(); ++i) {
            if (points_[i].x_ != other.points_[i].x_ || points_[i].y_ != other.points_[i].y_) {
                return false;
            }
        }
        return true;
    }
};

}

#endif
