/**
 * @file ibl.h
 * @brief Resolve bundled environment thumbnails and their matching HDR sources.
 */
#ifndef APP_SR3D_COMPONENTS_RES_IBL_H
#define APP_SR3D_COMPONENTS_RES_IBL_H

#include "app/sr3d/model/panorama.h"
#include "include/core/SkImage.h"
#include <array>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief The first environment is the default for new documents only.
 */
inline constexpr std::array<std::string_view, 5> kIblNames{
    "kiara-afternoon.hdr",
    "ferndale-studio.hdr",
    "bamboo.hdr",
    "venetian.hdr",
    "golden-hills.hdr"};

/**
 * @brief Fetch a shared immutable prefilter, computing it once per bundled source.
 * @param index Position in the packaged catalog.
 * @return Ready-to-use illumination. No state is shared between document controls.
 * @throws std::exception When the bundled source is invalid or missing.
 */
[[nodiscard]] std::shared_ptr<const Panorama> BuiltinPanorama(int index);

/**
 * @brief Read the matching miniature without baking additional lighting maps.
 * @param index Position in the packaged catalog.
 * @return Cached image, or null if the preview asset is unavailable.
 */
[[nodiscard]] sk_sp<SkImage> IblThumbnail(int index);

/**
 * @brief Distinguish bundled panoramas from user files having the same basename.
 * @param source The current document image, which may be empty.
 * @return The active shortcut index or -1 for a local or missing map.
 */
[[nodiscard]] int IblIndex(const std::shared_ptr<const Panorama>& source);

}
#endif
