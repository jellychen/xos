/**
 * @file instance.h
 * @brief Vertex input shared by CPU geometry and GPU upload paths.
 */

#ifndef XOS_PICASSO_XPU_GEOMETRY_INSTANCE_H
#define XOS_PICASSO_XPU_GEOMETRY_INSTANCE_H

#include <cstdint>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Four corners in triangle strip order. Duplicate the last corner for a triangle.
 */
struct Instance {
    /**
     * @brief Horizontal clip coordinates for all four vertices.
     */
    float x_[4];

    /**
     * @brief Vertical clip coordinates with positive y pointing up.
     */
    float y_[4];

    /**
     * @brief Premultiplied ARGB in target channel space.
     */
    std::uint32_t color_;

    /**
     * @brief One normalized coverage byte per corner, low byte first.
     */
    std::uint32_t coverage_ = 0xffffffffu;
};

static_assert(sizeof(Instance) == 40);

}

#endif
