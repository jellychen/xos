/**
 * @file solid-tile-cache.h
 * @brief Bounded bitmap reuse for repeated small solid path draws.
 */

#ifndef XOS_PICASSO_CORE_SOLID_TILE_CACHE_H
#define XOS_PICASSO_CORE_SOLID_TILE_CACHE_H

#include "solid-tile-row.h"
#include "../geometry/rasterize.h"
#include "../images/image.h"

#include <array>
#include <memory>

namespace XOS::Picasso::Detail {

/**
 * @brief Composites cached small path tiles without recomputing their coverage or color.
 */
class SolidTileCache {
public:

    /**
     * @brief Blits an existing tile or rasterizes a small path into a reusable tile.
     * @param target CPU destination image.
     * @param clip Visible integer pixel bounds.
     * @param path Source path before placement.
     * @param retained Optional immutable path ownership used for safe identity matching.
     * @param xOffset Integer horizontal placement.
     * @param yOffset Integer vertical placement.
     * @param color Premultiplied solid color for source-over.
     * @param rule Interior convention.
     * @param antialias Coverage sampling mode.
     * @param tolerance Cubic approximation error.
     * @param opacity Paint coverage multiplier.
     * @return Whether the requested draw was handled.
     */
    [[nodiscard]] bool Draw(
        Image&                             target,
        RasterBounds                       clip,
        const Path&                        path,
        const std::shared_ptr<const Path>& retained,
        int                                xOffset,
        int                                yOffset,
        std::uint32_t                      color,
        FillRule                           rule,
        Antialias                          antialias,
        double                             tolerance,
        unsigned                           opacity);

private:

    /**
     * @brief Owns a small bitmap and its complete geometry and paint key.
     */
    struct Entry {
        /**
         * @brief Command snapshot for paths owned by the caller.
         */
        std::vector<PathCommand> commands_;

        /**
         * @brief Immutable cached stroke geometry retained when supplied by the canvas.
         */
        std::shared_ptr<const Path> retained_;

        /**
         * @brief Raster bounds of the tile before placement.
         */
        RasterBounds bounds_;

        /**
         * @brief Bounds of nontransparent pixels in original path coordinates.
         */
        RasterBounds content_;

        /**
         * @brief Sparse intervals for rows whose transparent gap makes skipping pixels worthwhile.
         */
        std::vector<SolidTileRow> rows_;

        /**
         * @brief Fully opaque binary runs in path coordinates, used only for unclipped placements.
         */
        std::vector<RasterBounds> opaque_;

        /**
         * @brief Color produced at every covered sample, with coverage baked into alpha.
         */
        std::unique_ptr<Image> image_;

        /**
         * @brief Source color before applying coverage.
         */
        std::uint32_t color_ = 0;

        /**
         * @brief Interior convention of the cached path.
         */
        FillRule rule_ = FillRule::WINDING;

        /**
         * @brief Coverage sampling mode of the cached path.
         */
        Antialias antialias_ = Antialias::GRAY;

        /**
         * @brief Whether this binary mask can move without changing any quantized edge.
         */
        bool translatable_ = false;

        /**
         * @brief Curve approximation error used to generate coverage.
         */
        double tolerance_ = 0;

        /**
         * @brief Paint opacity used when constructing the tile.
         */
        unsigned opacity_ = 0;
    };

    /**
     * @brief Two reusable tiles for alternating small draws.
     */
    std::array<Entry, 2> entries_;

    /**
     * @brief Index of the most recently reused tile.
     */
    std::size_t recent_ = 0;
};

}

#endif
