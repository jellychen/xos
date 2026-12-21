/**
 * @file material-library.h
 * @brief FBX material and texture conversion for one imported file.
 */

#ifndef NXR_RENDER_ASSET_FBX_MATERIAL_LIBRARY_H
#define NXR_RENDER_ASSET_FBX_MATERIAL_LIBRARY_H

#include "graph.h"
#include "../../scene/material/surface.h"

#include <filesystem>
#include <map>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Resolve materials lazily and share image storage across models in the file.
 */
class MaterialLibrary final {
public:

    /**
     * @brief Borrow the import graph and the containing directory while converting materials.
     */
    MaterialLibrary(const Graph& graph, const std::filesystem::path& directory)
        : graph_(graph), directory_(directory) {
    }

    /**
     * @brief Load a material by connection ID, or provide a neutral fallback.
     */
    [[nodiscard]] const MeshMaterial& Get(std::int64_t material);

private:

    /**
     * @brief Decode a texture with the sampling and color encoding of its FBX slot.
     */
    [[nodiscard]] std::shared_ptr<const Texture> ReadTexture(
        std::int64_t      id,
        TextureColorSpace color);

    /**
     * @brief Import-scoped scene relationships.
     */
    const Graph& graph_;

    /**
     * @brief Relative origin of referenced texture paths.
     */
    const std::filesystem::path& directory_;

    /**
     * @brief Converted materials by FBX object ID.
     */
    std::map<std::int64_t, MeshMaterial> materials_;

    /**
     * @brief Textures shared by object ID and intended color encoding.
     */
    std::map<std::pair<std::int64_t, TextureColorSpace>, std::shared_ptr<const Texture>> textures_;
};

}  // namespace XOS::Nerion::Detail::fbx
#endif
