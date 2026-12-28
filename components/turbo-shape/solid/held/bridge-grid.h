/**
 * @file bridge-grid.h
 * @brief Interpolates contact rows into a bounded tensor bridge.
 * @details Adapted from SolidCraft bridge and SolidCore interpolation. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BRIDGE_GRID_H
#define TS_SOLID_HELD_BRIDGE_GRID_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Constructs the checked open tensor with U along both rails.
 * @param grid Station-major section controls, consumed by the common solve.
 * @param degree Transverse degree from the two contact orders.
 * @param boundary True for endpoint derivative data on linear rails.
 * @return Full owned sheet or an empty handle on failure.
 */
[[nodiscard]] Surface BridgeGrid(std::span<glm::dvec3> grid, unsigned degree, bool boundary);

}

#endif
