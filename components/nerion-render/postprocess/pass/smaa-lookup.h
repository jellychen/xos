/**
 * @file smaa-lookup.h
 * @brief Lazily expose the immutable SMAA area and search data to native texture caches.
 */

#ifndef NXR_RENDER_POSTPROCESS_SMAA_LOOKUP_H
#define NXR_RENDER_POSTPROCESS_SMAA_LOOKUP_H

#include <memory>

namespace XOS::Nerion {
class Texture;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow the shared linear atlas with the area band above the search rows.
 * @return Stable texture owner cached for the lifetime of the renderer runtime.
 */
[[nodiscard]] const std::shared_ptr<const Texture>& SmaaLookupTexture();

}  // namespace XOS::Nerion::Detail
#endif
