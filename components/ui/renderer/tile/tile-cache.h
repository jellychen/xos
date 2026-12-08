/**
 * @file tile-cache.h
 * @brief Caches view drawing in bounded raster tiles.
 */

#ifndef NXR_UI_RENDERER_TILE_TILE_CACHE_H
#define NXR_UI_RENDERER_TILE_TILE_CACHE_H

#include "tile-damage.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPicture.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

class SkCanvas;

namespace XOS::UI::Detail {

/**
 * @brief Caches visible physical tiles with optional reuse of a full command recording.
 */
class TileCache final {
public:

    /**
     * @brief Retain the tiles outside a known change in clipped content.
     * @param damage Conservative changed rectangle in view-local logical pixels.
     * @param revision Content revision after applying the change.
     */
    void InvalidateRegion(const SkRect& damage, std::uint64_t revision) noexcept;

    /**
     * @brief Composite cached tiles onto the view-local, scale-translated canvas.
     * @param canvas Destination in view-local coordinates.
     * @param bounds Clipped view-local drawing bounds.
     * @param revision Content revision for invalidating obsolete raster data.
     * @param paint Callback drawing the view, with optional regions for a localized repaint.
     * @return True when the cached rendering was used.
     */
    bool Draw(
        SkCanvas&                                                      canvas,
        const SkRect&                                                  bounds,
        std::uint64_t                                                  revision,
        const std::function<void(SkCanvas&, std::span<const SkRect>)>& paint);

    /**
     * @brief Count GPU-backed snapshots currently held by this cache.
     * @return Number of resident tile textures.
     */
    [[nodiscard]] std::size_t GetResidentTextureCount() const noexcept;

private:

    /**
     * @brief Holds a writable backing and its current immutable image for composition.
     */
    struct Tile {
        /**
         * @brief Retained drawing surface used for later partial updates.
         */
        sk_sp<SkSurface> surface_;

        /**
         * @brief Current snapshot, released before the next write to this tile.
         */
        sk_sp<SkImage> image_;
    };

    /**
     * @brief Maximum number of images retained in one physical tile grid.
     */
    static constexpr int max_tiles_ = 256;

    /**
     * @brief Physical size of the cached drawing at the current scale.
     */
    SkISize size_ = SkISize::Make(0, 0);

    /**
     * @brief Width and height of one tile in physical pixels.
     */
    int edge_ = 0;

    /**
     * @brief Horizontal physical pixels per logical pixel.
     */
    float scale_x_ = 0;

    /**
     * @brief Vertical physical pixels per logical pixel.
     */
    float scale_y_ = 0;

    /**
     * @brief Subpixel X position of the local left edge inside the first physical pixel.
     */
    float phase_x_ = 0;

    /**
     * @brief Subpixel Y position of the local top edge inside the first physical pixel.
     */
    float phase_y_ = 0;

    /**
     * @brief Logical bounds used when recording the current drawing.
     */
    SkRect bounds_ = SkRect::MakeEmpty();

    /**
     * @brief Content revision used by the current drawing.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Most recent revision covered by consecutive localized invalidations.
     */
    std::optional<std::uint64_t> damage_revision_;

    /**
     * @brief Pending physical damage for each tile until it is visible or the grid is rebuilt.
     */
    std::vector<TileDamage> dirty_tiles_;

    /**
     * @brief Changed content most recently drawn directly while its stability is unknown.
     */
    std::optional<std::uint64_t> deferred_revision_;

    /**
     * @brief True after a subsequent paint matches the prepared content revision.
     */
    bool reused_recording_ = false;

    /**
     * @brief Destination color space for the cached raster.
     */
    sk_sp<SkColorSpace> color_space_;

    /**
     * @brief Pixel format of the retained tile surfaces.
     */
    SkColorType color_type_ = kUnknown_SkColorType;

    /**
     * @brief Drawing device for the cached tile images, invalid for CPU targets.
     */
    GrDirectContext::DirectContextID device_;

    /**
     * @brief Whole-scene commands retained when the viewport covers much of the grid.
     */
    sk_sp<SkPicture> picture_;

    /**
     * @brief Row-major tile storage populated only when visible.
     */
    std::vector<Tile> tiles_;
};

}

#endif
