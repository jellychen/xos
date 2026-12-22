/**
 * @file triangle.h
 * @brief Describes a search primitive without inserting diagonals into the source mesh.
 */

#ifndef TS_SOUP_DOCTOR_TRIANGLE_H
#define TS_SOUP_DOCTOR_TRIANGLE_H

#include <array>
#include <cstdint>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Triangle from a provisional decomposition with a real edge mask.
 */
struct Triangle {
    /**
     * @brief Working point indices in the projected winding order.
     */
    std::array<uint32_t, 3> vertices_;

    /**
     * @brief Original working polygon of this temporary triangle.
     */
    uint32_t owner_;

    /**
     * @brief Bit i marks the edge opposite corner i as a real polygon side.
     */
    unsigned edges_;
};

}

#endif
