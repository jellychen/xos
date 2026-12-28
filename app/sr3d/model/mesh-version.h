/**
 * @file mesh-version.h
 * @brief A version shares the authored cage across preview levels.
 */
#ifndef APP_SR3D_MODEL_MESH_VERSION_H
#define APP_SR3D_MODEL_MESH_VERSION_H

#include "loader.h"
#include "cage.h"

namespace XOS::TS::Surface {
class Mesh;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief A version shares the authored cage across preview levels.
 */
struct MeshVersion {
    /** @brief For tiled strokes the cage is the immutable topology. ResolveCage reads current
     * coordinates. */
    std::shared_ptr<const struct SculptTiles> tiles_;
    std::shared_ptr<const Cage>               cage_;
    std::shared_ptr<const Nerion::Geometry>   display_;
    /** @brief Low-resolution surface drawn only with a live modifier in edit mode. */
    std::shared_ptr<const Nerion::Geometry> control_;
    bool                                    smooth_ = false;
    glm::vec3                               center_{};
    std::array<float, 3>                    size_{};
    int                                     level_ = 0;
    /** @brief Preserve mask, face-set and color channels across strokes and undo. */
    std::shared_ptr<const TS::Surface::Mesh> sculpt_;
    /** @brief Immutable inactive sculpt levels shared by successive stroke versions. */
    std::shared_ptr<const struct SculptLevels> levels_;
    /** @brief A generated version retains its settings until a destructive mesh edit. */
    std::shared_ptr<const struct TextSpec> text_;
    /** @brief Rest points, armature, influences and tracks for this exact topology. */
    std::shared_ptr<const std::string> rig_;
    /** @brief When set, the cage is exclusively a render, pick and mesh export cache. */
    std::shared_ptr<const struct SurfaceModel> surface_;
    /** @brief Only the exact immutable version certified by the solid solver may report closure. */
    std::weak_ptr<const MeshVersion> certified_solid_;
};

}
#endif
