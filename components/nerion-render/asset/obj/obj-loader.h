/**
 * @file obj-loader.h
 * @brief Wavefront OBJ mesh, line and point loader for NXR scene trees.
 */

#ifndef NXR_RENDER_ASSET_OBJ_OBJ_LOADER_H
#define NXR_RENDER_ASSET_OBJ_OBJ_LOADER_H

#include "../../scene/group.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Load a Wavefront OBJ scene and its referenced materials.
 */
class OBJLoader final {
public:

    /**
     * @brief Decode a local OBJ into named groups of meshes, line segments and point clouds.
     * @param path Path to a local Wavefront OBJ. Resolve referenced MTL files relative to this
     * file.
     * @return Scene group ready to pass to Scene::Add().
     */
    [[nodiscard]] std::shared_ptr<Group> Load(const std::filesystem::path& path) const;
};

}  // namespace XOS::Nerion
#endif
