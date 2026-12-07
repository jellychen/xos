/**
 * @file gltf-loader.h
 * @brief Native glTF 2.0 and GLB loader for NXR scenes.
 */

#ifndef NXR_ASSET_GLTF_GLTF_LOADER_H
#define NXR_ASSET_GLTF_GLTF_LOADER_H

#include "gltf-asset.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Decode local assets on a caller-owned thread. GPU uploads occur on first render.
 */
class GLTFLoader final {
public:

    /**
     * @brief Select how an imported KHR_texture_transform rotation is interpreted.
     */
    enum class TextureTransformConvention {
        /**
         * @brief Apply the Khronos rotation matrix in top-down glTF coordinates.
         */
        KHRONOS,
        /**
         * @brief Match the sign used by the pinned Three.js r187 GLTFLoader.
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
     * @brief Load an asset with a selected texture rotation convention for reference matching.
     * @param path Local .gltf or .glb asset path.
     * @param convention Rotation convention applied to every imported texture binding.
     * @return Scene and its associated clips.
     */
    [[nodiscard]] GltfAsset Load(
        const std::filesystem::path& path,
        TextureTransformConvention   convention) const;
};

}  // namespace XOS::Nerion
#endif
