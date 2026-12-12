/**
 * @file placement.h
 * @brief Compact per-draw parameters for repeated meshes.
 */

#ifndef XOS_PICASSO_XPU_GEOMETRY_PLACEMENT_H
#define XOS_PICASSO_XPU_GEOMETRY_PLACEMENT_H

#include <cstdint>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Place a previously tessellated path with a fresh premultiplied source.
 */
struct Placement {
    /**
     * @brief Clip-space delta from the original path instance.
     */
    float x_, y_;

    /**
     * @brief Premultiplied ARGB after global opacity.
     */
    std::uint32_t color_;
};

static_assert(sizeof(Placement) == 12);

}

#endif
