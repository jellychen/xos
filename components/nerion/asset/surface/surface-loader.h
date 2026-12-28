/** @file surface-loader.h
 * @brief Import exact CAD models as reusable Nerion assets.
 */
#ifndef NXR_ASSET_SURFACE_LOADER_H
#define NXR_ASSET_SURFACE_LOADER_H
#include "../model/asset.h"
#include <filesystem>

namespace XOS::Nerion {
class SurfaceLoader final {
public:

    /** @brief Preserve part coordinates and assembly placements. Tolerance is in source units. */
    [[nodiscard]] ModelAsset Load(const std::filesystem::path& path, double tolerance = .02) const;
    /** @brief Decode without tessellating. Used by editors that manage their own display plans. */
    [[nodiscard]] static std::shared_ptr<const TS::Solid::Geometry> Decode(std::string_view bytes);
    /** @brief Distinguish Wavefront free-form surface statements from polygonal OBJ files. */
    [[nodiscard]] static bool HasPatches(const std::filesystem::path& path);
};
}
#endif
