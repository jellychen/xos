/**
 * @file path-command.h
 * @brief Storage shared by path consumers.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_COMMAND_H
#define XOS_PICASSO_GEOMETRY_PATH_COMMAND_H

#include "point.h"

#include <array>
#include <cstddef>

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
