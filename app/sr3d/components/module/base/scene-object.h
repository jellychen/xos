/**
 * @file scene-object.h
 * @brief Scene row retained across removal, restoration and reindexing.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_SCENE_OBJECT_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_SCENE_OBJECT_H

#include "app/sr3d/model/motion.h"
#include "app/sr3d/model/surface-shading.h"
#include "app/sr3d/model/primitive.h"
#include "app/sr3d/model/finish.h"
#include <cstdint>
#include <optional>
#include <memory>
#include <string>

namespace XOS::Nerion {
class Texture;
}

namespace XOS::Sr3d::Detail {
struct MeshVersion;

/**
 * @brief Scene row retained across removal, restoration and reindexing.
 */
struct SceneObject {
    int kind_ = -1;
    /**
     * @brief Imported file label or the localized primitive catalog index.
     */
    std::string name_;
    /**
     * @brief The generator persists until explicit conversion to a mesh.
     */
    std::optional<Primitive> generator_;
    std::size_t              vertices_{};
    std::size_t              triangles_{};

    bool hidden_ = false;
    bool locked_ = false;
    /** @brief Authored polygons and their last complete display surface. */
    std::shared_ptr<const MeshVersion> version_;
    /** @brief Source byte count for document statistics across removal and undo. */
    std::uintmax_t bytes_ = 0;
    FinishBook finishes_;
    /** @brief A non-printing guide, retained without copying its pixel storage. */
    std::shared_ptr<const Nerion::Texture> reference_;
    /** @brief Percentage applied to the guide, independent of its source alpha. */
    int reference_opacity_ = 100;
    Motion motion_;
    /** @brief Authored shading does not participate in topology, repair or mesh export. */
    SurfaceShading shading_;

    /**
     * @brief Compare inspector policy without touching any GPU resources.
     */
    bool operator==(const SceneObject&) const = default;
};

}
#endif
