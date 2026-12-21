/**
 * @file face.h
 * @brief Stores a face loop range and the inline support of a planar face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_FACE_H
#define TS_SOLID_TOPO_FACE_H

#include "solid/surface/plane.h"

#include <cstdint>

namespace XOS::TS::Solid {

/**
 * @brief An outward face trimmed by one exterior and optional inner loops.
 */
struct Face {
    /**
     * @brief Oriented plane. Tensor faces store their native support in Boundary::geometry_.
     */
    PlaneForm plane_;

    /**
     * @brief First loop index and number of consecutive loops, including holes.
     */
    std::uint32_t first_, size_;
};

}

#endif
