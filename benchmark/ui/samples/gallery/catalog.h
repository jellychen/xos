/**
 * @file catalog.h
 * @brief Describes the gallery's XML specimens.
 */

#ifndef NXR_BENCHMARK_UI_GALLERY_CATALOG_H
#define NXR_BENCHMARK_UI_GALLERY_CATALOG_H

#include <span>
#include <string_view>

namespace XOS::UI::Sample {

/**
 * @brief Names one selectable preview and its supported component tags.
 */
struct GallerySpecimen {
    /**
     * @brief Preview and navigation title.
     */
    std::string_view title_;

    /**
     * @brief Short section or aliases included in the navigation filter.
     */
    std::string_view keywords_;

    /**
     * @brief Complete XML tree with a resizable sample ID.
     */
    std::string_view xml_;
};

/**
 * @brief View the gallery's built-in component fixtures in navigation order.
 * @return Borrowed view of static specimen definitions.
 */
[[nodiscard]] std::span<const GallerySpecimen> GetGalleryCatalog() noexcept;

}

#endif
