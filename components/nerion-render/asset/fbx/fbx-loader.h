/**
 * @file fbx-loader.h
 * @brief Entry point for importing FBX 7.x scene assets.
 */

#ifndef NXR_RENDER_ASSET_FBX_FBX_LOADER_H
#define NXR_RENDER_ASSET_FBX_FBX_LOADER_H

#include "../model/asset.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Import an FBX asset on a caller-owned thread, without a graphics device.
 */
class FBXLoader final {
public:

    /**
     * @brief Select how the source timeline maps to each mixer clip.
     */
    enum class ClipRange {
        /**
         * @brief Keep the source key range as in the default Three.js FBX loader.
         */
        KEYS,
        /**
         * @brief Sample the stack LocalStart and LocalStop range from time zero.
         */
        TAKE
    };

    /**
     * @brief Load a local binary or ASCII FBX and resolve its textures relative to the file.
     * @param path Source FBX path.
     * @param range Select source keys or the authored take window for animation clips.
     * @return Imported model and its playable clips.
     */
    [[nodiscard]] ModelAsset Load(
        const std::filesystem::path& path,
        ClipRange                    range = ClipRange::KEYS) const;
};

}  // namespace XOS::Nerion
#endif
