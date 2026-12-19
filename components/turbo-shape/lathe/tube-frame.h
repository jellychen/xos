/**
 * @file tube-frame.h
 * @brief Internal sampling and validation contracts for the tube builder.
 */

#ifndef TS_LATHE_TUBE_FRAME_H
#define TS_LATHE_TUBE_FRAME_H

#include "tube.h"

#include <vector>

namespace XOS::TS::Lathe::Detail {

/**
 * @brief Orthonormal cross section attached to one sample of the path.
 */
struct TubeFrame {
    /**
     * @brief Center after optional spiral displacement.
     */
    glm::dvec3 center_;

    /**
     * @brief Transported first axis including tilt.
     */
    glm::dvec3 x_;

    /**
     * @brief Transported second axis including tilt.
     */
    glm::dvec3 y_;

    /**
     * @brief Cumulative arc length, normalized after transport.
     */
    double distance_;

    /**
     * @brief Radius in model units after taper.
     */
    double radius_;

    /**
     * @brief Index of the control starting this interval.
     */
    size_t segment_;

    /**
     * @brief Local interpolation weight for shape attributes.
     */
    double fraction_;
};

/**
 * @brief Samples the spine and corrects the accumulated rotation on closed paths.
 * @param path Validated control points.
 * @param options Sampling and deformation settings.
 * @param sides Size of the resolved profile.
 * @param frames Destination in path order.
 * @return True for a finite, regular path within the face limit.
 */
[[nodiscard]] bool SampleTube(
    std::span<const TubePoint> path,
    const TubeOptions&         options,
    size_t                     sides,
    std::vector<TubeFrame>&    frames);

/**
 * @brief Checks every generated triangle for unintended contact.
 * @param soup Mesh of quads followed by optional triangular caps.
 * @return True for an embedded surface.
 */
[[nodiscard]] bool EmbeddedTube(const Soup& soup);

}

#endif
