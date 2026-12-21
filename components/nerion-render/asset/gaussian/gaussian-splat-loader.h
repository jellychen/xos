/**
 * @file gaussian-splat-loader.h
 * @brief Load a trained Gaussian cloud as an ordinary Nerion renderable.
 */

#ifndef NXR_RENDER_ASSET_GAUSSIAN_GAUSSIAN_SPLAT_LOADER_H
#define NXR_RENDER_ASSET_GAUSSIAN_GAUSSIAN_SPLAT_LOADER_H

#include "../../renderable/gaussian-splats.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Read Graphdeco-style Gaussian PLY or packed 32-byte .splat files.
 */
class GaussianSplatLoader final {
public:

    /**
     * @brief Read and validate a local cloud, ready for Scene::Add.
     * @param path Local Gaussian PLY or .splat file.
     * @param colorSpace Authored RGB encoding. Common photo-derived exports use sRGB.
     * @return A new scene node with immutable Gaussian data.
     * @throws std::invalid_argument On unsupported or malformed Gaussian data.
     * @throws std::runtime_error If the file cannot be read.
     */
    [[nodiscard]] std::shared_ptr<GaussianSplats> Load(
        const std::filesystem::path& path,
        TextureColorSpace            colorSpace = TextureColorSpace::SRGB) const;
};

}  // namespace XOS::Nerion
#endif
