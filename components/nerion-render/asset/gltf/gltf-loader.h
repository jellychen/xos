/**
 * @file gltf-loader.h
 * @brief Native glTF 2.0 and GLB loader for NXR scenes.
 */

#ifndef NXR_RENDER_ASSET_GLTF_GLTF_LOADER_H
#define NXR_RENDER_ASSET_GLTF_GLTF_LOADER_H

#include "gltf-asset.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Decode local assets on a caller-owned thread. GPU uploads occur on first render.
 */
class GLTFLoader final {
public:

    /**
     * @brief Select the texture rotation and derivative tangent frame convention.
     */
    enum class TextureTransformConvention {
        /**
         * @brief Apply the Khronos rotation matrix in top-down glTF coordinates.
         */
        KHRONOS,
        /**
         * @brief Match r187 texture rotation and its second material assignment on GPU instances.
         */
        THREE_JS_R187,
    };

    /**
     * @brief Load the default scene and apply Khronos texture transforms.
     * @param path Local .gltf or .glb asset path.
     * @return Scene and its associated clips.
     */
    [[nodiscard]] GltfAsset Load(const std::filesystem::path& path) const;

    /**
     * @brief Load an asset with a selected texture convention for reference matching.
     * @param path Local .gltf or .glb asset path.
     * @param convention Texture rotation and tangent frame rules for this load only.
     * @return Scene and its associated clips.
     */
    [[nodiscard]] GltfAsset Load(
        const std::filesystem::path& path,
        TextureTransformConvention   convention) const;
};

}  // namespace XOS::Nerion
#endif
