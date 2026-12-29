/**
 * @file skia.h
 * @brief Adapt UI resources to Skia's encoded data and nested resource APIs.
 */

#ifndef XOS_UI_ASSETS_SKIA_H
#define XOS_UI_ASSETS_SKIA_H

#include "include/core/SkData.h"
#include "modules/skresources/include/SkResources.h"

#include <string_view>

namespace XOS::UI::Assets {

/**
 * @brief Load encoded bytes for deferred decoding, independent of the mount lifetime.
 * @param path UTF-8 file name or asset URL borrowed for this call.
 * @return Reference-counted data, or null if the file cannot be loaded.
 */
[[nodiscard]] sk_sp<SkData> LoadData(std::string_view path);

/**
 * @brief Create a provider for nested SVG and Lottie resources.
 * @param directory Base path of the document, or empty for an unresolved relative reference.
 * @return A reference-counted provider that owns a copy of the base path.
 */
[[nodiscard]] sk_sp<skresources::ResourceProvider> Resources(std::string_view directory);

}  // namespace XOS::UI::Assets

#endif  // XOS_UI_ASSETS_SKIA_H
