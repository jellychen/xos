/**
 * @file trace-tile-cursor.h
 * @brief Resumable position in a cooperative sampling pass.
 */

#ifndef NXR_RENDER_TRACER_TRACE_TILE_CURSOR_H
#define NXR_RENDER_TRACER_TRACE_TILE_CURSOR_H

#include "../core/pixel-size.h"

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Logical tile index and first unsampled pixel within that tile.
 */
struct TraceTileCursor {
    /**
     * @brief Zero-based tile number and row-major position inside the tile.
     */
    std::size_t tile_{}, offset_{};

    /**
     * @brief Exclusive end of the first tile row, row count and size of the dispatch region.
     */
    std::size_t group_end_{}, group_rows_{1};
    PixelSize   group_extent_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_TILE_CURSOR_H
