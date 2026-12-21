/**
 * @file material-data-cache.h
 * @brief Retains immutable packed extensions for the lifetime of their material textures.
 */

#ifndef NXR_RENDER_ADAPTER_MATERIAL_DATA_CACHE_H
#define NXR_RENDER_ADAPTER_MATERIAL_DATA_CACHE_H

#include "material-data-layout.h"

#include <algorithm>
#include <map>

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse combined images on one graphics device's submission thread.
 */
class MaterialDataCache final {
public:

    /**
     * @brief Select a hardware texture or build the combined image on its first use.
     * @param layout Binding plan calculated from the current material snapshot.
     * @return Empty when no additional maps are used, otherwise the immutable upload source.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Get(const MaterialDataLayout& layout);

    /**
     * @brief Release atlases whose original sources can no longer be used by a future draw.
     */
    void Collect();

private:

    /**
     * @brief Stable source ownership identity avoids false cache hits from reused addresses.
     */
    using Key = std::array<std::weak_ptr<const Texture>, MaterialDataLayout::COUNT>;

    /**
     * @brief Order keys by their source control blocks, including empty roles.
     */
    static constexpr auto less_ = [](const Key& a, const Key& b) {
        return std::lexicographical_compare(
            a.begin(), a.end(), b.begin(), b.end(), std::owner_less<>{});
    };

    /**
     * @brief One combined image for each live combination of distinct source textures.
     */
    std::map<Key, std::shared_ptr<const Texture>, decltype(less_)> atlases_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_MATERIAL_DATA_CACHE_H
