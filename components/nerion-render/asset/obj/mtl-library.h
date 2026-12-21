/**
 * @file mtl-library.h
 * @brief Owns OBJ material definitions and their shared texture sources during import.
 */

#ifndef NXR_RENDER_ASSET_OBJ_MTL_LIBRARY_H
#define NXR_RENDER_ASSET_OBJ_MTL_LIBRARY_H

#include "../../scene/material/phong.h"

#include <filesystem>
#include <istream>
#include <map>
#include <string>
#include <string_view>
#include <tuple>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve named MTL materials with one texture cache per OBJ import.
 */
class MtlLibrary final {
public:

    /**
     * @brief Load declarations from one material library without touching the GPU.
     * @param path Local MTL path. Texture references are relative to its directory.
     */
    void Load(const std::filesystem::path& path);

    /**
     * @brief Look up a declared material before choosing a primitive's shading defaults.
     * @param name Name from the active usemtl record.
     * @return Borrowed parameters, or nullptr when the name has no definition.
     */
    [[nodiscard]] const MeshPhongMaterial* Find(std::string_view name) const noexcept;

private:

    /**
     * @brief Load a supported texture slot and apply its sampling and UV options.
     * @param directory Directory of the MTL file.
     * @param keyword Lowercase map record type.
     * @param statement Remaining unparsed options and filename.
     * @param material Current Phong material.
     */
    void ReadMap(
        const std::filesystem::path& directory,
        std::string_view             keyword,
        std::istream&                statement,
        MeshPhongMaterial&           material);

    /**
     * @brief Material definitions shared by every mesh in the OBJ.
     */
    std::map<std::string, MeshPhongMaterial, std::less<>> materials_;

    /** @brief A texture source key excludes per-map UV settings so transformed views share pixels.
     */
    using TextureKey = std::tuple<std::filesystem::path, TextureColorSpace, TextureSampling>;

    /** @brief Immutable image and sampler bindings retained by the materials that reference them.
     */
    std::map<TextureKey, std::shared_ptr<const Texture>> textures_;
};

}  // namespace XOS::Nerion::Detail
#endif
