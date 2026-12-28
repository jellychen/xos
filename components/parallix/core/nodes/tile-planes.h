/**
 * @file tile-planes.h
 * @brief Describe the component planes of a vector or matrix tile.
 */

#ifndef PARALLIX_CORE_NODES_TILE_PLANES_H
#define PARALLIX_CORE_NODES_TILE_PLANES_H

#include "../ir/value.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Retain a recording-local shared tile for each row-major element component.
 */
struct TilePlanes {
    /**
     * @brief Vector length or matrix height.
     */
    std::size_t rows_;

    /**
     * @brief Matrix width, or zero for a vector.
     */
    std::size_t columns_;

    /**
     * @brief Component aliases with identical logical dimensions and precision.
     */
    std::vector<Value> tiles_;
};

/**
 * @brief Keep component handles stable as new views enter the recording.
 */
using PlaneRef = std::shared_ptr<const TilePlanes>;

/**
 * @brief Identify a tile with vector or matrix elements.
 * @param tile Candidate graph value.
 * @return Immutable recording metadata or null for scalar elements and other values.
 * @throws std::logic_error For inaccessible component handles.
 */
[[nodiscard]] PlaneRef PlanesOf(Value tile);

}  // namespace XOS::Parallix::Detail

#endif
