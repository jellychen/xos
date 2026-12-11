/**
 * @file antialias.h
 * @brief Coverage sampling modes for geometry, strokes, and clips.
 */

#ifndef XOS_PICASSO_GEOMETRY_ANTIALIAS_H
#define XOS_PICASSO_GEOMETRY_ANTIALIAS_H

namespace XOS::Picasso {

/**
 * @brief Selects how a shape covers each pixel of a raster target.
 */
enum class Antialias {
    /**
     * @brief Integrates shape area and quantizes coverage to eight bits.
     */
    GRAY,

    /**
     * @brief Uses full or zero coverage using fixed-point scan conversion with half-pixel edge
     * ties.
     */
    NONE,
};

}

#endif
