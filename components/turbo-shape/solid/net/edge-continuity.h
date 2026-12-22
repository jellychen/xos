/**
 * @file edge-continuity.h
 * @brief Continuity checks for control-net transactions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_EDGE_CONTINUITY_H
#define TS_SOLID_NET_EDGE_CONTINUITY_H

#include "solid/topo/boundary.h"
#include <utility>

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Measures continuity at 33 parameter stations of one directed edge.
 * @param shell Validated boundary with both face uses.
 * @param edge Edge index in the shell.
 * @return Highest order through G2 and maximum angle in degrees, absent if unmeasurable.
 */
[[nodiscard]] std::optional<std::pair<int, double>> EdgeContinuity(
    const Boundary& shell,
    std::size_t     edge);
}
}

#endif
