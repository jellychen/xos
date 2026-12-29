/**
 * @file tile-cache.h
 * @brief Caches view drawing in bounded raster tiles.
 */

#ifndef NXR_UI_RENDERER_TILE_TILE_CACHE_H
#define NXR_UI_RENDERER_TILE_TILE_CACHE_H

#include "tile-damage.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPicture.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <bitset>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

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

    /**
     * @brief Nominal RGBA backing bytes, excluding driver padding and external snapshots.
     * @return The current backing bytes.
     */
    [[nodiscard]] std::size_t GetBackingBytes() const noexcept;

    /**
     * @brief Drop cached content without invalidating the displayed pixels or disabling future
     * caching.
     * @return Byte count removed from the resident cache.
     */
    std::size_t ReleaseBacking() noexcept {
        if (drawing_) {
            release_pending_ = true;
            return 0;
        }
        const auto bytes = GetBackingBytes();
        DiscardGrid();
        return bytes;
    }

private:

    /**
     * @brief Holds a writable backing and pending physical damage for one grid cell.
     */
    struct Tile {
        /**
         * @brief Retained drawing surface used for later partial updates.
         */
        sk_sp<SkSurface> surface_;

        /**
         * @brief Damage to the current snapshot, retained while the tile is offscreen.
         */
        TileDamage damage_;

        /**
         * @brief Frame in which this tile last intersected the viewport.
         */
        std::uint64_t last_visible_ = 0;
    };

    /**
     * @brief Maximum number of images retained in one physical tile grid.
     */
    static constexpr int max_tiles_ = 256;

    /**
     * @brief Frame counter used for tile residency decisions.
     */
    std::uint64_t frame_ = 0;

    /**
     * @brief Make space for newly visible cells without discarding the current viewport.
     * @param visible Whether the target should be displayed.
     * @param columns Column definitions in display order.
     */
    void RecycleOffscreen(int visible, int columns);

    /**
     * @brief Transfer compatible resident images to the new visible tile range.
     * @param range Range.
     * @param size Requested dimensions.
     * @param edge Edge.
     * @param columns Column definitions in display order.
     * @param count Number of entries in the range.
     */
    void
    ReuseVisibleBackings(SkIRect range, SkISize size, int edge, int columns, std::size_t count);

    /**
     * @brief Release the tile grid while retaining reusable rendering resources.
     */
    void DiscardGrid() noexcept;

    /**
     * @brief Discard snapshots and mark every grid cell for a full repaint.
     * @param releaseSurfaces True when the old backing no longer matches or is no longer wanted.
     */
    void ResetSnapshots(bool releaseSurfaces) noexcept;

    /**
     * @brief Composite prepared snapshots in their original paint order.
     * @param canvas Destination with the grid clip and transform already installed.
     * @param range Visible half-open rectangle in tile coordinates.
     * @param columns Total grid columns.
     */
    void Composite(SkCanvas& canvas, const SkIRect& range, int columns);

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
     * @brief Set for cells missing a snapshot or awaiting repaint, including offscreen cells.
     */
    std::bitset<max_tiles_> pending_;

    /**
     * @brief Snapshot owner and precomputed source and destination rectangles per grid cell.
     */
    std::vector<SkCanvas::ImageSetEntry> images_;

    /**
     * @brief Logical regions passed to one paint callback, with capacity retained across frames.
     */
    std::vector<SkRect> recording_regions_;

    /**
     * @brief Device-space patches captured before application paint can queue more damage.
     */
    std::vector<SkIRect> frame_patches_;

    /**
     * @brief Reusable batch for a GPU viewport spanning noncontiguous rows of the grid.
     */
    std::vector<SkCanvas::ImageSetEntry> gpu_batch_;

    /**
     * @brief Protects an active update if a paint callback draws the same cache again.
     */
    bool drawing_ = false;

    /**
     * @brief Whether backing storage must be retired after outstanding use.
     */
    bool release_pending_ = false;

    /**
     * @brief Changed content most recently drawn directly while its stability is unknown.
     */
    std::optional<std::uint64_t> deferred_revision_;

    /**
     * @brief True after a subsequent paint matches the prepared content revision.
     */
    bool reused_recording_ = false;

    /**
     * @brief Content version represented by the rasterized pixels.
     */
    bool raster_revision_ = false;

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
