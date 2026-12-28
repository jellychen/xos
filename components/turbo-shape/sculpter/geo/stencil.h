/**
 * @file stencil.h
 * @brief Repeated ordered triangle fans in a contiguous range of vertex slots.
 */

#ifndef TS_SCULPTER_GEO_STENCIL_H
#define TS_SCULPTER_GEO_STENCIL_H

#include "surface/vertex.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief One verified six-triangle fan translated across a run of vertex IDs.
 * @details Only indices and winding are shared. Every sample reads its own positions.
 */
struct Stencil {
    /**
     * @brief Number of slots sharing one entry and the size of a closed regular fan.
     */
    static constexpr std::size_t kRun   = 64;
    static constexpr std::size_t kSides = 6;

    /**
     * @brief Neighbors of the first vertex and the original polygon start per wedge.
     * @details An invalid first neighbor means the run needs general traversal.
     */
    std::array<Surface::Vertex, kSides> neighbors_{};
    std::uint16_t                       starts_ = 0;
};

}

#endif
