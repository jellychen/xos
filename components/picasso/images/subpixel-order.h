/**
 * @file subpixel-order.h
 * @brief Physical display subpixel order for surface metadata.
 */

#ifndef XOS_PICASSO_IMAGES_SUBPIXEL_ORDER_H
#define XOS_PICASSO_IMAGES_SUBPIXEL_ORDER_H

namespace XOS::Picasso {

/**
 * @brief Describes display subpixel order reported by a host or supplied by a caller.
 * @details This is metadata independent of the packed pixel format and coverage mode.
 */
enum class SubpixelOrder {
    /**
     * @brief The physical layout was not reported.
     */
    UNKNOWN,

    /**
     * @brief The display has no usable color subpixel layout.
     */
    NONE,

    /**
     * @brief red, green, blue are arranged horizontally.
     */
    HORIZONTAL_RGB,

    /**
     * @brief Blue, green, red are arranged horizontally.
     */
    HORIZONTAL_BGR,

    /**
     * @brief Red, green, blue are arranged vertically.
     */
    VERTICAL_RGB,

    /**
     * @brief Blue, green, red are arranged vertically.
     */
    VERTICAL_BGR,
};

}

#endif
