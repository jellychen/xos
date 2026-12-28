/**
 * @file vertex-source.h
 * @brief Defines one control point in a logical vertex interpolation.
 */

#ifndef TS_BASE_MATH_VERTEX_SOURCE_H
#define TS_BASE_MATH_VERTEX_SOURCE_H

#include <cstdint>

namespace XOS::TS::Base {

/**
 * @brief One source of a nonnegative vertex stencil.
 */
struct VertexSource {
    /**
     * @brief Logical vertex in the unedited control mesh.
     */
    uint32_t vertex_ = UINT32_MAX;

    /**
     * @brief Contribution to the new vertex.
     */
    double factor_ = 1;
};

}

#endif
