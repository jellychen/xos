/**
 * @file loader.cc
 * @brief Selects a local model decoder without exposing format-specific state.
 */

#include "loader.h"
#include "../surface/surface-loader.h"
#include "../fbx/fbx-loader.h"
#include "../gaussian/gaussian-splat-loader.h"
#include "../gltf/gltf-loader.h"
#include "../obj/obj-loader.h"
#include "../../scene/group.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Dispatch to a mesh or Gaussian importer by file extension.
 * @param path Filesystem path to the local asset or output file.
 * @return Imported model asset with its scene, materials and any supported animations.
 */
ModelAsset ModelLoader::Load(const std::filesystem::path& path) const {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
#ifndef NXR_DISABLE_CAD
    if (extension == ".step" || extension == ".stp" || extension == ".iges" ||
        extension == ".igs" || extension == ".dxf" ||
        (extension == ".obj" && SurfaceLoader::HasPatches(path))) {
        return SurfaceLoader{}.Load(path);
    }
#endif
    if (extension == ".fbx") {
        return FBXLoader{}.Load(path);
    }
    if (extension == ".gltf" || extension == ".glb") {
        return GLTFLoader{}.Load(path);
    }
    if (extension == ".obj") {
        return {OBJLoader{}.Load(path), {}};
    }
    if (extension == ".ply" || extension == ".splat" || extension == ".3dgs") {
        auto root = std::make_shared<Group>();
        root->Add(GaussianSplatLoader{}.Load(path));
        return {std::move(root), {}};
    }
    throw std::invalid_argument("Unsupported model format: " + path.extension().string());
}

}  // namespace XOS::Nerion
