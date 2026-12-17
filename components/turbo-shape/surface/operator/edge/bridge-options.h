/**
 * @file bridge-options.h
 * @brief Controls correspondence and closure for two oriented boundary loops.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_BRIDGE_OPTIONS_H
#define TS_SURFACE_OPERATOR_EDGE_BRIDGE_OPTIONS_H

#include <cstdint>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Defaults to a single strip starting at the two supplied boundary origins.
 */
struct BridgeOptions {
    /**
     * @brief Number of linearly interpolated rings between the original boundaries.
     */
    uint32_t subdivisions_ = 0;

    /**
     * @brief Signed shift along the second loop, positive against its boundary direction.
     */
    int32_t spin_steps_ = 0;

    /**
     * @brief Reject any remaining boundary on any component of the result when true.
     */
    bool require_closed_ = false;
};

}

#endif
