/**
 * @file edges.h
 * @brief Direct construction of Edges geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_EDGES_H
#define NXR_RENDER_SCENE_PRIMITIVE_EDGES_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Edges geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<EdgesGeometry>() or use it by value.
 */
class EdgesGeometry final : public Geometry {
public:

    /**
     * @brief Extract geometric triangle edges as one-pixel line segments.
     * @param geometry Source triangle geometry.
     * @param thresholdAngle Minimum angle between adjacent face normals, in degrees.
     */
    explicit EdgesGeometry(const Geometry& geometry, float thresholdAngle = 1);
};

}  // namespace XOS::Nerion
#endif
