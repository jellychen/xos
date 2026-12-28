/**
 * @file loader.h
 * @brief Common entry point for loading supported 3D asset formats.
 */

#ifndef NXR_ASSET_MODEL_LOADER_H
#define NXR_ASSET_MODEL_LOADER_H

#include "asset.h"

#include <filesystem>

namespace XOS::Nerion {

/**
 * @brief Use ModelLoader{}.Load(path) to import a local asset into a Scene.
 */
class ModelLoader final {
public:

    /**
     * @brief Dispatch to STEP/STP, IGES/IGS, DXF curves, FBX, glTF/GLB, Wavefront OBJ or Gaussian Splatting by file extension.
     */
    [[nodiscard]] ModelAsset Load(const std::filesystem::path& path) const;
};

}  // namespace XOS::Nerion
#endif
