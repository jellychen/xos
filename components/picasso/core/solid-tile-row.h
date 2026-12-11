/**
 * @file solid-tile-row.h
 * @brief Horizontal coverage intervals of a cached solid tile.
 */

#ifndef XOS_PICASSO_CORE_SOLID_TILE_ROW_H
#define XOS_PICASSO_CORE_SOLID_TILE_ROW_H

namespace XOS::Picasso::Detail {

/**
 * @brief Stores two pixel intervals separated by a transparent gap, in tile coordinates.
 */
struct SolidTileRow {
    /**
     * @brief First column of the first interval.
     */
    int left_;

    /**
     * @brief Exclusive end of the first interval.
     */
    int gap_left_;

    /**
     * @brief First column of the second interval.
     */
    int gap_right_;

    /**
     * @brief Exclusive end of the second interval.
     */
    int right_;
};

}

#endif
