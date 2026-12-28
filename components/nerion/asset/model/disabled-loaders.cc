/**
 * @file disabled-loaders.cc
 * @brief Keeps the public loader entry points usable in builds that omit their decoders.
 */

#include "../fbx/fbx-loader.h"
#include "../gaussian/gaussian-splat-loader.h"
#include "../gltf/gltf-loader.h"
#include "../obj/obj-loader.h"
#include "../surface/surface-loader.h"

#include <stdexcept>

namespace XOS::Nerion {

#if defined(NXR_DISABLE_CAD)
ModelAsset SurfaceLoader::Load(const std::filesystem::path&, double) const {
    throw std::runtime_error("CAD support is disabled in this Nerion build");
}
std::shared_ptr<const TS::Solid::Geometry> SurfaceLoader::Decode(std::string_view) {
    return {};
}
bool SurfaceLoader::HasPatches(const std::filesystem::path&) {
    return false;
}
#endif

#if defined(NXR_DISABLE_FBX)
/**
 * @brief Report that this build excludes the FBX importer.
 * @param path Source FBX file.
 * @param range Requested animation interval.
 * @throws std::runtime_error Always, because FBX support is disabled.
 */
ModelAsset FBXLoader::Load([[maybe_unused]] const std::filesystem::path& path,
                           [[maybe_unused]] ClipRange range) const {
    throw std::runtime_error("FBX loading is disabled in this Nerion build");
}
#endif

#if defined(NXR_DISABLE_OBJ)
/**
 * @brief Report that this build excludes the OBJ importer.
 * @param path Source OBJ file.
 * @throws std::runtime_error Always, because OBJ support is disabled.
 */
std::shared_ptr<Group> OBJLoader::Load([[maybe_unused]] const std::filesystem::path& path) const {
    throw std::runtime_error("OBJ loading is disabled in this Nerion build");
}
#endif

#if defined(NXR_DISABLE_GAUSSIAN)
/**
 * @brief Report that this build excludes Gaussian file formats.
 * @param path Source PLY, SPLAT or 3DGS file.
 * @param colorSpace Authored color space.
 * @throws std::runtime_error Always, because Gaussian file loading is disabled.
 */
std::shared_ptr<GaussianSplats> GaussianSplatLoader::Load(
    [[maybe_unused]] const std::filesystem::path& path,
    [[maybe_unused]] TextureColorSpace colorSpace) const {
    throw std::runtime_error("Gaussian file loading is disabled in this Nerion build");
}
#endif

#if defined(NXR_DISABLE_GLTF) && defined(NXR_DISABLE_GLB)
/**
 * @brief Report that this build excludes both glTF containers.
 * @param path Source glTF or GLB file.
 * @throws std::runtime_error Always, because glTF and GLB support are disabled.
 */
GltfAsset GLTFLoader::Load(const std::filesystem::path& path) const {
    return Load(path, TextureTransformConvention::KHRONOS);
}

/**
 * @brief Report that this build excludes both glTF containers.
 * @param path Source glTF or GLB file.
 * @param convention Requested texture-transform convention.
 * @throws std::runtime_error Always, because glTF and GLB support are disabled.
 */
GltfAsset GLTFLoader::Load([[maybe_unused]] const std::filesystem::path& path,
                           [[maybe_unused]] TextureTransformConvention convention) const {
    throw std::runtime_error("glTF and GLB loading are disabled in this Nerion build");
}
#endif

}  // namespace XOS::Nerion
