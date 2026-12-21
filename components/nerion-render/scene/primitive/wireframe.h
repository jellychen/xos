/**
 * @file wireframe.h
 * @brief Direct construction of Wireframe geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_WIREFRAME_H
#define NXR_RENDER_SCENE_PRIMITIVE_WIREFRAME_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Wireframe geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<WireframeGeometry>() or use it by value.
 */
class WireframeGeometry final : public Geometry {
public:

    /**
     * @brief Extract the unique triangle edges including triangulation diagonals.
     * @param geometry Source triangle geometry.
     */
    explicit WireframeGeometry(const Geometry& geometry);
};

}  // namespace XOS::Nerion
#endif
