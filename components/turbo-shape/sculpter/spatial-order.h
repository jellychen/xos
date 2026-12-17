/**
 * @file spatial-order.h
 * @brief Builds a reusable spatial permutation without changing any mesh slots.
 */

#ifndef TS_SCULPTER_SPATIAL_ORDER_H
#define TS_SCULPTER_SPATIAL_ORDER_H

#include "geometry.h"

#include <memory>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Orders live vertices in Morton order, breaking ties by their original slot.
 * @param mesh Validated source topology.
 * @return Immutable permutation shared by all geometry-only history steps.
 */
[[nodiscard]] std::shared_ptr<const std::vector<Surface::Vertex>> SpatialOrder(
    const Surface::Mesh& mesh);

}

#endif
