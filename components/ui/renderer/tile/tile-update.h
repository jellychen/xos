/**
 * @file tile-update.h
 * @brief Record a visible tile and the physical damage slices to replay.
 */

#ifndef XOS_UI_RENDERER_TILE_TILE_UPDATE_H
#define XOS_UI_RENDERER_TILE_TILE_UPDATE_H

#include <cstddef>

namespace XOS::UI::Detail {

/**
 * @brief One visible tile requiring new pixels before composition.
 */
struct TileUpdate {
    /**
     * @brief Row-major index into the physical grid.
     */
    int index_;

    /**
     * @brief First partial update rectangle in the frame's physical damage list.
     */
    std::size_t patch_begin_;

    /**
     * @brief Number of rectangles to clear and replay within this resident tile.
     */
    std::size_t patch_count_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_TILE_TILE_UPDATE_H
