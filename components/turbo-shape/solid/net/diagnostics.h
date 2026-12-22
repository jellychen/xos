/**
 * @file diagnostics.h
 * @brief Shares internal control net checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_DIAGNOSTICS_H
#define TS_SOLID_NET_DIAGNOSTICS_H

#include "net-check.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Checks spacing, near pairs and knot reduction.
 * @param surface Source tensor.
 * @param coincident Geometric coincidence distance.
 * @param tolerance Knot removal tolerance.
 * @param check Read result populated with findings.
 */
void InspectNet(const Surface& surface, double coincident, double tolerance, NetCheck& check);

/**
 * @brief Records nonmonotonic or locally slipped creases.
 * @param check Findings and source coordinates.
 * @param coincident Geometric coincidence distance.
 * @param runs Direction bits marking the lower control of every close run.
 */
void InspectCreases(NetCheck& check, double coincident, std::span<unsigned char> runs);

/**
 * @brief Checks simultaneous removal in both directions.
 * @param surface Source tensor.
 * @param net Original net metadata.
 * @param tolerance Requested distance.
 * @return Knot counts and certificate or the reason for skipping.
 */
[[nodiscard]] KnotCheck
InspectKnots(const Surface& surface, const ControlNet& net, double tolerance);
}

}

#endif
